/*
 * pcm_ring.h - 单生产者/单消费者环形缓冲（纯 C，无依赖）
 *
 * 用途：播放任务（生产者）把 48k/16bit/mono 的 PCM 写进来，
 *       USB 麦克风回调（消费者，运行在 TinyUSB 任务上下文）从这里取。
 * 约束：只有 1 个生产者 + 1 个消费者；size_t 计数单调递增，天然区分空/满。
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint8_t *buf;
    size_t cap;      /* 容量（字节），建议为帧大小的整数倍 */
    volatile size_t wr; /* 累计写入字节数（只由生产者修改） */
    volatile size_t rd; /* 累计读出字节数（只由消费者修改） */
} pcm_ring_t;

void pcm_ring_init(pcm_ring_t *r, uint8_t *buf, size_t cap);
void pcm_ring_reset(pcm_ring_t *r);
size_t pcm_ring_used(const pcm_ring_t *r);
size_t pcm_ring_free(const pcm_ring_t *r);
/* 返回实际写入字节数（可能少于 len，表示缓冲满） */
size_t pcm_ring_write(pcm_ring_t *r, const void *data, size_t len);
/* 返回实际读出字节数（可能少于 len，表示数据不够） */
size_t pcm_ring_read(pcm_ring_t *r, void *out, size_t len);
/* 预填充：把缓冲区填到不超过 target_bytes（不足则填满），用静音填充 */
void pcm_ring_prefill_silence(pcm_ring_t *r, size_t target_bytes);

#ifdef __cplusplus
}
#endif
