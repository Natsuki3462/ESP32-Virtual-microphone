/*
 * mic_stream.h - 麦克风数据通路：PCM 环形缓冲 + UAC 输入回调
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t mic_stream_init(void);

/* 供 uac_device_init 使用的 input_cb：始终返回 len 字节（不足补静音），
 * 保证主机侧看到连续不断的音频流，不会因欠载而断流。 */
esp_err_t mic_stream_input_cb(uint8_t *buf, size_t len, size_t *bytes_read, void *cb_ctx);

/* 写入 PCM（48k/16bit/mono），返回实际写入字节数（缓冲满时 < len） */
size_t mic_stream_push(const void *data, size_t len);
size_t mic_stream_free(void);
size_t mic_stream_used(void);

/* 丢弃缓冲内所有数据（重新播放前用，避免先播出上一轮的尾巴） */
void mic_stream_flush(void);

#ifdef __cplusplus
}
#endif
