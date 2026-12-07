/*
 * disk_check.h - U 盘模式下的"落盘校验"
 *
 * 为什么需要：主机显示"文件已存在 154 KB"只代表它自己的缓存有元数据，
 * 设备上目录项的 size 字段可能还是 0（见 storage.c 关于目录区写透的注释）。
 * 用户在 U 盘模式下短按 BOOT，就读一遍根目录、逐个验 WAV 头，用灯语告诉他
 * "现在可以安全拔线/切模式了"。
 *
 * 关键约束：U 盘模式下 FAT **不能挂载**（MSC 正在裸块读写同一份数据，
 * 两个 FAT 驱动并发会写坏盘）。所以这里直接解析引导扇区和根目录区，
 * 不经过 FatFs。
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    DISK_CHECK_NO_WAV = 0,   /* 根目录里没有 .wav —— 不报灯，保持红灯 */
    DISK_CHECK_OK,           /* 全部合法 —— 绿闪两下 */
    DISK_CHECK_BAD,          /* 至少一个不合法 —— 蓝闪两下 */
    DISK_CHECK_ERROR,        /* 存储不可用 / 卷未格式化 —— 不报灯 */
} disk_check_result_t;

typedef struct {
    disk_check_result_t result;
    uint16_t wav_total;      /* 扫到的 .wav 个数 */
    uint16_t wav_bad;        /* 其中不合格的个数 */
    uint32_t total_bytes;    /* 合格 wav 的字节总和（用于日志） */
    char first_bad[64];      /* 第一个不合格的文件名 */
    const char *first_bad_why; /* 不合格原因（静态字符串） */
} disk_check_report_t;

/*
 * 执行一次校验。会顺带把 4KB 写回缓存刷进 Flash
 * （storage_raw_read 进来先 cache_flush），所以"校验通过"等价于"已落盘"。
 *
 * 调用上下文：主循环任务。内部会读 Flash，耗时约 10~30 ms，不要从
 * TinyUSB 任务或中断里调用。
 */
disk_check_result_t disk_check_run(disk_check_report_t *rep);

/* 一句人话的结果描述，用于串口日志 */
const char *disk_check_str(disk_check_result_t r);

#ifdef __cplusplus
}
#endif
