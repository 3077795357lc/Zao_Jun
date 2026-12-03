/*
 * audio_player.c — 播放器内核（播放线程 + 命令队列 + 状态机 + 三种循环 + 快照）
 *
 * 数据来源：调用线程通过 audio_player_* 提交的命令；init 时由 audio_playlist 读入歌单
 * 处理过程：命令写入 16 槽环形队列；播放线程逐条处理；每播完一曲按当前模式向
 *           audio_playlist 要“下一首下标”自动续播；每写完一块更新快照里的进度
 * 数据去向：PCM 帧 → audio_output → WM8960 → 喇叭；快照 → UI 定时器
 * 线程归属：播放线程独占 audio_decoder / audio_output / audio_playlist 的可变状态；
 *           state_mutex 只保护命令队列与快照，锁内不做文件 IO、解码或 ALSA 调用
 */
#include "audio_player.h"

#include "audio_decoder.h"
#include "audio_output.h"

#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* 16 个槽：按一次点击 1 条命令估算，足够吸收快速连点；满了就丢弃并打印日志 */
#define AUDIO_PLAYER_COMMAND_CAPACITY 16

#define AUDIO_PLAYER_ERROR_TEXT_CAPACITY 256

/* 1.5 节“音量安全”：默认 50%，而不是 WM8960 寄存器里的最大值 127 */
#define AUDIO_PLAYER_DEFAULT_VOLUME_PERCENT 50

typedef enum {
    AUDIO_COMMAND_NONE = 0,
    AUDIO_COMMAND_PLAY_INDEX,
    AUDIO_COMMAND_TOGGLE,
    AUDIO_COMMAND_NEXT,
    AUDIO_COMMAND_PREV,
    AUDIO_COMMAND_SET_MODE,
    AUDIO_COMMAND_SET_VOLUME,
} audio_command_kind_t;

typedef struct {
    audio_command_kind_t kind;
    int track_index;        /* PLAY_INDEX 使用；其余命令填 0 */
    audio_mode_t mode;      /* SET_MODE 使用 */
    int volume_percent;     /* SET_VOLUME 使用 */
} audio_command_t;

/*
 * 整个进程只有一个播放器实例（与方案里的全局 audio_player_* 接口一致）。
 * 字段按用途分组：线程同步 / 歌单与模式 / 播放线程独占资源 / 命令队列 / 对外快照。
 */
static struct {
    pthread_t worker_thread;
    pthread_mutex_t state_mutex;                  /* 保护命令队列与 snapshot */
    pthread_cond_t command_available_condition;   /* 队列非空或退出时唤醒播放线程 */
    bool is_initialized;
    bool is_running;

    playlist_t playlist;                          /* 歌单、order[]；只在 init 与播放线程访问 */
    audio_mode_t mode;                            /* 当前循环模式，只在播放线程修改 */
    int volume_percent;                           /* 硬件 Mixer 已生效的音量，0–100 */

    audio_decoder_t *decoder;                     /* 非 NULL 表示当前有曲目已打开 */
    audio_output_t *output;
    int16_t *stereo_frame_buffer;
    int period_frame_count;
    uint64_t frames_written;                      /* 当前曲目已写出的帧数，用来算播放进度 */
    uint32_t sample_rate_hz;
    uint32_t duration_ms;

    audio_command_t commands[AUDIO_PLAYER_COMMAND_CAPACITY];
    int command_read_index;
    int command_write_index;
    int command_count;

    audio_snapshot_t snapshot;
} player;

static audio_state_t audio_player_read_state(void)
{
    pthread_mutex_lock(&player.state_mutex);
    audio_state_t current_state = player.snapshot.state;
    pthread_mutex_unlock(&player.state_mutex);
    return current_state;
}

static int audio_player_read_track_index(void)
{
    pthread_mutex_lock(&player.state_mutex);
    int track_index = player.snapshot.track_index;
    pthread_mutex_unlock(&player.state_mutex);
    return track_index;
}

