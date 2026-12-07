/*
 * storage.h - storage 分区（裸 FAT）访问
 *
 * 麦克风模式：FAT 只读挂载（不启用 wear levelling，与 U 盘模式语义一致）
 * U 盘模式  ：以裸分区方式提供 512B 块读写给 TinyUSB MSC
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "esp_partition.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t storage_init(void);
const esp_partition_t *storage_partition(void);
uint32_t storage_size(void);

/* FAT 只读挂载 / 卸载 */
esp_err_t storage_mount_ro(void);
esp_err_t storage_unmount_ro(void);
bool storage_is_mounted(void);

/* 裸分区访问（MSC / 镜像校验用），内部按 4KB 扇区做读改写缓存 */
esp_err_t storage_raw_read(uint32_t offset, void *buf, size_t len);
esp_err_t storage_raw_write(uint32_t offset, const void *buf, size_t len);
esp_err_t storage_raw_sync(void);

/* 诊断用：读改写缓存里是否还有未落盘的数据 */
bool storage_cache_is_dirty(void);

/*
 * 诊断用：本次上电以来，因为写到了引导扇区 / 根目录而立即落盘的次数。
 * 只要往 U 盘里拷过文件，这个数就应该从 0 涨上去 —— 它是"0 字节根治"
 * 确实生效的观测点，比推断可靠。
 */
uint32_t storage_passthru_flush_count(void);

/* 分区首扇区看起来是否像 FAT 卷（未格式化时给用户提示） */
bool storage_looks_formatted(void);

#ifdef __cplusplus
}
#endif
