#include "status_led.h"

#include "board.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#if BOARD_STATUS_LED_GPIO >= 0
#include "driver/rmt_tx.h"
#endif

static const char *TAG = "led";

#if BOARD_STATUS_LED_GPIO >= 0

/* WS2812: 1.25us 位周期。10MHz 分辨率下 1 tick = 100ns
 *   bit0 = 高 0.4us + 低 0.8us
 *   bit1 = 高 0.8us + 低 0.4us
 * 数据帧后保持低电平 >50us 即复位（RMT 空闲电平为低，天然满足） */
#define LED_RES_HZ       (10 * 1000 * 1000)
#define LED_T0H_TICKS    4
#define LED_T0L_TICKS    8
#define LED_T1H_TICKS    8
#define LED_T1L_TICKS    4

static rmt_channel_handle_t s_tx;
static rmt_encoder_handle_t s_enc;
static SemaphoreHandle_t s_mux;
static status_color_t s_current = STATUS_OFF;
static bool s_ready;

static void color_to_rgb(status_color_t c, uint8_t *r, uint8_t *g, uint8_t *b)
{
    const uint8_t k = BOARD_STATUS_LED_BRIGHTNESS;
    *r = 0;
    *g = 0;
    *b = 0;
    switch (c) {
    case STATUS_RED:
        *r = k;
        break;
    case STATUS_GREEN:
        *g = k;
        break;
    case STATUS_BLUE:
        *b = k;
        break;
    default:
        break;
    }
}

esp_err_t status_led_init(void)
{
    rmt_tx_channel_config_t tx_cfg = {
        .gpio_num = (gpio_num_t)BOARD_STATUS_LED_GPIO,
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = LED_RES_HZ,
        .mem_block_symbols = 96,        /* 3 字节 = 48 symbol，留足余量（须为 48 的整数倍） */
        .trans_queue_depth = 4,
    };
    esp_err_t err = rmt_new_tx_channel(&tx_cfg, &s_tx);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "RMT 通道创建失败: %s", esp_err_to_name(err));
        return err;
    }

    rmt_bytes_encoder_config_t enc_cfg = {
        .bit0 = { .level0 = 1, .duration0 = LED_T0H_TICKS, .level1 = 0, .duration1 = LED_T0L_TICKS },
        .bit1 = { .level0 = 1, .duration0 = LED_T1H_TICKS, .level1 = 0, .duration1 = LED_T1L_TICKS },
        .flags = { .msb_first = 1 },
    };
    err = rmt_new_bytes_encoder(&enc_cfg, &s_enc);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "RMT 编码器创建失败: %s", esp_err_to_name(err));
        return err;
    }

    err = rmt_enable(s_tx);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "RMT 使能失败: %s", esp_err_to_name(err));
        return err;
    }

    s_mux = xSemaphoreCreateMutex();
    if (s_mux == NULL) {
        return ESP_ERR_NO_MEM;
    }

    s_ready = true;
    ESP_LOGI(TAG, "状态灯就绪 (WS2812 @ GPIO%d)", BOARD_STATUS_LED_GPIO);
    status_led_set(STATUS_OFF);
    return ESP_OK;
}

void status_led_set(status_color_t color)
{
    if (!s_ready) {
        return;
    }
    if (color == s_current) {
        return;                          /* 避免同一颜色反复占用 RMT */
    }
    if (xSemaphoreTake(s_mux, pdMS_TO_TICKS(50)) != pdTRUE) {
        return;
    }

    uint8_t r, g, b;
    color_to_rgb(color, &r, &g, &b);
    uint8_t grb[3] = { g, r, b };        /* WS2812 的线上顺序是 GRB */

    rmt_transmit_config_t tx_cfg = { .loop_count = 0 };
    if (rmt_transmit(s_tx, s_enc, grb, sizeof(grb), &tx_cfg) == ESP_OK) {
        rmt_tx_wait_all_done(s_tx, 20);
        s_current = color;
    }
    xSemaphoreGive(s_mux);
}

void status_led_flash(status_color_t color, int times, uint32_t on_ms, uint32_t off_ms,
                      status_color_t restore)
{
    if (!s_ready || times <= 0) {
        return;
    }
    for (int i = 0; i < times; i++) {
        status_led_set(color);
        vTaskDelay(pdMS_TO_TICKS(on_ms));
        status_led_set(STATUS_OFF);
        if (i + 1 < times) {
            vTaskDelay(pdMS_TO_TICKS(off_ms));
        }
    }
    /* 闪完停一下再回基础色，让"灭→红"这一跳看得清 */
    vTaskDelay(pdMS_TO_TICKS(off_ms));
    status_led_set(restore);
}

#else  /* 没有板载灯 */

esp_err_t status_led_init(void)
{
    ESP_LOGI(TAG, "状态灯已禁用 (BOARD_STATUS_LED_GPIO = -1)");
    return ESP_OK;
}

void status_led_set(status_color_t color)
{
    (void)color;
}

void status_led_flash(status_color_t color, int times, uint32_t on_ms, uint32_t off_ms,
                      status_color_t restore)
{
    (void)color;
    (void)times;
    (void)on_ms;
    (void)off_ms;
    (void)restore;
}

#endif
