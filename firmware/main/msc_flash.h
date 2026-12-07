/*
 * msc_flash.h - TinyUSB MSC 回调（把 storage 分区当 U 盘暴露）
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t msc_flash_init(void);

#ifdef __cplusplus
}
#endif
