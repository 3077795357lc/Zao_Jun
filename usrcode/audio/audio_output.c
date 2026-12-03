/*
 * audio_output.c — ALSA PCM 播放输出
 *
 * 数据来源：audio_decoder 解出的 S16_LE 交错立体声帧
 * 处理过程：按 period 写入 PCM 设备；短写继续补写，EPIPE 重新 prepare，ESTRPIPE 先 resume；
 *           音量写 WM8960 的 Speaker Playback Volume，不做 PCM 软件衰减
 * 数据去向：内核 pcmC0D0p 环形缓冲 → WM8960 Codec → 喇叭；xrun 次数回给调用方
 * 线程归属：Phase 2 由命令行主线程调用；Phase 3 起只允许播放线程调用；
 *           Mixer 的 open/close 由 init/shutdown 调用，set/get 由播放线程调用
 */
#include "audio_output.h"

#include <alsa/asoundlib.h>

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* 复用句柄重设参数失败时的错误文本容量，只用于日志 */
#define AUDIO_OUTPUT_ERROR_TEXT_CAPACITY 192

struct audio_output {
    snd_pcm_t *pcm_handle;
    audio_output_settings_t settings;   /* 首次 open 的参数，复用句柄切歌时原样重发 */
    uint32_t sample_rate_hz;
    uint16_t channel_count;
    int period_frame_count;
    unsigned int xrun_count;
    int is_paused_by_drop;   /* 驱动不支持 snd_pcm_pause 时，暂停只能靠 drop，恢复时要 prepare */
};

/*
 * 模块级 Mixer 单例：音量与 PCM 句柄生命周期无关，IDLE 时也要能改音量。
 * 控件来自 4.9 节上板实测：外放增益是 Speaker（alsactl 里叫 Speaker Playback Volume，0–127）；
 * 找不到时退回 Playback（DAC 数字音量，0–255），只为兼容不同驱动命名。
 * 线程归属：open/close 在 init/shutdown 调用；set/get 只在播放线程调用，因此不加锁。
 */
static snd_mixer_t *system_mixer_handle;
static snd_mixer_elem_t *speaker_volume_element;
static int applied_volume_percent = -1;

/*
 * Speaker 控件的 dB 曲线参数，打开 Mixer 时标定一次。
 * WM8960 的 Speaker 是 1 dB/步（raw 127 = +6 dB，raw 0 = 静音），
 * 但它在 raw 上是“指数”的：raw 63 已经是 -58 dB。所以百分比必须按 dB 映射，
 * 不能按 raw 线性映射，否则 50% 会被算成 -58 dB，听上去就是没有声音。
 */
static long speaker_raw_minimum;
static long speaker_raw_maximum;
static long speaker_maximum_centi_db;      /* 0.01 dB 单位 */
static long speaker_centi_db_per_step;     /* 0.01 dB/步 */
static int has_speaker_db_curve;

/* 统一的报错格式：说清是哪个设备、哪一步、ALSA 的错误码是什么 */
static void audio_output_report_error(char *error_text,
                                      size_t error_text_capacity,
                                      const char *pcm_device_name,
                                      const char *step_description,
                                      int alsa_error)
{
    if (error_text == NULL || error_text_capacity == 0) {
        return;
    }
    snprintf(error_text, error_text_capacity, "%s %s 失败: %s",
             step_description, pcm_device_name, snd_strerror(alsa_error));
}

/*
 * 系统挂起恢复：先 resume，-EAGAIN 时每 10ms 重试，最多 300 次（约 3 秒）。
 * 300 次是经验值：再久说明声卡已经不在，继续等待只会拖住播放线程。
 */
static int audio_output_recover_from_suspend(audio_output_t *output)
{
    int retry_count = 0;
    int resume_result = 0;

    while ((resume_result = snd_pcm_resume(output->pcm_handle)) == -EAGAIN) {
        if (retry_count >= 300) {
            break;
        }
        retry_count++;
        usleep(10000);
    }

    if (resume_result < 0) {
        int prepare_result = snd_pcm_prepare(output->pcm_handle);
        if (prepare_result < 0) {
            fprintf(stderr, "audio: 挂起恢复后 prepare 失败: %s\n",
                    snd_strerror(prepare_result));
            return -1;
        }
    }
    return 0;
}

