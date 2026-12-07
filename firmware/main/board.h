/*
 * board.h - 板级与音频参数
 */
#pragma once

#include "driver/gpio.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- BOOT 按键（ESP32-S3 核心板板载，低电平有效） ---- */
#define BOARD_BOOT_GPIO             GPIO_NUM_0
#define BOARD_BOOT_PRESSED_LEVEL    0
#define BOARD_BOOT_LONGPRESS_MS     3000   /* 长按 ≥3s 切换模式（松开时生效） */
#define BOARD_BOOT_SHORTPRESS_MS    600    /* 短按上限：麦克风模式下触发播放/重播 */

/* ---- 状态灯（板载 WS2812，多数 N8R8 核心板为 GPIO48） ----
 * 若你的板子 RGB 灯在别的引脚，改 BOARD_STATUS_LED_GPIO 即可；
 * 没有板载灯的板子把它设成 -1 关闭。 */
#define BOARD_STATUS_LED_GPIO       48
#define BOARD_STATUS_LED_BRIGHTNESS 40     /* 0-255，常亮不宜太刺眼 */

/* ---- 对外音频格式（USB 麦克风固定参数，手机端最兼容） ---- */
#define AUDIO_OUT_RATE              48000
#define AUDIO_OUT_CHANNELS          1
#define AUDIO_OUT_BITS              16
#define AUDIO_OUT_FRAME_BYTES       (AUDIO_OUT_CHANNELS * (AUDIO_OUT_BITS / 8))
#define AUDIO_BYTES_PER_MS          (AUDIO_OUT_RATE / 1000 * AUDIO_OUT_FRAME_BYTES)   /* 96 B/ms */

/* ---- 存储 ---- */
#define STORAGE_PARTITION_LABEL     "storage"
#define STORAGE_MOUNT_POINT         "/storage"

/* ---- 播放缓冲 ---- */
#define PLAYER_RING_BYTES           (32 * 1024)   /* ≈340 ms 缓冲，兼顾抗抖动与延迟 */
#define PLAYER_PREFILL_BYTES        (8 * 1024)    /* 启动预填充 ≈85 ms */

#ifdef __cplusplus
}
#endif
