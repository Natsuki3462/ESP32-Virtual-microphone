#include "fatdir.h"

#include <string.h>

/* FAT16 BPB 里的关键偏移（FAT 规范，不是我们自己定的） */
#define BPB_BYTES_PER_SEC   0x0B   /* u16 */
#define BPB_SEC_PER_CLUS    0x0D   /* u8  */
#define BPB_RSVD_SEC_CNT    0x0E   /* u16 */
#define BPB_NUM_FATS        0x10   /* u8  */
#define BPB_ROOT_ENT_CNT    0x11   /* u16 */
#define BPB_FAT_SZ16        0x16   /* u16 */
#define BPB_FAT_SZ32        0x24   /* u32 */

static uint16_t rd_u16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void add_range(fatdir_map_t *map, uint32_t begin, uint32_t end)
{
    if (map->count >= FATDIR_MAX_RANGES || begin >= end) {
        return;
    }
    map->range[map->count].begin = begin;
    map->range[map->count].end = end;
    map->count++;
}

bool fatdir_parse(const uint8_t *boot, uint32_t part_size, fatdir_map_t *map)
{
    if (map == NULL) {
        return false;
    }
    memset(map, 0, sizeof(*map));

    if (boot == NULL || part_size == 0) {
        return false;
    }
    /* 0x55AA 签名缺失 = 未格式化，没有目录区可谈 */
    if (boot[510] != 0x55 || boot[511] != 0xAA) {
        return false;
    }

    const uint16_t bps = rd_u16(boot + BPB_BYTES_PER_SEC);
    const uint16_t rsvd = rd_u16(boot + BPB_RSVD_SEC_CNT);
    const uint8_t nfat = boot[BPB_NUM_FATS];
    const uint16_t rootent = rd_u16(boot + BPB_ROOT_ENT_CNT);
    const uint16_t fatsz16 = rd_u16(boot + BPB_FAT_SZ16);
    const uint32_t fatsz32 = rd_u32(boot + BPB_FAT_SZ32);
    const uint32_t fatsz = fatsz16 ? (uint32_t)fatsz16 : fatsz32;

    /* 扇区必须是 512：不是的话我们的 ERASE_SECTOR 对齐假设就不成立 */
    if (bps != 512 || nfat == 0 || fatsz == 0 || rsvd == 0) {
        return false;
    }

    map->bytes_per_sector = bps;
    map->root_entries = rootent;
    map->is_fat32 = (rootent == 0);
    map->valid = true;

    const uint8_t spc = boot[BPB_SEC_PER_CLUS];
    map->cluster_bytes = (uint32_t)spc * bps;

    /* 保留区：引导扇区 + FSInfo + 备份引导（FAT32），卷标换代也写这里 */
    add_range(map, 0, (uint32_t)rsvd * bps);

    const uint32_t fat_end_sec = (uint32_t)rsvd + (uint32_t)nfat * fatsz;
    const uint32_t root_sec = ((uint32_t)rootent * 32 + bps - 1) / bps;

    /*
     * FAT12/16 的根目录紧跟 FAT 区，位置固定，直接算。
     * FAT 区本身刻意不加入：写目录项那次 cache_load() 会先把挂着的 FAT 扇区
     * 刷出去，顺序天然正确，跳过它能省掉拷贝大文件时十几倍的擦写。
     */
    if (root_sec > 0) {
        uint32_t begin = fat_end_sec * bps;
        uint32_t end = (fat_end_sec + root_sec) * bps;
        if (end > part_size) {
            end = part_size;
        }
        add_range(map, begin, end);
        map->data_start = end;
    } else {
        /* FAT32：根目录是簇，数据区紧随 FAT 区之后 */
        map->data_start = fat_end_sec * bps;
    }
    if (map->data_start > part_size) {
        map->data_start = part_size;
    }
    return true;
}

bool fatdir_hits(const fatdir_map_t *map, uint32_t begin, uint32_t end)
{
    if (map == NULL || !map->valid || begin >= end) {
        return false;
    }
    for (int i = 0; i < map->count; i++) {
        if (begin < map->range[i].end && end > map->range[i].begin) {
            return true;
        }
    }
    return false;
}

bool fatdir_covers_boot(const fatdir_map_t *map)
{
    if (map == NULL || !map->valid || map->count == 0) {
        return false;
    }
    return map->range[0].begin == 0 && map->range[0].end > 0;
}

/* ---------------- 根目录项遍历 ---------------- */

#define DIRENT_SIZE      32
#define ATTR_READ_ONLY   0x01
#define ATTR_VOLUME_ID   0x08
#define ATTR_DIRECTORY   0x10
#define ATTR_LONG_NAME   0x0F   /* 只读|隐藏|系统|卷标 四个位全置 */

/*
 * 长文件名条目结构：1 字节序号 + 5 个 UTF-16 字符 + 1 属性 + 1 类型 +
 * 1 校验 + 6 个字符 + 2 个字符 + 2 簇号。共 13 个字符。
 * 序号最高位 0x40 表示这是物理上的第一段（存放文件名的尾部）。
 * 磁盘上的物理顺序是倒序：seq=N, N-1, ..., 1，紧接着才是 8.3 短名条目。
 */
