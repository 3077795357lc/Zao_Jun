/*
 * audio_decoder.c — WAV / MP3 解码到 S16 立体声
 *
 * 数据来源：本地 .wav / .mp3 文件
 * 处理过程：dr_wav / dr_mp3 按帧解出 S16；单声道复制成左右两路，双声道原样输出
 * 数据去向：audio_output 的 snd_pcm_writei；本模块不碰 ALSA 设备
 * 线程归属：Phase 2 由命令行主线程调用；Phase 3 起只允许播放线程调用
 */
#include "audio_decoder.h"

#define DR_WAV_IMPLEMENTATION
#include "dr_wav.h"
#define DR_MP3_IMPLEMENTATION
#include "dr_mp3.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* 每次最多解 4096 帧：44.1kHz 下约 93ms，和 ALSA buffer 对齐，内存约 16KB */
#define AUDIO_DECODER_SCRATCH_FRAME_COUNT 4096

/* 输出声道数固定为 2，单声道源在这里补齐，audio_output 不需要知道源文件几个声道 */
#define AUDIO_DECODER_OUTPUT_CHANNEL_COUNT 2

typedef enum {
    AUDIO_DECODER_KIND_WAV = 0,
    AUDIO_DECODER_KIND_MP3,
} audio_decoder_kind_t;

struct audio_decoder {
    audio_decoder_kind_t kind;
    drwav wav_decoder;
    drmp3 mp3_decoder;
    audio_decoder_info_t info;
    int16_t *decode_scratch;      /* 容量为 AUDIO_DECODER_SCRATCH_FRAME_COUNT 帧，按源声道数存放 */
    int scratch_frame_capacity;
};

/* 不区分大小写地取最后一个扩展名，没有扩展名返回 NULL */
static const char *audio_decoder_find_extension(const char *audio_file_path)
{
    const char *last_dot = strrchr(audio_file_path, '.');
    const char *last_slash = strrchr(audio_file_path, '/');
    if (last_dot == NULL || (last_slash != NULL && last_dot < last_slash)) {
        return NULL;
    }
    return last_dot;
}

bool audio_decoder_path_is_supported(const char *audio_file_path)
{
    if (audio_file_path == NULL) {
        return false;
    }
    const char *extension = audio_decoder_find_extension(audio_file_path);
    if (extension == NULL) {
        return false;
    }
    return strcasecmp(extension, ".wav") == 0 || strcasecmp(extension, ".mp3") == 0;
}

static void audio_decoder_report_error(char *error_text,
                                       size_t error_text_capacity,
                                       const char *audio_file_path,
                                       const char *reason)
{
    if (error_text == NULL || error_text_capacity == 0) {
        return;
    }
    snprintf(error_text, error_text_capacity, "打开 %s 失败: %s", audio_file_path, reason);
}

