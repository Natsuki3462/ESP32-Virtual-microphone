#include "wav.h"

#include <string.h>

static uint16_t rd_u16(const uint8_t *p)
{
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int chunk_id_is(const uint8_t *p, const char *id)
{
    return memcmp(p, id, 4) == 0;
}

const char *wav_strerror(wav_result_t r)
{
    switch (r) {
    case WAV_OK:
        return "ok";
    case WAV_ERR_NOT_WAV:
        return "not a RIFF/WAVE file";
    case WAV_ERR_TRUNCATED:
        return "header truncated";
    case WAV_ERR_NO_FMT:
        return "missing fmt chunk";
    case WAV_ERR_NO_DATA:
        return "missing data chunk";
    case WAV_ERR_UNSUPPORTED:
        return "unsupported wav format";
    default:
        return "unknown";
    }
}

uint32_t wav_frame_bytes(const wav_info_t *info)
{
    if (info->block_align) {
        return info->block_align;
    }
    return (uint32_t)info->channels * ((info->bits_per_sample + 7u) / 8u);
}

uint32_t wav_duration_ms(const wav_info_t *info)
{
    if (info->byte_rate == 0) {
        return 0;
    }
    return (uint32_t)(((uint64_t)info->data_size * 1000ull) / info->byte_rate);
}

wav_result_t wav_parse(const uint8_t *buf, size_t len, uint64_t file_size, wav_info_t *out)
{
    if (out == NULL) {
        return WAV_ERR_TRUNCATED;
    }
    memset(out, 0, sizeof(*out));

    if (buf == NULL || len < 12) {
        return WAV_ERR_TRUNCATED;
    }
    if (!chunk_id_is(buf, "RIFF") || !chunk_id_is(buf + 8, "WAVE")) {
        return WAV_ERR_NOT_WAV;
    }

    int have_fmt = 0;
    int have_data = 0;
    size_t pos = 12;

    /* 遍历 chunk。头部通常在前 1KB 内，但有些文件 fmt 前有 JUNK/LIST 块，这里全走一遍。 */
    while (pos + 8 <= len) {
        const uint8_t *ck = buf + pos;
        uint32_t ck_size = rd_u32(ck + 4);
        size_t body = pos + 8;
        uint64_t remain_in_file = (file_size > body) ? (file_size - body) : 0;

        if (chunk_id_is(ck, "fmt ")) {
            if (ck_size < 16 || body + 16 > len) {
                return WAV_ERR_TRUNCATED;
            }
            const uint8_t *f = buf + body;
            uint16_t fmt = rd_u16(f + 0);
            uint16_t ch = rd_u16(f + 2);
            uint32_t rate = rd_u32(f + 4);
            uint16_t block_align = rd_u16(f + 12);
            uint16_t bits = rd_u16(f + 14);

            if (fmt == WAV_FORMAT_EXTENSIBLE) {
                /* cbSize(2) validbits(2) channelmask(4) subformat GUID(16)，GUID 前 2 字节即真实格式 */
                if (ck_size < 40 || body + 40 > len) {
                    return WAV_ERR_TRUNCATED;
                }
                fmt = rd_u16(f + 24);
                if (bits == 0) {
                    bits = rd_u16(f + 18);
                }
            }
            if (fmt != WAV_FORMAT_PCM && fmt != WAV_FORMAT_FLOAT) {
                return WAV_ERR_UNSUPPORTED;
            }
            if (ch == 0 || ch > 8) {
                return WAV_ERR_UNSUPPORTED;
            }
            if (bits != 8 && bits != 16 && bits != 24 && bits != 32) {
                return WAV_ERR_UNSUPPORTED;
            }
            if (rate < 8000 || rate > 192000) {
                return WAV_ERR_UNSUPPORTED;
            }
            out->audio_format = fmt;
            out->channels = ch;
            out->sample_rate = rate;
            out->bits_per_sample = bits;
            out->block_align = block_align ? block_align : (uint16_t)(ch * ((bits + 7) / 8));
            out->byte_rate = rd_u32(f + 8);
            if (out->byte_rate == 0) {
                out->byte_rate = out->sample_rate * out->block_align;
            }
            have_fmt = 1;
        } else if (chunk_id_is(ck, "data")) {
            uint64_t size = ck_size;
            /* 流式写出的 WAV 常见 0 或 0xFFFFFFFF，用文件剩余长度兜底 */
            if (size == 0 || size == 0xFFFFFFFFull || size > remain_in_file) {
                size = remain_in_file;
            }
            out->data_offset = (uint32_t)body;
            out->data_size = (uint32_t)size;
            have_data = 1;
            break; /* data 之后不再需要解析 */
        }

        /* chunk 按偶数字节对齐 */
        size_t advance = (size_t)ck_size + (ck_size & 1u);
        if (body + advance <= pos + 8) { /* 防御：ck_size 异常导致死循环 */
            break;
        }
        pos = body + advance;
    }

    if (!have_fmt) {
        return WAV_ERR_NO_FMT;
    }
    if (!have_data) {
        return WAV_ERR_NO_DATA;
    }
    if (out->data_size < wav_frame_bytes(out)) {
        return WAV_ERR_NO_DATA;
    }
    /* 只保留整帧 */
    out->data_size -= out->data_size % wav_frame_bytes(out);
    return WAV_OK;
}