#define LFN_CHARS_PER_ENTRY 13
#define LFN_MAX_CHARS       260

/* 把一段 UTF-16 字符写到 dst 的 base 偏移处；返回写入后"有效长度"的增量终点 */
static bool lfn_put(uint16_t *dst, int base, const uint8_t *p, int count)
{
    for (int i = 0; i < count; i++) {
        uint16_t ch = rd_u16(p + i * 2);
        if (base >= LFN_MAX_CHARS) {
            return true;                  /* 满了，后面还有内容但装不下 */
        }
        dst[base + i] = ch;
        if (ch == 0x0000) {
            return false;                 /* 遇到终止符：本段有效内容到此为止 */
        }
    }
    return true;
}

/* UTF-16 -> UTF-8（只处理 BMP，代理对跳过，文件名用不到） */
static int utf16_to_utf8(const uint16_t *src, int n, char *out, int cap)
{
    int o = 0;
    for (int i = 0; i < n && o < cap - 1; i++) {
        uint32_t c = src[i];
        if (c == 0x0000) {
            break;
        }
        if (c < 0x80) {
            out[o++] = (char)c;
        } else if (c < 0x800) {
            if (o + 2 > cap - 1) break;
            out[o++] = (char)(0xC0 | (c >> 6));
            out[o++] = (char)(0x80 | (c & 0x3F));
        } else {
            if (o + 3 > cap - 1) break;
            out[o++] = (char)(0xE0 | (c >> 12));
            out[o++] = (char)(0x80 | ((c >> 6) & 0x3F));
            out[o++] = (char)(0x80 | (c & 0x3F));
        }
    }
    out[o] = '\0';
    return o;
}

uint32_t fatdir_walk(const uint8_t *dir, size_t len, fatdir_entry_cb_t cb, void *user)
{
    if (dir == NULL || cb == NULL) {
        return 0;
    }

    uint32_t count = 0;
    uint16_t lfn[LFN_MAX_CHARS];
    bool lfn_used = false;      /* 本条目是否累积到了长文件名 */

    memset(lfn, 0, sizeof(lfn));

    for (size_t off = 0; off + DIRENT_SIZE <= len; off += DIRENT_SIZE) {
        const uint8_t *e = dir + off;

        if (e[0] == 0x00) {
            break;                       /* 之后全是空槽，目录到此结束 */
        }
        if (e[0] == 0xE5) {
            memset(lfn, 0, sizeof(lfn));  /* 已删除条目，丢弃挂着的长文件名 */
            lfn_used = false;
            continue;
        }

        const uint8_t attr = e[11];
        if ((attr & 0x3F) == ATTR_LONG_NAME) {
            const int seq = e[0] & 0x1F;
            if (e[0] & 0x40) {
                /* 物理上的第一段：清空旧内容，从这段开始重新累积 */
                memset(lfn, 0, sizeof(lfn));
                lfn_used = true;
            }
            if (seq >= 1 && seq <= 20) {
                const int base = (seq - 1) * LFN_CHARS_PER_ENTRY;
                bool more = lfn_put(lfn, base, e + 1, 5);
                if (more) more = lfn_put(lfn, base + 5, e + 14, 6);
                if (more) lfn_put(lfn, base + 11, e + 28, 2);
            }
            continue;
        }

        fatdir_entry_t ent;
        memset(&ent, 0, sizeof(ent));
        ent.attr = attr;
        ent.is_dir = (attr & ATTR_DIRECTORY) != 0;
        ent.is_volume_label = (attr & ATTR_VOLUME_ID) != 0;
        ent.size = rd_u32(e + 28);
        ent.first_cluster = rd_u16(e + 26);

        if (lfn_used) {
            utf16_to_utf8(lfn, LFN_MAX_CHARS, ent.name, FATDIR_NAME_MAX);
        }
        if (ent.name[0] == '\0') {
            /* 没有长文件名（或解析失败）：退回 8.3 短名 */
            int o = 0;
            for (int i = 0; i < 8 && e[i] != ' '; i++) {
                if (o < FATDIR_NAME_MAX - 1) ent.name[o++] = (char)e[i];
            }
            if (e[8] != ' ') {
                if (o < FATDIR_NAME_MAX - 1) ent.name[o++] = '.';
                for (int i = 8; i < 11 && e[i] != ' '; i++) {
                    if (o < FATDIR_NAME_MAX - 1) ent.name[o++] = (char)e[i];
                }
            }
            ent.name[o] = '\0';
        }

        memset(lfn, 0, sizeof(lfn));
        lfn_used = false;

        if (ent.is_volume_label) {
            continue;                    /* 卷标不是文件，不报告 */
        }
        count++;
        if (!cb(&ent, user)) {
            break;
        }
    }
    return count;
}