static void audio_player_publish_state(audio_state_t new_state)
{
    pthread_mutex_lock(&player.state_mutex);
    player.snapshot.state = new_state;
    pthread_mutex_unlock(&player.state_mutex);
}

/* 打开/切歌失败统一走这里：保留当前下标与标题，方便 UI 显示“哪首失败了” */
static void audio_player_publish_error(const char *error_message)
{
    pthread_mutex_lock(&player.state_mutex);
    player.snapshot.state = AUDIO_STATE_ERROR;
    snprintf(player.snapshot.error, sizeof(player.snapshot.error), "%s", error_message);
    pthread_mutex_unlock(&player.state_mutex);
}

/* 曲目打开成功：清空上一首的错误与进度，状态切到 PLAYING */
static void audio_player_publish_track_started(int track_index,
                                               const char *title,
                                               uint32_t duration_ms)
{
    pthread_mutex_lock(&player.state_mutex);
    player.snapshot.state = AUDIO_STATE_PLAYING;
    player.snapshot.track_index = track_index;
    snprintf(player.snapshot.title, sizeof(player.snapshot.title), "%s", title);
    player.snapshot.duration_ms =
        duration_ms > (uint32_t)INT32_MAX ? INT32_MAX : (int)duration_ms;
    player.snapshot.position_ms = 0;
    player.snapshot.error[0] = '\0';
    pthread_mutex_unlock(&player.state_mutex);
}

/*
 * 只更新“选中项”和标题，不动状态与进度。
 * 打开新曲前先写一次：即使打开失败，ERROR 下再按“下一首”也能从这首继续往后跳，
 * 而不是永远重试同一个坏文件。
 */
static void audio_player_publish_track_selection(int track_index)
{
    const playlist_track_t *track = playlist_track_at(&player.playlist, track_index);
    if (track == NULL) {
        return;
    }

    pthread_mutex_lock(&player.state_mutex);
    player.snapshot.track_index = track_index;
    snprintf(player.snapshot.title, sizeof(player.snapshot.title), "%s", track->title);
    /* 切歌过程中旧曲进度不能留在新曲名下，先把进度清零，打开成功后再填时长 */
    player.snapshot.position_ms = 0;
    player.snapshot.duration_ms = 0;
    pthread_mutex_unlock(&player.state_mutex);
}

/* IDLE 下只移动选中项：不打开文件，因此时长未知（0），标题仍显示清单标题 */
static void audio_player_publish_idle_selection(int track_index)
{
    const playlist_track_t *track = playlist_track_at(&player.playlist, track_index);
    if (track == NULL) {
        return;
    }

    pthread_mutex_lock(&player.state_mutex);
    player.snapshot.state = AUDIO_STATE_IDLE;
    player.snapshot.track_index = track_index;
    snprintf(player.snapshot.title, sizeof(player.snapshot.title), "%s", track->title);
    player.snapshot.position_ms = 0;
    player.snapshot.duration_ms = 0;
    player.snapshot.error[0] = '\0';
    pthread_mutex_unlock(&player.state_mutex);
}

static void audio_player_update_position(void)
{
    int position_ms = 0;
    if (player.sample_rate_hz > 0) {
        position_ms = (int)(player.frames_written * 1000ULL / player.sample_rate_hz);
    }
    if (player.duration_ms > 0 && position_ms > (int)player.duration_ms) {
        position_ms = (int)player.duration_ms;
    }

    pthread_mutex_lock(&player.state_mutex);
    player.snapshot.position_ms = position_ms;
    pthread_mutex_unlock(&player.state_mutex);
}

/*
 * 释放当前曲目：关解码器与 PCM 缓冲。
 * 声卡句柄在切歌时复用，只有 shutdown 才真正关闭；但要先把未播数据 drop 掉，
 * 否则上一首缓冲里的尾巴会串到新曲开头（4.10 切歌顺序）。
 */