void audio_output_settings_init(audio_output_settings_t *settings)
{
    if (settings == NULL) {
        return;
    }
    settings->pcm_device_name = "plughw:0,0";
    settings->period_frame_count = 1024;
    settings->buffer_period_count = 4;
    settings->start_threshold_frame_count = -1;
}

/*
 * 配置 hw_params / sw_params 并 prepare。
 * open 首次打开与“复用句柄切歌”都走这里，保证两条路径参数一致。
 * 返回 0 成功；-1 失败（error_text 已填好“设备 + 哪一步”）。
 */
static int audio_output_configure_pcm(audio_output_t *output,
                                      const audio_output_settings_t *settings,
                                      uint32_t sample_rate_hz,
                                      uint16_t channel_count,
                                      char *error_text,
                                      size_t error_text_capacity)
{
    int period_frame_count = settings->period_frame_count > 0
                                 ? settings->period_frame_count : 1024;
    int buffer_period_count = settings->buffer_period_count > 0
                                  ? settings->buffer_period_count : 4;
    const char *pcm_device_name = settings->pcm_device_name;
    int alsa_result = 0;

    snd_pcm_hw_params_t *hardware_params;
    snd_pcm_hw_params_alloca(&hardware_params);

    alsa_result = snd_pcm_hw_params_any(output->pcm_handle, hardware_params);
    if (alsa_result < 0) {
        audio_output_report_error(error_text, error_text_capacity, pcm_device_name,
                                  "读取参数模板", alsa_result);
        goto open_failed;
    }

    alsa_result = snd_pcm_hw_params_set_access(output->pcm_handle, hardware_params,
                                               SND_PCM_ACCESS_RW_INTERLEAVED);
    if (alsa_result < 0) {
        audio_output_report_error(error_text, error_text_capacity, pcm_device_name,
                                  "设置交错访问", alsa_result);
        goto open_failed;
    }

    alsa_result = snd_pcm_hw_params_set_format(output->pcm_handle, hardware_params,
                                               SND_PCM_FORMAT_S16_LE);
    if (alsa_result < 0) {
        audio_output_report_error(error_text, error_text_capacity, pcm_device_name,
                                  "设置 S16_LE 格式", alsa_result);
        goto open_failed;
    }

    alsa_result = snd_pcm_hw_params_set_channels(output->pcm_handle, hardware_params,
                                                 channel_count);
    if (alsa_result < 0) {
        audio_output_report_error(error_text, error_text_capacity, pcm_device_name,
                                  "设置声道数", alsa_result);
        goto open_failed;
    }

    /* 采样率跟随文件：44.1k 与 48k 都由 plughw 直接接受，省掉自写重采样 */
    unsigned int negotiated_rate = sample_rate_hz;
    alsa_result = snd_pcm_hw_params_set_rate(output->pcm_handle, hardware_params,
                                             negotiated_rate, 0);
    if (alsa_result < 0) {
        audio_output_report_error(error_text, error_text_capacity, pcm_device_name,
                                  "设置采样率", alsa_result);
        goto open_failed;
    }

    /* 先定 period 再定 buffer：顺序反了会得到 buffer < period 的非法组合 */
    snd_pcm_uframes_t negotiated_period_frames = (snd_pcm_uframes_t)period_frame_count;
    int period_direction = 0;
    alsa_result = snd_pcm_hw_params_set_period_size_near(output->pcm_handle,
                                                         hardware_params,
                                                         &negotiated_period_frames,
                                                         &period_direction);
    if (alsa_result < 0) {
        audio_output_report_error(error_text, error_text_capacity, pcm_device_name,
                                  "设置 period", alsa_result);
        goto open_failed;
    }

    snd_pcm_uframes_t negotiated_buffer_frames =
        negotiated_period_frames * (snd_pcm_uframes_t)buffer_period_count;
    alsa_result = snd_pcm_hw_params_set_buffer_size_near(output->pcm_handle,
                                                         hardware_params,
                                                         &negotiated_buffer_frames);
    if (alsa_result < 0) {
        audio_output_report_error(error_text, error_text_capacity, pcm_device_name,
                                  "设置 buffer", alsa_result);
        goto open_failed;
    }

    alsa_result = snd_pcm_hw_params(output->pcm_handle, hardware_params);
    if (alsa_result < 0) {
        audio_output_report_error(error_text, error_text_capacity, pcm_device_name,
                                  "下发硬件参数", alsa_result);
        goto open_failed;
    }

    snd_pcm_sw_params_t *software_params;
    snd_pcm_sw_params_alloca(&software_params);
    alsa_result = snd_pcm_sw_params_current(output->pcm_handle, software_params);
    if (alsa_result < 0) {
        audio_output_report_error(error_text, error_text_capacity, pcm_device_name,
                                  "读取软件参数", alsa_result);
        goto open_failed;
    }

    snd_pcm_uframes_t start_threshold_frames =
        settings->start_threshold_frame_count >= 0
            ? (snd_pcm_uframes_t)settings->start_threshold_frame_count
            : negotiated_buffer_frames;
    if (start_threshold_frames > negotiated_buffer_frames) {
        start_threshold_frames = negotiated_buffer_frames;
    }

    /* 缓冲填满才启动：开头不会因为只写了一小块就立即欠载 */
    alsa_result = snd_pcm_sw_params_set_start_threshold(output->pcm_handle,
                                                        software_params,
                                                        start_threshold_frames);
    if (alsa_result < 0) {
        audio_output_report_error(error_text, error_text_capacity, pcm_device_name,
                                  "设置启动阈值", alsa_result);
        goto open_failed;
    }

    alsa_result = snd_pcm_sw_params_set_avail_min(output->pcm_handle, software_params,
                                                  negotiated_period_frames);
    if (alsa_result < 0) {
        audio_output_report_error(error_text, error_text_capacity, pcm_device_name,
                                  "设置最小可用帧数", alsa_result);
        goto open_failed;
    }

    alsa_result = snd_pcm_sw_params(output->pcm_handle, software_params);
    if (alsa_result < 0) {
        audio_output_report_error(error_text, error_text_capacity, pcm_device_name,
                                  "下发软件参数", alsa_result);
        goto open_failed;
    }

    alsa_result = snd_pcm_prepare(output->pcm_handle);
    if (alsa_result < 0) {
        audio_output_report_error(error_text, error_text_capacity, pcm_device_name,
                                  "准备播放", alsa_result);
        goto open_failed;
    }

    output->sample_rate_hz = negotiated_rate;
    output->channel_count = channel_count;
    output->period_frame_count = (int)negotiated_period_frames;
    output->xrun_count = 0;
    return 0;

open_failed:
    return -1;
}

