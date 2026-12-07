#include "pcm_conv.h"

#include <string.h>

static float clampf(float v, float lo, float hi)
{
    if (v < lo) {
        return lo;
    }
    if (v > hi) {
        return hi;
    }
    return v;
}

void pcm_conv_init(pcm_conv_t *c, const wav_info_t *info, uint32_t out_rate)
{
    memset(c, 0, sizeof(*c));
    c->src_format = info->audio_format;
    c->src_channels = info->channels ? info->channels : 1;
    c->src_bits = info->bits_per_sample;
    c->src_rate = info->sample_rate ? info->sample_rate : out_rate;
    c->out_rate = out_rate;
    c->step = (double)c->src_rate / (double)c->out_rate;
    c->pos = 0.0;
    c->have_prev = 0;
}

void pcm_conv_reset(pcm_conv_t *c)
{
    c->pos = 0.0;
    c->prev = 0.0f;
    c->have_prev = 0;
}

/* 把一帧（channels 个样本）转成 mono float，范围 -1..1 */
static float frame_to_mono(const pcm_conv_t *c, const uint8_t *p)
{
    const int ch = c->src_channels;
    float acc = 0.0f;

    if (c->src_format == WAV_FORMAT_FLOAT) {
        for (int i = 0; i < ch; i++) {
            float v;
            memcpy(&v, p + (size_t)i * 4, 4);
            acc += clampf(v, -1.0f, 1.0f);
        }
        return acc / (float)ch;
    }

    switch (c->src_bits) {
    case 8: {
        const uint8_t *s = p;
        for (int i = 0; i < ch; i++) {
            acc += ((float)s[i] - 128.0f) / 128.0f;
        }
        break;
    }
    case 16: {
        for (int i = 0; i < ch; i++) {
            int16_t v;
            memcpy(&v, p + (size_t)i * 2, 2);
            acc += (float)v / 32768.0f;
        }
        break;
    }
    case 24: {
        for (int i = 0; i < ch; i++) {
            const uint8_t *s = p + (size_t)i * 3;
            int32_t v = (int32_t)((uint32_t)s[0] << 8 | (uint32_t)s[1] << 16 | (uint32_t)s[2] << 24);
            acc += (float)(v >> 8) / 8388608.0f;
        }
        break;
    }
    case 32: {
        for (int i = 0; i < ch; i++) {
            int32_t v;
            memcpy(&v, p + (size_t)i * 4, 4);
            acc += (float)((double)v / 2147483648.0);
        }
        break;
    }
    default:
        break;
    }
    return acc / (float)ch;
}

size_t pcm_conv_process(pcm_conv_t *c, const uint8_t *in, size_t in_len, int16_t *out, size_t out_cap)
{
    const size_t bytes_per_sample = (c->src_format == WAV_FORMAT_FLOAT) ? 4u : ((c->src_bits + 7u) / 8u);
    const size_t frame_bytes = bytes_per_sample * c->src_channels;
    if (frame_bytes == 0 || in == NULL || out == NULL) {
        return 0;
    }

    const size_t frames = in_len / frame_bytes;
    size_t n_out = 0;

    for (size_t f = 0; f < frames; f++) {
        const float cur = frame_to_mono(c, in + f * frame_bytes);

        if (!c->have_prev) {
            /* 第一帧只作为插值基准，不产出样本（跨块状态因此保持一致） */
            c->prev = cur;
            c->have_prev = 1;
            continue;
        }

        while (c->pos < 1.0) {
            if (n_out >= out_cap) {
                return n_out; /* 调用方缓冲不够，本次停止（相位状态保留，下次继续） */
            }
            const float v = c->prev + (cur - c->prev) * (float)c->pos;
            const float s = clampf(v, -1.0f, 1.0f) * 32767.0f;
            out[n_out++] = (int16_t)(s >= 0 ? (s + 0.5f) : (s - 0.5f));
            c->pos += c->step;
        }
        c->pos -= 1.0;
        c->prev = cur;
    }
    return n_out;
}