static void audio_player_release_track(void)
{
    if (player.output != NULL) {
        audio_output_drop(player.output);
    }
    if (player.decoder != NULL) {
        audio_decoder_close(player.decoder);
        player.decoder = NULL;
    }
    free(player.stereo_frame_buffer);
    player.stereo_frame_buffer = NULL;

    player.frames_written = 0;
    player.sample_rate_hz = 0;
    player.duration_ms = 0;
}

/* 真正关闭声卡：只由 shutdown 与“复用失败”两条路径调用 */
static void audio_player_close_output(void)
{
    if (player.output != NULL) {
        audio_output_close(player.output);
        player.output = NULL;
    }
}

/*
 * 打开指定曲目并从 0 开始播放。
 * 只在播放线程调用。声卡句柄若已存在则复用（audio_output_reuse），
 * 避免每次切歌 close+open 在单核板上偶发 -EBUSY；复用失败才重开。
 */
static int audio_player_open_track(int track_index)
{
    const playlist_track_t *track = playlist_track_at(&player.playlist, track_index);
    if (track == NULL) {
        audio_player_publish_error("曲目下标越界");
        return -1;
    }

    audio_player_publish_track_selection(track_index);
    audio_player_release_track();

    char error_text[AUDIO_PLAYER_ERROR_TEXT_CAPACITY] = {0};

    audio_decoder_t *decoder = audio_decoder_open(track->path,
                                                  error_text, sizeof(error_text));
    if (decoder == NULL) {
        /* 打开文件失败时打印一行，方便板端直接看出是哪个文件、什么原因 */
        fprintf(stderr, "audio: 打开曲目 %s 失败: %s\n", track->path, error_text);
        audio_player_publish_error(error_text);
        return -1;
    }

    const audio_decoder_info_t *decoder_info = audio_decoder_get_info(decoder);

    if (player.output != NULL &&
        audio_output_reuse(player.output, decoder_info->sample_rate_hz, 2) != 0) {
        audio_player_close_output();
    }

    if (player.output == NULL) {
        audio_output_settings_t output_settings;
        audio_output_settings_init(&output_settings);
        player.output = audio_output_open(&output_settings,
                                          decoder_info->sample_rate_hz, 2,
                                          error_text, sizeof(error_text));
        if (player.output == NULL) {
            fprintf(stderr, "audio: 打开声卡失败: %s\n", error_text);
            audio_decoder_close(decoder);
            audio_player_publish_error(error_text);
            return -1;
        }
        /* 复用路径不会改 period，重开后以新协商值为准 */
        player.period_frame_count = audio_output_period_frame_count(player.output);
    }

    int period_frame_count = player.period_frame_count > 0
                                 ? player.period_frame_count
                                 : audio_output_period_frame_count(player.output);
    int16_t *stereo_frame_buffer =
        malloc((size_t)period_frame_count * 2 * sizeof(int16_t));
    if (stereo_frame_buffer == NULL) {
        audio_output_close(player.output);
        player.output = NULL;
        audio_decoder_close(decoder);
        char message[64];
        snprintf(message, sizeof(message), "分配 %d 帧 PCM 缓冲失败", period_frame_count);
        audio_player_publish_error(message);
        return -1;
    }

    player.decoder = decoder;
    player.stereo_frame_buffer = stereo_frame_buffer;
    player.period_frame_count = period_frame_count;
    player.frames_written = 0;
    player.sample_rate_hz = decoder_info->sample_rate_hz;
    player.duration_ms = decoder_info->duration_ms;

    audio_player_publish_track_started(track_index, track->title,
                                       decoder_info->duration_ms);
    return 0;
}

/*
 * 一首自然播完：先把缓冲里的尾巴播完（drain），再按当前模式取下一首。
 * 单曲循环由 playlist_next_index 返回同一首；列表/随机返回下一首。
 * 不经过命令队列，因此不会被用户按键插队；打开失败会停在 ERROR，等用户按“下一首”。
 * drain 后 drop + 重新下发参数由 audio_player_open_track → audio_output_reuse 完成。
 */