/*
 * 打开播放设备。
 * 首次 open 偶发 -EBUSY（前一进程刚关、驱动还在释放）时短重试：
 * 每 20ms 一次、最多 10 次（约 200ms），只为吃掉资源释放的抖动，不掩盖真正被占用。
 */
#define AUDIO_OUTPUT_OPEN_RETRY_COUNT 10
#define AUDIO_OUTPUT_OPEN_RETRY_INTERVAL_US 20000

audio_output_t *audio_output_open(const audio_output_settings_t *settings,
                                  uint32_t sample_rate_hz,
                                  uint16_t channel_count,
                                  char *error_text,
                                  size_t error_text_capacity)
{
    if (error_text != NULL && error_text_capacity > 0) {
        error_text[0] = '\0';
    }
    if (settings == NULL || settings->pcm_device_name == NULL ||
        sample_rate_hz == 0 || channel_count == 0) {
        if (error_text != NULL && error_text_capacity > 0) {
            snprintf(error_text, error_text_capacity, "播放参数不完整");
        }
        return NULL;
    }

    const char *pcm_device_name = settings->pcm_device_name;

    audio_output_t *output = calloc(1, sizeof(*output));
    if (output == NULL) {
        if (error_text != NULL && error_text_capacity > 0) {
            snprintf(error_text, error_text_capacity, "内存不足，无法创建播放句柄");
        }
        return NULL;
    }

    int alsa_result = -EBUSY;
    for (int retry_count = 0; retry_count <= AUDIO_OUTPUT_OPEN_RETRY_COUNT; retry_count++) {
        alsa_result = snd_pcm_open(&output->pcm_handle, pcm_device_name,
                                   SND_PCM_STREAM_PLAYBACK, 0);
        if (alsa_result >= 0) {
            break;
        }
        if (alsa_result != -EBUSY || retry_count == AUDIO_OUTPUT_OPEN_RETRY_COUNT) {
            break;
        }
        usleep(AUDIO_OUTPUT_OPEN_RETRY_INTERVAL_US);
    }
    if (alsa_result < 0) {
        audio_output_report_error(error_text, error_text_capacity, pcm_device_name,
                                  "打开", alsa_result);
        free(output);
        return NULL;
    }

    if (audio_output_configure_pcm(output, settings, sample_rate_hz, channel_count,
                                   error_text, error_text_capacity) != 0) {
        snd_pcm_close(output->pcm_handle);
        free(output);
        return NULL;
    }

    /* 记住原始参数：切歌复用句柄时用同一份 settings 重新下发 hw_params */
    output->settings = *settings;
    return output;
}

