/*
 * audio_decoder.h — 统一的 WAV / MP3 解码接口
 *
 * 数据来源：本地 .wav / .mp3 文件
 * 处理过程：按扩展名选择 dr_wav 或 dr_mp3，解出的样本统一成 S16_LE 立体声
 * 数据去向：交给 audio_output 写入 /dev/snd/pcmC0D0p
 * 线程归属：Phase 2 由命令行主线程调用；Phase 3 起只允许播放线程调用
 */
#ifndef AUDIO_DECODER_H
#define AUDIO_DECODER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* 句柄里装着 dr_wav / dr_mp3 的解码状态，调用方不要拆开访问 */
typedef struct audio_decoder audio_decoder_t;

typedef struct {
    const char *format_name;           /* "WAV" 或 "MP3" */
    uint32_t sample_rate_hz;           /* 源文件采样率，不做重采样 */
    uint16_t source_channel_count;     /* 源文件声道数，单声道在读取时复制成双声道 */
    uint16_t source_bits_per_sample;   /* 源文件位深；MP3 解码后固定为 16 */
    uint64_t total_frame_count;        /* 未知时（部分 MP3）为 0 */
    uint32_t duration_ms;              /* 未知时为 0 */
} audio_decoder_info_t;

/* 只按扩展名判断，不打开文件；用于命令行提前给出“不支持”的提示 */
bool audio_decoder_path_is_supported(const char *audio_file_path);

/*
 * 打开文件并读取头部信息。
 * 成功返回句柄；失败返回 NULL，并把“路径 + 原因”写进 error_text。
 * 坏文件（空文件、扩展名造假、截断）必须在这里被拦住，不能留到播放循环里。
 */
audio_decoder_t *audio_decoder_open(const char *audio_file_path,
                                    char *error_text,
                                    size_t error_text_capacity);

/*
 * 读取最多 max_frame_count 帧，输出总是 S16_LE 交错立体声。
 * 返回实际帧数；0 表示正常结束；-1 表示解码出错。
 * 单声道源会把每个样本复制到左右两路，保证调用方永远按 2 声道处理。
 */
int audio_decoder_read_stereo(audio_decoder_t *decoder,
                              int16_t *stereo_frame_buffer,
                              int max_frame_count);

const audio_decoder_info_t *audio_decoder_get_info(const audio_decoder_t *decoder);

void audio_decoder_close(audio_decoder_t *decoder);

#endif /* AUDIO_DECODER_H */