static void audio_player_finish_current_track(void)
{
    int finished_index = audio_player_read_track_index();
    if (player.output != NULL) {
        audio_output_drain(player.output);
    }
    audio_player_release_track();

    int next_index = playlist_next_index(&player.playlist, finished_index,
                                         player.mode, false);
    if (next_index < 0) {
        /* 正常初始化后不会发生（歌单至少一首）；保留 IDLE 作为兜底 */
        pthread_mutex_lock(&player.state_mutex);
        player.snapshot.state = AUDIO_STATE_IDLE;
        player.snapshot.position_ms = 0;
        player.snapshot.duration_ms = 0;
        pthread_mutex_unlock(&player.state_mutex);
        return;
    }

    audio_player_open_track(next_index);
}

/* 播一个 period；解出 0 帧表示自然结束，交给 audio_player_finish_current_track */
static void audio_player_play_one_period(void)
{
    int decoded_frame_count =
        audio_decoder_read_stereo(player.decoder, player.stereo_frame_buffer,
                                  player.period_frame_count);
    if (decoded_frame_count < 0) {
        audio_player_publish_error("解码失败，已停止当前曲目");
        audio_player_release_track();
        return;
    }

    if (decoded_frame_count == 0) {
        audio_player_finish_current_track();
        return;
    }

    if (audio_output_write_frames(player.output, player.stereo_frame_buffer,
                                  decoded_frame_count) != 0) {
        audio_player_publish_error("写入声卡失败，已停止当前曲目");
        audio_player_release_track();
        return;
    }

    player.frames_written += (uint64_t)decoded_frame_count;
    audio_player_update_position();
}

/*
 * 播放/暂停键：
 *   IDLE    → 打开当前选中曲目
 *   PLAYING → 暂停，保留位置
 *   PAUSED  → 从暂停位置继续
 *   ERROR   → 清错并重试当前曲目
 */
static void audio_player_handle_toggle(void)
{
    audio_state_t current_state = audio_player_read_state();

    switch (current_state) {
    case AUDIO_STATE_IDLE: {
        int track_index = audio_player_read_track_index();
        if (track_index < 0) {
            track_index = 0;
        }
        audio_player_open_track(track_index);
        break;
    }
    case AUDIO_STATE_PLAYING:
        if (audio_output_pause(player.output) == 0) {
            audio_player_publish_state(AUDIO_STATE_PAUSED);
        } else {
            audio_player_publish_error("暂停失败，已停止当前曲目");
            audio_player_release_track();
        }
        break;
    case AUDIO_STATE_PAUSED:
        if (audio_output_resume(player.output) == 0) {
            audio_player_publish_state(AUDIO_STATE_PLAYING);
        } else {
            audio_player_publish_error("恢复播放失败，已停止当前曲目");
            audio_player_release_track();
        }
        break;
    case AUDIO_STATE_ERROR: {
        int track_index = audio_player_read_track_index();
        if (track_index < 0) {
            track_index = 0;
        }
        audio_player_open_track(track_index);
        break;
    }
    }
}

/*
 * 切换循环模式：只改“自然播完去哪首”，不打断当前曲。
 * playlist_set_mode 负责把随机顺序对齐到当前曲，切换时不会立刻跳歌。
 */
static void audio_player_handle_mode_change(audio_mode_t mode)
{
    player.mode = mode;
    playlist_set_mode(&player.playlist, mode, audio_player_read_track_index());

    pthread_mutex_lock(&player.state_mutex);
    player.snapshot.mode = mode;
    pthread_mutex_unlock(&player.state_mutex);

    fprintf(stderr, "audio: 循环模式切为 %s\n", playlist_mode_name(mode));
}

/* 音量只写硬件 Mixer；写失败时保持原值，不影响播放 */
static void audio_player_handle_volume_change(int volume_percent)
{
    if (audio_output_set_volume_percent(volume_percent) != 0) {
        fprintf(stderr, "audio: 设置音量 %d%% 失败，保持 %d%%\n",
                volume_percent, player.volume_percent);
        return;
    }

    player.volume_percent = volume_percent;
    pthread_mutex_lock(&player.state_mutex);
    player.snapshot.volume_percent = volume_percent;
    pthread_mutex_unlock(&player.state_mutex);
}