int audio_output_reuse(audio_output_t *output,
                       uint32_t sample_rate_hz,
                       uint16_t channel_count)
{
    if (output == NULL || sample_rate_hz == 0 || channel_count == 0) {
        return -1;
    }

    /*
     * 切歌顺序（4.10）：丢弃未播数据 → 重新下发参数 → prepare。
     * 采样率变化时 hw_params 必须重设；相同采样率也重新下发一次，
     * 让驱动把 period/buffer 重新归位，避免上一首残留的 xrun 状态带进新曲。
     */
    snd_pcm_drop(output->pcm_handle);

    char error_text[AUDIO_OUTPUT_ERROR_TEXT_CAPACITY] = {0};
    if (audio_output_configure_pcm(output, &output->settings,
                                   sample_rate_hz, channel_count,
                                   error_text, sizeof(error_text)) != 0) {
        fprintf(stderr, "audio: 复用声卡重设参数失败（%s），改为重开设备\n", error_text);
        return -1;
    }
    return 0;
}

int audio_output_write_frames(audio_output_t *output,
                              const int16_t *interleaved_frame_buffer,
                              int frame_count)
{
    if (output == NULL || interleaved_frame_buffer == NULL || frame_count <= 0) {
        return -1;
    }

    int frames_written = 0;
    while (frames_written < frame_count) {
        const int16_t *next_frame =
            interleaved_frame_buffer + (size_t)frames_written * output->channel_count;
        int remaining_frame_count = frame_count - frames_written;

        snd_pcm_sframes_t write_result =
            snd_pcm_writei(output->pcm_handle, next_frame,
                           (snd_pcm_uframes_t)remaining_frame_count);

        if (write_result == -EAGAIN) {
            /* 缓冲已满：等一个 period 的时间再试，不忙等占 CPU */
            int wait_result = snd_pcm_wait(output->pcm_handle, 100);
            if (wait_result < 0) {
                fprintf(stderr, "audio: 等待 PCM 可写失败: %s\n",
                        snd_strerror(wait_result));
                return -1;
            }
            continue;
        }

        if (write_result == -EPIPE) {
            /* 欠载：缓冲被放空，数据没写进去，prepare 后重写同一块 */
            output->xrun_count++;
            fprintf(stderr, "audio: 播放欠载 xrun=%u，prepare 后重写当前块\n",
                    output->xrun_count);
            int prepare_result = snd_pcm_prepare(output->pcm_handle);
            if (prepare_result < 0) {
                fprintf(stderr, "audio: 欠载后 prepare 失败: %s\n",
                        snd_strerror(prepare_result));
                return -1;
            }
            continue;
        }

        if (write_result == -ESTRPIPE) {
            /* 系统挂起：先 resume，失败再 prepare，然后重写同一块 */
            if (audio_output_recover_from_suspend(output) != 0) {
                return -1;
            }
            continue;
        }

        if (write_result < 0) {
            fprintf(stderr, "audio: 写入 PCM 失败: %s\n", snd_strerror((int)write_result));
            return -1;
        }

        /* 短写是正常现象：返回值小于请求值时，继续写剩下的部分 */
        frames_written += (int)write_result;
    }
    return 0;
}

