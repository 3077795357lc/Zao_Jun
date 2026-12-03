/*
 * audio_player.h — 播放器内核（播放线程 + 命令队列 + 状态机 + 三种循环 + 快照）
 *
 * 数据来源：UI/MQTT/命令行通过 audio_player_* 提交的命令，以及 init 时读入的歌单文件
 * 处理过程：命令进环形队列；唯一的播放线程取命令、打开解码器与声卡、按 period 播放；
 *           每首自然播完后按当前循环模式向 audio_playlist 要下一首，自动续播；
 *           状态、模式、音量与进度写入快照，调用方只读快照
 * 数据去向：audio_output → WM8960 → 喇叭；快照回给 UI 定时器
 * 线程归属：除 init/shutdown 外所有 audio_player_* 都可在任意线程调用，且都不会碰声卡；
 *           只有播放线程访问 audio_decoder / audio_output / audio_playlist 的可变状态
 */
#ifndef AUDIO_PLAYER_H
#define AUDIO_PLAYER_H

#include <stddef.h>

#include "audio_playlist.h"   /* audio_mode_t、曲目标题容量；歌单结构只在内部使用 */

/* 播放器只允许处于这四个状态，所有切换都由播放线程串行完成 */
typedef enum {
    AUDIO_STATE_IDLE = 0,   /* 未播放：可能已选中某首，但没打开文件 */
    AUDIO_STATE_PLAYING,    /* 正在写 PCM */
    AUDIO_STATE_PAUSED,     /* 已暂停：保留位置，不写 PCM */
    AUDIO_STATE_ERROR,      /* 最近一次打开/播放失败，error 里是原因 */
} audio_state_t;

/*
 * 播放器对外状态快照。
 * 写入只在播放线程、读取只在调用方线程，读写都经过同一把 mutex，因此可以整体拷贝。
 */
typedef struct {
    audio_state_t state;
    audio_mode_t mode;      /* 当前循环模式：单曲 / 列表 / 随机 */
    int volume_percent;     /* 硬件 Mixer 已生效的音量，0–100；Mixer 不可用时为 0 */
    int track_index;        /* 当前选中/播放曲目下标，-1 表示歌单为空 */
    int position_ms;        /* 已写出的音频时长，不是声卡真正播到的时刻，误差约一个 buffer */
    int duration_ms;        /* 当前曲目总时长；IDLE 下选歌但未打开时为 0 */
    char title[AUDIO_PLAYLIST_TITLE_CAPACITY];  /* 显示用标题：清单标题或文件名去扩展名 */
    char error[64];         /* ERROR 状态下的原因，其他状态为空串 */
} audio_snapshot_t;

/*
 * 初始化：加载歌单（playlist.txt，缺失时扫描同目录）、打开硬件 Mixer 并写默认音量、
 * 创建播放线程。成功返回 0；失败返回 -1 并打印路径与原因。
 * 本函数会做文件 IO，允许阻塞；之后所有接口都不阻塞。
 */
int audio_player_init(const char *playlist_path);

/* 停止播放线程并释放歌单、解码器、声卡与 Mixer；可重复调用 */
void audio_player_shutdown(void);

/*
 * 以下命令接口返回 0 表示已入队，不代表已经播完或一定成功；
 * 队列满（16 条）返回 -1。实际结果通过快照观察。
 */
int audio_player_play_index(int track_index);   /* 立即播放指定下标；越界返回 -1 */
int audio_player_toggle(void);                  /* 播放/暂停/从 ERROR 重试当前曲 */
int audio_player_next(void);                    /* 下一首；IDLE 下只移动选中项 */
int audio_player_prev(void);                    /* 上一首；IDLE 下只移动选中项 */

/*
 * 切换循环模式。自然播完一首后的行为立即按新模式生效：
 *   单曲循环：重播当前曲；列表循环：顺序下一首；随机播放：按 order[] 下一首。
 * mode 非法返回 -1。
 */
int audio_player_set_mode(audio_mode_t mode);

/*
 * 设置硬件音量（WM8960 的 Speaker Playback Volume），percent 取 0–100。
 * 只改增益，不做 PCM 软件衰减；越界返回 -1。
 */
int audio_player_set_volume(int volume_percent);

/*
 * 歌单只读信息，供 UI 首次创建列表时使用。
 * 歌单在 init 之后不再变化，因此返回的标题指针在 shutdown 之前一直有效。
 * 未初始化时 track_count 返回 0、title 返回 NULL。
 */
int audio_player_get_track_count(void);
const char *audio_player_get_track_title(int track_index);

/* 拷贝一份状态快照；未初始化或参数为空返回 -1 */
int audio_player_get_snapshot(audio_snapshot_t *out_snapshot);

#endif /* AUDIO_PLAYER_H */
