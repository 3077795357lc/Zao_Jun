/*
 * audio_output.h — ALSA PCM 播放输出
 *
 * 数据来源：audio_decoder 解出的 S16_LE 交错立体声帧
 * 处理过程：按 period 写入 PCM 设备；短写补写，EPIPE 重新 prepare，ESTRPIPE 先 resume；
 *           音量走同一张声卡的 Mixer 控件（Speaker Playback Volume），不做软件衰减
 * 数据去向：内核 pcmC0D0p 环形缓冲 → WM8960 Codec → 喇叭；xrun 次数回给调用方
 * 线程归属：Phase 2 由命令行主线程调用；Phase 3 起只允许播放线程调用；
 *           Mixer 接口额外允许 audio_player_init 在播放线程启动前调用一次
 */
#ifndef AUDIO_OUTPUT_H
#define AUDIO_OUTPUT_H

#include <stddef.h>
#include <stdint.h>

/* 句柄内部只保存 PCM 设备与统计，调用方不要拆开访问 */
typedef struct audio_output audio_output_t;

typedef struct {
    const char *pcm_device_name;      /* 例如 "plughw:0,0" */
    int period_frame_count;           /* 一个 period 的帧数，44.1kHz 下 1024 帧约 23ms */
    int buffer_period_count;          /* buffer 由几个 period 组成，4 个约 93ms，给 GUI/文件 IO 留余量 */
    int start_threshold_frame_count;  /* 缓冲填到多少帧才启动；小于 0 表示用整个 buffer */
} audio_output_settings_t;

/* 填入本项目的默认值：plughw:0,0 / 1024 帧 / 4 个 period */
void audio_output_settings_init(audio_output_settings_t *settings);

/*
 * 打开并配置播放设备。
 * 失败返回 NULL，并把“设备名 + ALSA 错误”写进 error_text。
 * 采样率按源文件原样设置，不做软件重采样；首次 open 遇到 -EBUSY 会短重试（约 200ms）。
 */
audio_output_t *audio_output_open(const audio_output_settings_t *settings,
                                  uint32_t sample_rate_hz,
                                  uint16_t channel_count,
                                  char *error_text,
                                  size_t error_text_capacity);

/*
 * 复用已打开的句柄播放下一首：drop 旧数据 → 重新下发 hw_params/sw_params → prepare。
 * 采样率变化时也必须调用本函数（内部会重设 hw_params），调用方不需要先 close。
 * 返回 0 表示可以开始写 PCM；-1 表示句柄已不可用，调用方应 close 后重新 open。
 * 这条路径是为了避免“每次切歌都关掉再打开声卡”在单核板上偶发的 -EBUSY。
 */
int audio_output_reuse(audio_output_t *output,
                       uint32_t sample_rate_hz,
                       uint16_t channel_count);

/*
 * 把 frame_count 帧全部写进设备（内部处理短写与 xrun）。
 * 返回 0 表示这一块完整写进去了；-1 表示不可恢复，调用方应停止当前曲目。
 */
int audio_output_write_frames(audio_output_t *output,
                              const int16_t *interleaved_frame_buffer,
                              int frame_count);

/* 等缓冲区里的数据真正播完；歌曲正常结束时调用 */
int audio_output_drain(audio_output_t *output);

/* 立刻丢弃未播数据；切歌/停止时调用，避免上一首的尾巴串到下一首 */
void audio_output_drop(audio_output_t *output);

/*
 * 暂停/继续播放，不关闭设备。
 * 驱动支持 snd_pcm_pause 时缓冲原样保留，恢复延迟最低；
 * 不支持时退化为 drop + prepare（会丢掉最多一个 buffer 的音频，但不会卡死）。
 */
int audio_output_pause(audio_output_t *output);
int audio_output_resume(audio_output_t *output);

/* 关闭设备；内部先 drop，保证不会把残留数据留给下一次 open */
void audio_output_close(audio_output_t *output);

unsigned int audio_output_xrun_count(const audio_output_t *output);
uint32_t audio_output_sample_rate_hz(const audio_output_t *output);
int audio_output_period_frame_count(const audio_output_t *output);

/*
 * 硬件音量（WM8960 Mixer）。
 * 与 PCM 句柄无关：IDLE、没有打开过声卡时也能调音量，所以由模块级单例持有 Mixer。
 * 失败返回 -1 并把“控件名 + ALSA 错误”写进 error_text；成功返回 0。
 * 线程归属：open/close 只允许 init/shutdown 调用；set/get 只允许播放线程调用，内部不加锁。
 */
int audio_output_mixer_open(char *error_text, size_t error_text_capacity);
void audio_output_mixer_close(void);

/*
 * percent 取 0–100，按 20*log10(percent) 换算成 dB 再写控件：
 * 100% ≈ 0 dB、50% ≈ -6 dB、10% ≈ -20 dB，0% 写最小值（静音）。
 * 不能按控件 raw 值做线性映射：WM8960 的 Speaker 是 1 dB/步，
 * raw 63 已经是 -58 dB，线性算出来的“50%”会听不见（4.9 的 dB 曲线在这里落地）。
 */
int audio_output_set_volume_percent(int volume_percent);

/* 最近一次成功写入的音量；尚未设置或 Mixer 不可用返回 -1 */
int audio_output_get_volume_percent(void);

#endif /* AUDIO_OUTPUT_H */