int audio_output_drain(audio_output_t *output)
{
    if (output == NULL) {
        return -1;
    }
    int alsa_result = snd_pcm_drain(output->pcm_handle);
    if (alsa_result < 0 && alsa_result != -EAGAIN) {
        fprintf(stderr, "audio: drain 失败: %s\n", snd_strerror(alsa_result));
        return -1;
    }
    return 0;
}

void audio_output_drop(audio_output_t *output)
{
    if (output == NULL) {
        return;
    }
    /* 切歌必须 drop：只 prepare 会把上一首缓冲里的尾巴接着播出来 */
    snd_pcm_drop(output->pcm_handle);
}

int audio_output_pause(audio_output_t *output)
{
    if (output == NULL) {
        return -1;
    }

    int alsa_result = snd_pcm_pause(output->pcm_handle, 1);
    if (alsa_result < 0) {
        /*
         * 并非所有驱动都实现 PAUSE trigger（返回 -ENOSYS / -EINVAL）。
         * 退化为 drop：暂停期间不写数据，恢复时 prepare 再继续写解码器的下一帧，
         * 代价只是丢掉缓冲里最多一个 buffer 的音频，不会把设备卡在暂停态。
         */
        output->is_paused_by_drop = 1;
        snd_pcm_drop(output->pcm_handle);
        return 0;
    }

    output->is_paused_by_drop = 0;
    return 0;
}

int audio_output_resume(audio_output_t *output)
{
    if (output == NULL) {
        return -1;
    }

    if (output->is_paused_by_drop) {
        int prepare_result = snd_pcm_prepare(output->pcm_handle);
        if (prepare_result < 0) {
            fprintf(stderr, "audio: 暂停恢复 prepare 失败: %s\n",
                    snd_strerror(prepare_result));
            return -1;
        }
        output->is_paused_by_drop = 0;
        return 0;
    }

    int alsa_result = snd_pcm_pause(output->pcm_handle, 0);
    if (alsa_result < 0) {
        fprintf(stderr, "audio: 恢复播放失败: %s\n", snd_strerror(alsa_result));
        return -1;
    }
    return 0;
}

void audio_output_close(audio_output_t *output)
{
    if (output == NULL) {
        return;
    }
    if (output->pcm_handle != NULL) {
        snd_pcm_drop(output->pcm_handle);
        snd_pcm_close(output->pcm_handle);
    }
    free(output);
}

unsigned int audio_output_xrun_count(const audio_output_t *output)
{
    return output != NULL ? output->xrun_count : 0;
}

uint32_t audio_output_sample_rate_hz(const audio_output_t *output)
{
    return output != NULL ? output->sample_rate_hz : 0;
}

int audio_output_period_frame_count(const audio_output_t *output)
{
    return output != NULL ? output->period_frame_count : 0;
}

/*
 * 标定 Speaker 的 dB 曲线：读取 raw 范围，并用最大两档测出每步 dB。
 * 只改一次 Mixer，随后恢复原值；初始化阶段还没有播放，不会造成明显爆音。
 */