/*
 * 上一首/下一首（用户按键，user_next=true，因此单曲循环也会换歌）：
 *   IDLE           → 只移动选中项，不播放（与状态机表一致）
 *   PLAYING/PAUSED → 停当前曲、开新曲、从 0 播放
 *   ERROR          → 跳过当前曲，尝试新曲
 */
static void audio_player_move_track(bool is_next)
{
    if (playlist_track_count(&player.playlist) <= 0) {
        return;
    }

    int current_index = audio_player_read_track_index();
    int next_index = is_next
                         ? playlist_next_index(&player.playlist, current_index,
                                               player.mode, true)
                         : playlist_prev_index(&player.playlist, current_index,
                                               player.mode);
    if (next_index < 0) {
        return;
    }

    if (audio_player_read_state() == AUDIO_STATE_IDLE) {
        audio_player_publish_idle_selection(next_index);
    } else {
        audio_player_open_track(next_index);
    }
}

/*
 * 取一条命令。
 * 返回 0 表示本轮可以继续（可能没有命令，command->kind 为 NONE）；
 * 返回 1 表示已请求退出。
 * 只有非 PLAYING 状态才允许睡在条件变量上；PLAYING 时必须立刻返回去写 PCM。
 */
static int audio_player_take_command(audio_command_t *out_command)
{
    out_command->kind = AUDIO_COMMAND_NONE;
    out_command->track_index = 0;
    out_command->mode = AUDIO_MODE_LIST;
    out_command->volume_percent = 0;

    pthread_mutex_lock(&player.state_mutex);
    while (player.is_running && player.command_count == 0 &&
           player.snapshot.state != AUDIO_STATE_PLAYING) {
        pthread_cond_wait(&player.command_available_condition, &player.state_mutex);
    }
    if (!player.is_running) {
        pthread_mutex_unlock(&player.state_mutex);
        return 1;
    }
    if (player.command_count > 0) {
        *out_command = player.commands[player.command_read_index];
        player.command_read_index =
            (player.command_read_index + 1) % AUDIO_PLAYER_COMMAND_CAPACITY;
        player.command_count--;
    }
    pthread_mutex_unlock(&player.state_mutex);
    return 0;
}

static void *audio_player_worker_main(void *thread_argument)
{
    (void)thread_argument;

    for (;;) {
        audio_command_t command;
        if (audio_player_take_command(&command) != 0) {
            break;
        }

        switch (command.kind) {
        case AUDIO_COMMAND_PLAY_INDEX:
            audio_player_open_track(command.track_index);
            break;
        case AUDIO_COMMAND_TOGGLE:
            audio_player_handle_toggle();
            break;
        case AUDIO_COMMAND_NEXT:
            audio_player_move_track(true);
            break;
        case AUDIO_COMMAND_PREV:
            audio_player_move_track(false);
            break;
        case AUDIO_COMMAND_SET_MODE:
            audio_player_handle_mode_change(command.mode);
            break;
        case AUDIO_COMMAND_SET_VOLUME:
            audio_player_handle_volume_change(command.volume_percent);
            break;
        case AUDIO_COMMAND_NONE:
            break;
        }

        if (audio_player_read_state() == AUDIO_STATE_PLAYING) {
            audio_player_play_one_period();
        }
    }

    /* 退出时丢弃未播数据并关闭声卡：播放器都不在了，不需要再等缓冲播完 */
    audio_player_release_track();
    audio_player_close_output();
    return NULL;
}