audio_decoder_t *audio_decoder_open(const char *audio_file_path,
                                    char *error_text,
                                    size_t error_text_capacity)
{
    if (error_text != NULL && error_text_capacity > 0) {
        error_text[0] = '\0';
    }
    if (audio_file_path == NULL) {
        audio_decoder_report_error(error_text, error_text_capacity, "(空路径)", "路径为空");
        return NULL;
    }
    if (!audio_decoder_path_is_supported(audio_file_path)) {
        audio_decoder_report_error(error_text, error_text_capacity, audio_file_path,
                                   "只支持 .wav 或 .mp3");
        return NULL;
    }

    audio_decoder_t *decoder = calloc(1, sizeof(*decoder));
    if (decoder == NULL) {
        audio_decoder_report_error(error_text, error_text_capacity, audio_file_path,
                                   "内存不足");
        return NULL;
    }

    /* 先确认文件能打开：dr_wav/dr_mp3 初始化失败时无法区分“文件不存在”和“格式坏”，
     * 这里用 errno 给出真实原因，排查时不用猜 */
    FILE *probe_file = fopen(audio_file_path, "rb");
    if (probe_file == NULL) {
        audio_decoder_report_error(error_text, error_text_capacity, audio_file_path,
                                   strerror(errno));
        free(decoder);
        return NULL;
    }
    fclose(probe_file);

    const char *extension = audio_decoder_find_extension(audio_file_path);
    if (strcasecmp(extension, ".wav") == 0) {
        decoder->kind = AUDIO_DECODER_KIND_WAV;
        if (!drwav_init_file(&decoder->wav_decoder, audio_file_path, NULL)) {
            audio_decoder_report_error(error_text, error_text_capacity, audio_file_path,
                                       "不是有效的 WAV（可能为空、截断或格式不支持）");
            free(decoder);
            return NULL;
        }
        /* dr_wav 没有提供 rate/channels 的 getter，这几个字段是公开结构体成员 */
        decoder->info.format_name = "WAV";
        decoder->info.sample_rate_hz = decoder->wav_decoder.sampleRate;
        decoder->info.source_channel_count = decoder->wav_decoder.channels;
        decoder->info.source_bits_per_sample = decoder->wav_decoder.bitsPerSample;
        decoder->info.total_frame_count = decoder->wav_decoder.totalPCMFrameCount;
    } else {
        decoder->kind = AUDIO_DECODER_KIND_MP3;
        if (!drmp3_init_file(&decoder->mp3_decoder, audio_file_path, NULL)) {
            audio_decoder_report_error(error_text, error_text_capacity, audio_file_path,
                                       "不是有效的 MP3（可能为空、截断或扩展名造假）");
            free(decoder);
            return NULL;
        }
        /* 同理，dr_mp3 的采样率与声道数也是结构体公开成员 */
        decoder->info.format_name = "MP3";
        decoder->info.sample_rate_hz = decoder->mp3_decoder.sampleRate;
        decoder->info.source_channel_count = decoder->mp3_decoder.channels;
        decoder->info.source_bits_per_sample = 16;
        decoder->info.total_frame_count = drmp3_get_pcm_frame_count(&decoder->mp3_decoder);
    }

    if (decoder->info.source_channel_count < 1 ||
        decoder->info.source_channel_count > 2) {
        audio_decoder_report_error(error_text, error_text_capacity, audio_file_path,
                                   "只支持 1~2 声道");
        goto open_failed;
    }
    if (decoder->info.sample_rate_hz < 8000 ||
        decoder->info.sample_rate_hz > 192000) {
        audio_decoder_report_error(error_text, error_text_capacity, audio_file_path,
                                   "采样率超出 8k~192k 范围");
        goto open_failed;
    }

    if (decoder->info.total_frame_count > 0) {
        uint64_t duration_ms =
            decoder->info.total_frame_count * 1000ULL / decoder->info.sample_rate_hz;
        decoder->info.duration_ms =
            duration_ms > UINT32_MAX ? UINT32_MAX : (uint32_t)duration_ms;
    }

    decoder->scratch_frame_capacity = AUDIO_DECODER_SCRATCH_FRAME_COUNT;
    size_t scratch_sample_count = (size_t)decoder->scratch_frame_capacity *
                                  decoder->info.source_channel_count;
    decoder->decode_scratch = malloc(scratch_sample_count * sizeof(int16_t));
    if (decoder->decode_scratch == NULL) {
        audio_decoder_report_error(error_text, error_text_capacity, audio_file_path,
                                   "解码缓冲分配失败");
        goto open_failed;
    }

    return decoder;

open_failed:
    if (decoder->kind == AUDIO_DECODER_KIND_WAV) {
        drwav_uninit(&decoder->wav_decoder);
    } else {
        drmp3_uninit(&decoder->mp3_decoder);
    }
    free(decoder->decode_scratch);
    free(decoder);
    return NULL;
}

int audio_decoder_read_stereo(audio_decoder_t *decoder,
                              int16_t *stereo_frame_buffer,
                              int max_frame_count)
{
    if (decoder == NULL || stereo_frame_buffer == NULL || max_frame_count <= 0) {
        return -1;
    }

    int frame_count_to_read = max_frame_count;
    if (frame_count_to_read > decoder->scratch_frame_capacity) {
        frame_count_to_read = decoder->scratch_frame_capacity;
    }

    uint64_t decoded_frame_count = 0;
    if (decoder->kind == AUDIO_DECODER_KIND_WAV) {
        decoded_frame_count = drwav_read_pcm_frames_s16(
            &decoder->wav_decoder, (drwav_uint64)frame_count_to_read,
            decoder->decode_scratch);
    } else {
        decoded_frame_count = drmp3_read_pcm_frames_s16(
            &decoder->mp3_decoder, (drmp3_uint64)frame_count_to_read,
            decoder->decode_scratch);
    }

    if (decoded_frame_count == 0) {
        return 0;   /* 正常读完；坏帧无法继续时也按结束处理，由上层决定是否换歌 */
    }

    int decoded_frames = (int)decoded_frame_count;
    if (decoder->info.source_channel_count == AUDIO_DECODER_OUTPUT_CHANNEL_COUNT) {
        memcpy(stereo_frame_buffer, decoder->decode_scratch,
               (size_t)decoded_frames * AUDIO_DECODER_OUTPUT_CHANNEL_COUNT *
                   sizeof(int16_t));
    } else {
        /* 单声道：同一个样本写左右两路，音量与听感保持一致 */
        for (int frame_index = 0; frame_index < decoded_frames; frame_index++) {
            int16_t mono_sample = decoder->decode_scratch[frame_index];
            stereo_frame_buffer[frame_index * 2] = mono_sample;
            stereo_frame_buffer[frame_index * 2 + 1] = mono_sample;
        }
    }
    return decoded_frames;
}

const audio_decoder_info_t *audio_decoder_get_info(const audio_decoder_t *decoder)
{
    return decoder != NULL ? &decoder->info : NULL;
}

void audio_decoder_close(audio_decoder_t *decoder)
{
    if (decoder == NULL) {
        return;
    }
    if (decoder->kind == AUDIO_DECODER_KIND_WAV) {
        drwav_uninit(&decoder->wav_decoder);
    } else {
        drmp3_uninit(&decoder->mp3_decoder);
    }
    free(decoder->decode_scratch);
    free(decoder);
}
