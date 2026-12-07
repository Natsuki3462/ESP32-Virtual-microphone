#include "disk_check.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "fatdir.h"
#include "storage.h"
#include "wav.h"

static const char *TAG = "chk";

#define BOOT_BYTES   512
/* 根目录区最多读这么多。本项目是 32 扇区 = 16 KB（512 项），
 * 覆盖到这个上限就够了；更大的根目录只校验前一段。 */
#define ROOT_MAX     (16 * 1024)
/* 读首簇用来验 WAV 头。512 B 足够覆盖 44 字节头 + 常见 fmt/data 位置。 */
#define HEAD_BYTES   512
/* 太小就不可能是正常录音（44 字节头 + 至少半个扇区数据） */
#define MIN_WAV_SIZE 512

static uint8_t s_boot[BOOT_BYTES];
static uint8_t s_root[ROOT_MAX];
static uint8_t s_head[HEAD_BYTES];

/* 收集阶段：只记数量与第一个坏文件，避免为每个文件分配内存 */
typedef struct {
    const fatdir_map_t *map;
    disk_check_report_t *rep;
} walk_ctx_t;

static bool name_is_wav(const char *name)
{
    size_t n = strlen(name);
    if (n < 5) {
        return false;
    }
    const char *ext = name + n - 4;
    return ext[0] == '.' &&
           (ext[1] == 'w' || ext[1] == 'W') &&
           (ext[2] == 'a' || ext[2] == 'A') &&
           (ext[3] == 'v' || ext[3] == 'V');
}

/*
 * 读某个簇的第一个扇区，喂给 wav_parse 验头。
 * 返回 NULL 表示通过，否则返回失败原因。
 */
static const char *validate_wav(const fatdir_map_t *map, const fatdir_entry_t *e)
{
    if (e->size <= 44) {
        return "只有 44 字节或更少（目录项在、内容不在）";
    }
    if (e->size < MIN_WAV_SIZE) {
        return "小得不像正常录音";
    }
    if (e->first_cluster < 2) {
        return "首簇号为 0（数据簇没有分配）";
    }
    if (!map->valid || map->cluster_bytes == 0) {
        return "文件系统参数不可用";
    }

    const uint64_t off = (uint64_t)map->data_start +
                         (uint64_t)(e->first_cluster - 2) * map->cluster_bytes;
    if (off + HEAD_BYTES > storage_size()) {
        return "首簇超出分区范围";
    }

    if (storage_raw_read((uint32_t)off, s_head, HEAD_BYTES) != ESP_OK) {
        return "读首簇失败";
    }

    wav_info_t info;
    wav_result_t wr = wav_parse(s_head, HEAD_BYTES, e->size, &info);
    if (wr != WAV_OK) {
        return wav_strerror(wr);
    }
    if (info.data_size == 0) {
        return "data 块为空";
    }
    if (info.data_offset >= e->size) {
        return "音频数据起点超过文件大小";
    }
    return NULL;
}

static bool on_entry(const fatdir_entry_t *e, void *user)
{
    walk_ctx_t *ctx = (walk_ctx_t *)user;

    if (e->is_dir || !name_is_wav(e->name)) {
        return true;                 /* 继续扫 */
    }

    ctx->rep->wav_total++;

    const char *why = validate_wav(ctx->map, e);
    if (why == NULL) {
        ctx->rep->total_bytes += e->size;
        return true;
    }

    ctx->rep->wav_bad++;
    if (ctx->rep->first_bad[0] == '\0') {
        snprintf(ctx->rep->first_bad, sizeof(ctx->rep->first_bad), "%s", e->name);
        ctx->rep->first_bad_why = why;
    }
    ESP_LOGW(TAG, "不合格: %s (%lu 字节) —— %s", e->name, (unsigned long)e->size, why);
    return true;
}

disk_check_result_t disk_check_run(disk_check_report_t *rep)
{
    disk_check_report_t local;
    if (rep == NULL) {
        rep = &local;
    }
    memset(rep, 0, sizeof(*rep));
    rep->first_bad_why = "";

    const esp_partition_t *part = storage_partition();
    if (part == NULL) {
        rep->result = DISK_CHECK_ERROR;
        return rep->result;
    }

    /* 1) 引导扇区 -> 卷布局 */
    fatdir_map_t map;
    if (storage_raw_read(0, s_boot, BOOT_BYTES) != ESP_OK) {
        rep->result = DISK_CHECK_ERROR;
        return rep->result;
    }
    if (!fatdir_parse(s_boot, storage_size(), &map)) {
        ESP_LOGW(TAG, "引导扇区不像 FAT 卷，跳过校验");
        rep->result = DISK_CHECK_ERROR;
        return rep->result;
    }
    if (map.is_fat32 || map.count < 2 || map.range[1].begin == 0) {
        /* FAT32 的根目录是簇链，这里不支持；本项目分区是 FAT16 */
        ESP_LOGW(TAG, "根目录不在固定区（FAT32），跳过校验");
        rep->result = DISK_CHECK_ERROR;
        return rep->result;
    }

    /* 2) 读根目录区 */
    uint32_t root_off = map.range[1].begin;
    uint32_t root_len = map.range[1].end - map.range[1].begin;
    if (root_len > ROOT_MAX) {
        root_len = ROOT_MAX;
    }
    if (storage_raw_read(root_off, s_root, root_len) != ESP_OK) {
        rep->result = DISK_CHECK_ERROR;
        return rep->result;
    }

    /* 3) 逐个验 */
    walk_ctx_t ctx = { .map = &map, .rep = rep };
    fatdir_walk(s_root, root_len, on_entry, &ctx);

    if (rep->wav_total == 0) {
        rep->result = DISK_CHECK_NO_WAV;
    } else if (rep->wav_bad > 0) {
        rep->result = DISK_CHECK_BAD;
    } else {
        rep->result = DISK_CHECK_OK;
    }
    return rep->result;
}

const char *disk_check_str(disk_check_result_t r)
{
    switch (r) {
    case DISK_CHECK_NO_WAV:
        return "没有 WAV";
    case DISK_CHECK_OK:
        return "全部合法";
    case DISK_CHECK_BAD:
        return "存在坏文件";
    default:
        return "无法校验";
    }
}