static int audio_player_push_command(audio_command_kind_t kind,
                                     int track_index,
                                     audio_mode_t mode,
                                     int volume_percent)
{
    pthread_mutex_lock(&player.state_mutex);
    if (player.command_count >= AUDIO_PLAYER_COMMAND_CAPACITY) {
        pthread_mutex_unlock(&player.state_mutex);
        fprintf(stderr, "audio: 命令队列已满，丢弃命令 %d\n", (int)kind);
        return -1;
    }

    audio_command_t *command = &player.commands[player.command_write_index];
    command->kind = kind;
    command->track_index = track_index;
    command->mode = mode;
    command->volume_percent = volume_percent;

    player.command_write_index =
        (player.command_write_index + 1) % AUDIO_PLAYER_COMMAND_CAPACITY;
    player.command_count++;

    pthread_cond_signal(&player.command_available_condition);
    pthread_mutex_unlock(&player.state_mutex);
    return 0;
}

int audio_player_init(const char *playlist_path)
{
    if (player.is_initialized) {
        fprintf(stderr, "audio: 播放器已经初始化，忽略重复 init\n");
        return -1;
    }
    if (playlist_path == NULL) {
        fprintf(stderr, "audio: 歌单路径为空\n");
        return -1;
    }

    memset(&player, 0, sizeof(player));
    player.mode = AUDIO_MODE_LIST;   /* D-05 默认列表循环 */

    char playlist_error[AUDIO_PLAYER_ERROR_TEXT_CAPACITY] = {0};
    if (playlist_load(&player.playlist, playlist_path,
                      playlist_error, sizeof(playlist_error)) != 0) {
        fprintf(stderr, "audio: 加载歌单失败: %s\n", playlist_error);
        return -1;
    }

    /*
     * 默认音量 50%：WM8960 上电后 Speaker 是 127，直接播会非常响；
     * 写在 init 里保证每次开机响度一致。Mixer 打不开只降级音量控制，不阻止播放。
     */
    char mixer_error[AUDIO_PLAYER_ERROR_TEXT_CAPACITY] = {0};
    if (audio_output_mixer_open(mixer_error, sizeof(mixer_error)) != 0) {
        fprintf(stderr, "audio: 打开硬件 Mixer 失败，音量控制不可用: %s\n",
                mixer_error);
    } else if (audio_output_set_volume_percent(AUDIO_PLAYER_DEFAULT_VOLUME_PERCENT) == 0) {
        player.volume_percent = AUDIO_PLAYER_DEFAULT_VOLUME_PERCENT;
    }

    /* 默认选中第一首；真正打开文件要等用户按播放 */
    const playlist_track_t *first_track = playlist_track_at(&player.playlist, 0);
    player.snapshot.state = AUDIO_STATE_IDLE;
    player.snapshot.mode = player.mode;
    player.snapshot.volume_percent = player.volume_percent;
    player.snapshot.track_index = 0;
    snprintf(player.snapshot.title, sizeof(player.snapshot.title), "%s",
             first_track != NULL ? first_track->title : "");

    int pthread_result = pthread_mutex_init(&player.state_mutex, NULL);
    if (pthread_result != 0) {
        fprintf(stderr, "audio: 初始化状态锁失败: %s\n", strerror(pthread_result));
        audio_output_mixer_close();
        playlist_free(&player.playlist);
        return -1;
    }
    pthread_result = pthread_cond_init(&player.command_available_condition, NULL);
    if (pthread_result != 0) {
        fprintf(stderr, "audio: 初始化命令条件变量失败: %s\n", strerror(pthread_result));
        pthread_mutex_destroy(&player.state_mutex);
        audio_output_mixer_close();
        playlist_free(&player.playlist);
        return -1;
    }

    player.is_running = true;
    pthread_result = pthread_create(&player.worker_thread, NULL,
                                    audio_player_worker_main, NULL);
    if (pthread_result != 0) {
        fprintf(stderr, "audio: 创建播放线程失败: %s\n", strerror(pthread_result));
        player.is_running = false;
        pthread_cond_destroy(&player.command_available_condition);
        pthread_mutex_destroy(&player.state_mutex);
        audio_output_mixer_close();
        playlist_free(&player.playlist);
        return -1;
    }

    player.is_initialized = true;
    return 0;
}