static void audio_output_calibrate_speaker_db_curve(void)
{
    has_speaker_db_curve = 0;
    speaker_maximum_centi_db = 0;
    speaker_centi_db_per_step = 0;

    if (speaker_volume_element == NULL) {
        return;
    }

    long raw_minimum = 0;
    long raw_maximum = 0;
    if (snd_mixer_selem_get_playback_volume_range(speaker_volume_element,
                                                  &raw_minimum, &raw_maximum) < 0 ||
        raw_maximum <= raw_minimum) {
        return;
    }

    long original_raw_value = 0;
    if (snd_mixer_selem_get_playback_volume(speaker_volume_element, 0,
                                            &original_raw_value) < 0) {
        return;
    }

    long maximum_centi_db = 0;
    long previous_centi_db = 0;
    snd_mixer_selem_set_playback_volume_all(speaker_volume_element, raw_maximum);
    int maximum_result =
        snd_mixer_selem_get_playback_dB(speaker_volume_element, 0, &maximum_centi_db);
    snd_mixer_selem_set_playback_volume_all(speaker_volume_element, raw_maximum - 1);
    int previous_result =
        snd_mixer_selem_get_playback_dB(speaker_volume_element, 0, &previous_centi_db);

    snd_mixer_selem_set_playback_volume_all(speaker_volume_element, original_raw_value);

    if (maximum_result < 0 || previous_result < 0) {
        return;
    }
    long centi_db_per_step = maximum_centi_db - previous_centi_db;
    if (centi_db_per_step <= 0) {
        return;
    }

    speaker_raw_minimum = raw_minimum;
    speaker_raw_maximum = raw_maximum;
    speaker_maximum_centi_db = maximum_centi_db;
    speaker_centi_db_per_step = centi_db_per_step;
    has_speaker_db_curve = 1;

    /* 板端实测 WM8960：0 dB 在 raw 121 附近，而不是 raw 63；这行日志便于核对 */
    fprintf(stderr, "audio: Speaker 音量曲线 raw %ld..%ld，最大 %.1f dB，%.2f dB/步\n",
            raw_minimum, raw_maximum, maximum_centi_db / 100.0,
            centi_db_per_step / 100.0);
}

int audio_output_mixer_open(char *error_text, size_t error_text_capacity)
{
    if (error_text != NULL && error_text_capacity > 0) {
        error_text[0] = '\0';
    }
    if (system_mixer_handle != NULL && speaker_volume_element != NULL) {
        return 0;
    }

    int alsa_result = snd_mixer_open(&system_mixer_handle, 0);
    if (alsa_result < 0) {
        if (error_text != NULL && error_text_capacity > 0) {
            snprintf(error_text, error_text_capacity, "打开 Mixer 失败: %s",
                     snd_strerror(alsa_result));
        }
        system_mixer_handle = NULL;
        return -1;
    }

    /* 板端只有一个声卡，Mixer 与 PCM 一样挂到 "default" */
    alsa_result = snd_mixer_attach(system_mixer_handle, "default");
    if (alsa_result < 0) {
        goto mixer_failed;
    }
    alsa_result = snd_mixer_selem_register(system_mixer_handle, NULL, NULL);
    if (alsa_result < 0) {
        goto mixer_failed;
    }
    alsa_result = snd_mixer_load(system_mixer_handle);
    if (alsa_result < 0) {
        goto mixer_failed;
    }

    /*
     * 控件名有两套写法：
     *   alsactl 看到的是原始 CTL 名 "Speaker Playback Volume"；
     *   alsa-lib 的 simple mixer 会把 "Playback Volume"/"Switch" 后缀剥掉，名字变成 "Speaker"。
     * 上板实测（wm8960audio）simple mixer 里叫 "Speaker"、DAC 叫 "Playback"，
     * 所以先按剥后缀的名字找，再兼容保留全名的驱动。
     */
    static const char *const volume_element_names[] = {
        "Speaker",
        "Speaker Playback Volume",
        "Playback",
        "Playback Volume",
    };
    const size_t volume_element_name_count =
        sizeof(volume_element_names) / sizeof(volume_element_names[0]);

    snd_mixer_selem_id_t *element_id;
    snd_mixer_selem_id_alloca(&element_id);
    snd_mixer_selem_id_set_index(element_id, 0);

    for (size_t name_index = 0; name_index < volume_element_name_count; name_index++) {
        snd_mixer_selem_id_set_name(element_id, volume_element_names[name_index]);
        speaker_volume_element = snd_mixer_find_selem(system_mixer_handle, element_id);
        if (speaker_volume_element != NULL) {
            if (name_index != 0) {
                fprintf(stderr, "audio: 音量控件使用备选名 %s\n",
                        volume_element_names[name_index]);
            }
            break;
        }
    }

    if (speaker_volume_element == NULL) {
        if (error_text != NULL && error_text_capacity > 0) {
            snprintf(error_text, error_text_capacity,
                     "找不到音量控件（试过 Speaker / Speaker Playback Volume / "
                     "Playback / Playback Volume）");
        }
        snd_mixer_close(system_mixer_handle);
        system_mixer_handle = NULL;
        return -1;
    }

    audio_output_calibrate_speaker_db_curve();

    applied_volume_percent = -1;
    return 0;

mixer_failed:
    if (error_text != NULL && error_text_capacity > 0) {
        snprintf(error_text, error_text_capacity, "配置 Mixer 失败: %s",
                 snd_strerror(alsa_result));
    }
    snd_mixer_close(system_mixer_handle);
    system_mixer_handle = NULL;
    speaker_volume_element = NULL;
    return -1;
}

