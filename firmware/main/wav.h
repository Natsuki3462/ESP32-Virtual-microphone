/*
 * wav.h - 极简 WAV(RIFF) 头解析（纯 C，无依赖，可在 PC 上单测）
 *
 * 支持：RIFF/WAVE、PCM(1)、IEEE float(3)、WAVE_FORMAT_EXTENSIBLE(0xFFFE)
 *      位深 8/16/24/32，声道 1..8，采样率 8k..192k
 * 不支持：RF64、ADPCM 等压缩格式（会返回 WAV_ERR_UNSUPPORTED）
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WAV_FORMAT_PCM 0x0001
#define WAV_FORMAT_FLOAT 0x0003
#define WAV_FORMAT_EXTENSIBLE 0xFFFE

typedef enum {
    WAV_OK = 0,
    WAV_ERR_NOT_WAV,      /* 不是 RIFF/WAVE */
    WAV_ERR_TRUNCATED,    /* 头不完整 */
    WAV_ERR_NO_FMT,       /* 没有 fmt 块 */
    WAV_ERR_NO_DATA,      /* 没有 data 块 */
    WAV_ERR_UNSUPPORTED,  /* 格式不支持（压缩/位深/声道/采样率越界） */
} wav_result_t;

typedef struct {
    uint16_t audio_format;   /* 已解析：1=PCM, 3=float */
    uint16_t channels;
    uint32_t sample_rate;
    uint16_t bits_per_sample;
    uint16_t block_align;    /* 每帧字节数 */
    uint32_t byte_rate;
    uint32_t data_offset;    /* data 载荷在文件中的偏移 */
    uint32_t data_size;      /* data 载荷字节数（已按文件长度裁剪） */
} wav_info_t;

/*
 * 解析 WAV 头。
 * buf/len : 文件开头的一段（建议 >= 1KB，覆盖 fmt + 前几个块即可）
 * file_size: 整个文件大小，用于裁剪 data_size（data 块大小写 0 或 0xFFFFFFFF 时）
 */
wav_result_t wav_parse(const uint8_t *buf, size_t len, uint64_t file_size, wav_info_t *out);

/* 帧字节数（= block_align，兜底由位深*声道计算） */
uint32_t wav_frame_bytes(const wav_info_t *info);

/* 时长（毫秒） */
uint32_t wav_duration_ms(const wav_info_t *info);

const char *wav_strerror(wav_result_t r);

#ifdef __cplusplus
}
#endif
