/*
 * mode_mgr.h - 运行模式（U 盘 / 麦克风）持久化 + BOOT 按键
 *
 * 按键行为：
 *   长按 ≥3s（松开生效） → 切换模式并重启
 *   短按 <0.6s
 *     麦克风模式 → 开始播放 / 播放中重头再播
 *     U 盘模式   → 校验盘里的 WAV 是否已完整落盘，用灯语报结果
 *                  （绿闪 2 下 = 全部合法且已落盘，可以安全拔线）
 */
#pragma once

#include <stdbool.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    APP_MODE_MIC = 0,   /* UAC 麦克风（默认） */
    APP_MODE_MSC = 1,   /* USB 大容量存储（U 盘） */
} app_mode_t;

/* 初始化 NVS 并读取当前模式（无记录时默认麦克风模式） */
esp_err_t mode_mgr_init(void);

app_mode_t mode_mgr_current(void);

/* 保存模式并重启（正常不返回） */
esp_err_t mode_mgr_save(app_mode_t mode);
void mode_mgr_restart(void);

/* 启动 BOOT 按键任务 */
esp_err_t mode_mgr_start_button_task(void);

/* 取走一次"播放/重播"请求（短按，麦克风模式），无请求返回 false */
bool mode_mgr_take_play_request(void);

/* 取走一次"校验磁盘"请求（短按，U 盘模式），无请求返回 false */
bool mode_mgr_take_check_request(void);

const char *mode_mgr_name(app_mode_t mode);

#ifdef __cplusplus
}
#endif
