/*
 * fatdir.h - 从 FAT 引导扇区算出"必须立即落盘"的区域
 *
 * 背景见 storage.c 里的长注释：4KB 读改写缓存只有一个槽位，主机回写目录项
 * (size=真值) 那一次更新最容易滞留在缓存里，拔线就变成 0 字节文件。
 *
 * 这里只做纯计算，不碰 Flash —— 于是主机端单测可以拿合成的引导扇区直接验。
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FATDIR_MAX_RANGES 4

typedef struct {
    uint32_t begin;   /* 字节偏移，含 */
    uint32_t end;     /* 字节偏移，不含 */
} fatdir_range_t;

typedef struct {
    fatdir_range_t range[FATDIR_MAX_RANGES];
    int count;
    uint32_t bytes_per_sector;
    uint16_t root_entries;   /* 0 = FAT32 */
    uint32_t cluster_bytes;  /* SecPerClus * BytsPerSec */
    uint32_t data_start;     /* 数据区起始字节偏移（首簇号 2 的位置） */
    bool is_fat32;
    bool valid;
} fatdir_map_t;

/*
 * 解析引导扇区。boot 至少 512 字节。
 * 返回 false 表示不是有效 FAT 卷（签名不对 / BPB 参数异常），此时 map 被清零。
 */
bool fatdir_parse(const uint8_t *boot, uint32_t part_size, fatdir_map_t *map);

/* ---- 根目录项遍历（用于 U 盘模式下的落盘校验） ---- */

#define FATDIR_NAME_MAX 64

typedef struct {
    char name[FATDIR_NAME_MAX];  /* UTF-8；有长文件名时用长名，否则 8.3 */
    uint32_t size;               /* 字节数（目录为 0） */
    uint16_t first_cluster;
    uint8_t attr;
    bool is_dir;
    bool is_volume_label;
} fatdir_entry_t;

/* 返回 false 可提前结束遍历 */
typedef bool (*fatdir_entry_cb_t)(const fatdir_entry_t *e, void *user);

/*
 * 遍历一段根目录区字节流。
 * dir/len 必须是完整的根目录区（fatdir_map_t 的 range[1]），
 * 因为长文件名条目会跨 32 字节项累积。返回有效条目数。
 */
uint32_t fatdir_walk(const uint8_t *dir, size_t len, fatdir_entry_cb_t cb, void *user);

/* [begin, end) 是否与某个"必须立即落盘"的区域相交 */
bool fatdir_hits(const fatdir_map_t *map, uint32_t begin, uint32_t end);

/* 范围里是否包含引导扇区（用于判断需不需要重解析） */
bool fatdir_covers_boot(const fatdir_map_t *map);

#ifdef __cplusplus
}
#endif