void audio_player_shutdown(void)
{
    if (!player.is_initialized) {
        return;
    }

    pthread_mutex_lock(&player.state_mutex);
    player.is_running = false;
    pthread_cond_signal(&player.command_available_condition);
    pthread_mutex_unlock(&player.state_mutex);

    pthread_join(player.worker_thread, NULL);

    pthread_cond_destroy(&player.command_available_condition);
    pthread_mutex_destroy(&player.state_mutex);
    audio_output_mixer_close();
    playlist_free(&player.playlist);
    memset(&player, 0, sizeof(player));
}

int audio_player_play_index(int index)
{
    if (!player.is_initialized) {
        fprintf(stderr, "audio: 播放器未初始化\n");
        return -1;
    }
    if (index < 0 || index >= playlist_track_count(&player.playlist)) {
        fprintf(stderr, "audio: 曲目下标 %d 越界（共 %d 首）\n",
                index, playlist_track_count(&player.playlist));
        return -1;
    }
    return audio_player_push_command(AUDIO_COMMAND_PLAY_INDEX, index,
                                     AUDIO_MODE_LIST, 0);
}

int audio_player_toggle(void)
{
    if (!player.is_initialized) {
        fprintf(stderr, "audio: 播放器未初始化\n");
        return -1;
    }
    return audio_player_push_command(AUDIO_COMMAND_TOGGLE, 0, AUDIO_MODE_LIST, 0);
}

int audio_player_next(void)
{
    if (!player.is_initialized) {
        fprintf(stderr, "audio: 播放器未初始化\n");
        return -1;
    }
    return audio_player_push_command(AUDIO_COMMAND_NEXT, 0, AUDIO_MODE_LIST, 0);
}

int audio_player_prev(void)
{
    if (!player.is_initialized) {
        fprintf(stderr, "audio: 播放器未初始化\n");
        return -1;
    }
    return audio_player_push_command(AUDIO_COMMAND_PREV, 0, AUDIO_MODE_LIST, 0);
}

int audio_player_set_mode(audio_mode_t mode)
{
    if (!player.is_initialized) {
        fprintf(stderr, "audio: 播放器未初始化\n");
        return -1;
    }
    if (mode != AUDIO_MODE_SINGLE && mode != AUDIO_MODE_LIST &&
        mode != AUDIO_MODE_SHUFFLE) {
        fprintf(stderr, "audio: 非法循环模式 %d\n", (int)mode);
        return -1;
    }
    return audio_player_push_command(AUDIO_COMMAND_SET_MODE, 0, mode, 0);
}

int audio_player_set_volume(int volume_percent)
{
    if (!player.is_initialized) {
        fprintf(stderr, "audio: 播放器未初始化\n");
        return -1;
    }
    if (volume_percent < 0 || volume_percent > 100) {
        fprintf(stderr, "audio: 音量 %d%% 超出 0–100\n", volume_percent);
        return -1;
    }
    return audio_player_push_command(AUDIO_COMMAND_SET_VOLUME, 0,
                                     AUDIO_MODE_LIST, volume_percent);
}

int audio_player_get_snapshot(audio_snapshot_t *out_snapshot)
{
    if (!player.is_initialized || out_snapshot == NULL) {
        return -1;
    }
    pthread_mutex_lock(&player.state_mutex);
    *out_snapshot = player.snapshot;
    pthread_mutex_unlock(&player.state_mutex);
    return 0;
}

int audio_player_get_track_count(void)
{
    if (!player.is_initialized) {
        return 0;
    }
    /* 歌单只在 init 时构建，之后只读，不需要加锁 */
    return playlist_track_count(&player.playlist);
}

const char *audio_player_get_track_title(int track_index)
{
    if (!player.is_initialized) {
        return NULL;
    }
    const playlist_track_t *track = playlist_track_at(&player.playlist, track_index);
    return track != NULL ? track->title : NULL;
}