void audio_output_mixer_close(void)
{
    if (system_mixer_handle != NULL) {
        snd_mixer_close(system_mixer_handle);
        system_mixer_handle = NULL;
    }
    speaker_volume_element = NULL;
    applied_volume_percent = -1;
}

int audio_output_set_volume_percent(int volume_percent)
{
    if (speaker_volume_element == NULL) {
        fprintf(stderr, "audio: 音量控件未打开，无法设置 %d%%\n", volume_percent);
        return -1;
    }

    if (volume_percent < 0) {
        volume_percent = 0;
    } else if (volume_percent > 100) {
        volume_percent = 100;
    }

    long minimum_raw_value = 0;
    long maximum_raw_value = 0;
    int alsa_result = snd_mixer_selem_get_playback_volume_range(
        speaker_volume_element, &minimum_raw_value, &maximum_raw_value);
    if (alsa_result < 0) {
        fprintf(stderr, "audio: 读取 Speaker 音量范围失败: %s\n",
                snd_strerror(alsa_result));
        return -1;
    }
    if (maximum_raw_value <= minimum_raw_value) {
        fprintf(stderr, "audio: Speaker 音量范围异常（%ld–%ld）\n",
                minimum_raw_value, maximum_raw_value);
        return -1;
    }

    /*
     * 百分比 → dB → raw。
     * 不能直接把百分比乘到 raw 上：WM8960 的 Speaker/Headphone 是 1 dB/步，
     * raw 63 已经是 -58 dB，线性映射会让 50% 直接听不见。
     * 这里用 20*log10(percent)：100% = 0 dB、50% ≈ -6 dB、10% = -20 dB，
     * 再按标定出的 dB/步 换算成 raw；0% 写 raw_minimum（静音）。
     */
    long raw_value;
    if (has_speaker_db_curve) {
        if (volume_percent == 0) {
            raw_value = speaker_raw_minimum;
        } else {
            long target_centi_db =
                (long)floor(2000.0 * log10((double)volume_percent / 100.0));
            long step_count = (speaker_maximum_centi_db - target_centi_db) /
                              speaker_centi_db_per_step;
            raw_value = speaker_raw_maximum - step_count;
            if (raw_value < speaker_raw_minimum) {
                raw_value = speaker_raw_minimum;
            }
            if (raw_value > speaker_raw_maximum) {
                raw_value = speaker_raw_maximum;
            }
        }
    } else {
        /* 拿不到 dB 信息时退回线性，至少保证音量可控 */
        raw_value = minimum_raw_value +
                    (maximum_raw_value - minimum_raw_value) * volume_percent / 100;
    }

    /* all=1：左右声道一起写，避免只有一个喇叭响 */
    alsa_result = snd_mixer_selem_set_playback_volume_all(speaker_volume_element,
                                                         raw_value);
    if (alsa_result < 0) {
        fprintf(stderr, "audio: 设置 Speaker 音量 %d%%（原始值 %ld）失败: %s\n",
                volume_percent, raw_value, snd_strerror(alsa_result));
        return -1;
    }

    applied_volume_percent = volume_percent;

    long applied_centi_db = 0;
    if (volume_percent > 0 &&
        snd_mixer_selem_get_playback_dB(speaker_volume_element, 0, &applied_centi_db) == 0) {
        fprintf(stderr, "audio: 音量设为 %d%%（%.1f dB，原始值 %ld/%ld）\n",
                volume_percent, applied_centi_db / 100.0, raw_value, maximum_raw_value);
    } else {
        fprintf(stderr, "audio: 音量设为 %d%%（静音，原始值 %ld/%ld）\n",
                volume_percent, raw_value, maximum_raw_value);
    }
    return 0;
}

int audio_output_get_volume_percent(void)
{
    return applied_volume_percent;
}

