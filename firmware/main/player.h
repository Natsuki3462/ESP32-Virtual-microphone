/*
 * player.h - 播放任务
 *
 * 策略：
 *   - storage 根目录下只有一个 WAV 时播它；有多个时播修改时间最新的那个
 *   - 由短按 BOOT 触发播放（麦克风模式），播放中再按则从头重播
 *   - 播放期间状态灯为蓝色，结束后回到常驻绿色
 */
#pragma once

#include <stdbool.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t player_start(void);

/* 正在播放中（含缓冲排空阶段） */
bool player_is_playing(void);

/* 当前/上次播放的文件路径（没有则为空串），供日志显示 */
const char *player_current_track(void);

#ifdef __cplusplus
}
#endif
