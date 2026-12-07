#include "msc_flash.h"

#include <string.h>

#include "board.h"
#include "esp_log.h"
#include "storage.h"
#include "tusb.h"

static const char *TAG = "msc";

#define MSC_BLOCK_SIZE 512

/* TinyUSB 0.19 的 msc.h 未定义该枚举，直接用 SCSI 规范里的 opcode */
#ifndef SCSI_CMD_SYNCHRONIZE_CACHE10
#define SCSI_CMD_SYNCHRONIZE_CACHE10 0x35
#endif

esp_err_t msc_flash_init(void)
{
    if (!storage_partition()) {
        return ESP_ERR_INVALID_STATE;
    }
    ESP_LOGI(TAG, "U 盘容量 %lu KB (%lu 块 x 512B)",
             (unsigned long)(storage_size() / 1024),
             (unsigned long)(storage_size() / MSC_BLOCK_SIZE));
    return ESP_OK;
}

/* ---- TinyUSB MSC 回调 ---- */

void tud_msc_inquiry_cb(uint8_t lun, uint8_t vendor_id[8], uint8_t product_id[16], uint8_t product_rev[4])
{
    (void)lun;
    const char vid[] = "ESP32S3";
    const char pid[] = "Audio Disk";
    const char rev[] = "1.00";

    memset(vendor_id, ' ', 8);
    memset(product_id, ' ', 16);
    memset(product_rev, ' ', 4);
    memcpy(vendor_id, vid, strlen(vid));
    memcpy(product_id, pid, strlen(pid));
    memcpy(product_rev, rev, strlen(rev));
}

bool tud_msc_test_unit_ready_cb(uint8_t lun)
{
    (void)lun;
    return true;
}

void tud_msc_capacity_cb(uint8_t lun, uint32_t *block_count, uint16_t *block_size)
{
    (void)lun;
    *block_count = storage_size() / MSC_BLOCK_SIZE;
    *block_size = MSC_BLOCK_SIZE;
}

bool tud_msc_is_writable_cb(uint8_t lun)
{
    (void)lun;
    return true;
}

bool tud_msc_start_stop_cb(uint8_t lun, uint8_t power_condition, bool start, bool load_eject)
{
    (void)lun;
    (void)power_condition;
    if (load_eject && !start) {
        /* 主机弹出：把缓存刷干净，避免拔线丢数据 */
        storage_raw_sync();
        ESP_LOGI(TAG, "主机已弹出，缓存已同步");
    }
    return true;
}

int32_t tud_msc_read10_cb(uint8_t lun, uint32_t lba, uint32_t offset, void *buffer, uint32_t bufsize)
{
    (void)lun;
    uint32_t addr = lba * MSC_BLOCK_SIZE + offset;
    if (addr + bufsize > storage_size()) {
        return -1;
    }
    if (storage_raw_read(addr, buffer, bufsize) != ESP_OK) {
        return -1;
    }
    return (int32_t)bufsize;
}

int32_t tud_msc_write10_cb(uint8_t lun, uint32_t lba, uint32_t offset, uint8_t *buffer, uint32_t bufsize)
{
    (void)lun;
    uint32_t addr = lba * MSC_BLOCK_SIZE + offset;
    if (addr + bufsize > storage_size()) {
        return -1;
    }
    if (storage_raw_write(addr, buffer, bufsize) != ESP_OK) {
        return -1;
    }
    return (int32_t)bufsize;
}

int32_t tud_msc_scsi_cb(uint8_t lun, uint8_t const scsi_cmd[16], void *buffer, uint16_t bufsize)
{
    (void)lun;
    (void)buffer;
    (void)bufsize;

    switch (scsi_cmd[0]) {
    case SCSI_CMD_SYNCHRONIZE_CACHE10:
        storage_raw_sync();
        return 0;
    default:
        /* 未处理命令：让 TinyUSB 回 STALL */
        return -1;
    }
}
