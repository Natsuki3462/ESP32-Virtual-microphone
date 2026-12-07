/*
 * usb_app.h - USB 设备栈启动（UAC 麦克风 或 MSC U 盘）
 */
#pragma once

#include <stdbool.h>

#include "esp_err.h"
#include "mode_mgr.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 按模式初始化 TinyUSB + UAC 组件。仅调用一次，切换模式靠重启。 */
esp_err_t usb_app_start(app_mode_t mode);

/* 主机是否已经枚举并挂载（true = 对面有 USB 主机在取流/挂载） */
bool usb_app_host_mounted(void);

#ifdef __cplusplus
}
#endif
