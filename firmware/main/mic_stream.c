#include "mic_stream.h"

#include <string.h>

#include "board.h"
#include "esp_log.h"
#include "pcm_ring.h"

static const char *TAG = "mic";

static uint8_t s_ring_buf[PLAYER_RING_BYTES];
static pcm_ring_t s_ring;

esp_err_t mic_stream_init(void)
{
    pcm_ring_init(&s_ring, s_ring_buf, sizeof(s_ring_buf));
    ESP_LOGI(TAG, "PCM 缓冲 %u KB", (unsigned)(sizeof(s_ring_buf) / 1024));
    return ESP_OK;
}

esp_err_t mic_stream_input_cb(uint8_t *buf, size_t len, size_t *bytes_read, void *cb_ctx)
{
    (void)cb_ctx;
    if (buf == NULL || bytes_read == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    size_t got = pcm_ring_read(&s_ring, buf, len);
    if (got < len) {
        memset(buf + got, 0, len - got);
    }
    *bytes_read = len;   /* 恒定输出，主机侧时钟稳定 */
    return ESP_OK;
}

size_t mic_stream_push(const void *data, size_t len)
{
    return pcm_ring_write(&s_ring, data, len);
}

size_t mic_stream_free(void)
{
    return pcm_ring_free(&s_ring);
}

size_t mic_stream_used(void)
{
    return pcm_ring_used(&s_ring);
}

void mic_stream_flush(void)
{
    /* 用"读空"而不是 reset 计数器：USB 回调可能正在并发读，
     * 直接把 wr/rd 清零会让它算出错误的可用长度。 */
    uint8_t tmp[256];
    while (pcm_ring_read(&s_ring, tmp, sizeof(tmp)) > 0) {
        /* discard */
    }
}
