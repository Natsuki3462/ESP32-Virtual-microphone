/*
 * status_led.h - 板载 WS2812 状态灯
 *
 * 颜色约定：
 *   U 盘模式    常亮红
 *   麦克风待机  常亮绿
 *   正在注入音频 蓝
 *
 * U 盘模式下的校验灯语（校验由 BOOT 短按触发）：
 *   全部合法   绿闪 2 下 → 回红常亮
 *   有坏文件   蓝闪 2 下 → 回红常亮
 *   没有 WAV   不闪，保持红
 */
#pragma once

#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    STATUS_OFF = 0,
    STATUS_RED,
    STATUS_GREEN,
    STATUS_BLUE,
} status_color_t;

esp_err_t status_led_init(void);

/* 可从任意任务调用；内部有互斥，重复设置同一颜色会直接跳过 */
void status_led_set(status_color_t color);

/*
 * 闪烁：亮 times 次后熄灭，最后恢复成 restore 指定的颜色。
 *
 * 阻塞直到闪完（亮 on_ms / 灭 off_ms 各 times 组），
 * 所以**不要**从 TinyUSB 任务调用 —— MSC 端点会被卡住。
 * 主循环任务里调用是安全的。
 */
void status_led_flash(status_color_t color, int times, uint32_t on_ms, uint32_t off_ms,
                      status_color_t restore);

#ifdef __cplusplus
}
#endif
