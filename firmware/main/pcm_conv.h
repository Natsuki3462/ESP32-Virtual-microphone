/*
 * pcm_conv.h - 把任意 WAV 采样格式统一成 48 kHz / 16-bit / 单声道（纯 C，可 PC 单测）
 *
 * 处理链：位深归一化(float) → 多声道下混(平均) → 线性插值重采样
 * 状态跨调用保持，因此可以按任意大小的块喂数据（块内需整帧）。
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "wav.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint16_t src_format;   /* 1=PCM, 3=float */
    uint16_t src_channels;
    uint16_t src_bits;
    uint32_t src_rate;
    uint32_t out_rate;

    double step;           /* 每输出 1 个样本，输入前进多少个帧 */
    double pos;            /* 当前插值相位 [0,1) */
    float prev;            /* 上一个输入帧（mono, -1..1） */
    int have_prev;
} pcm_conv_t;

void pcm_conv_init(pcm_conv_t *c, const wav_info_t *info, uint32_t out_rate);
void pcm_conv_reset(pcm_conv_t *c);

/*
 * 输入 in_len 字节（应为整帧，尾部不足一帧会被忽略），
 * 输出最多 out_cap 个 int16 样本，返回实际写入的样本数。
 */
size_t pcm_conv_process(pcm_conv_t *c, const uint8_t *in, size_t in_len, int16_t *out, size_t out_cap);

#ifdef __cplusplus
}
#endif
