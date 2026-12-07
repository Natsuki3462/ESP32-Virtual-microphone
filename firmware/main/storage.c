#include "storage.h"

#include <string.h>

#include "board.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "fatdir.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "storage";

#define ERASE_SECTOR   4096
#define BLOCK_SIZE     512

static const esp_partition_t *s_part;
static bool s_mounted;

/*
 * 4KB 扇区读改写缓存：MSC 以 512B 为单位写入，直接写会让每个块都擦一次。
 *
 * 并发保护是必须的：这三个变量原来只在 TinyUSB 任务里被访问（MSC 回调 + 弹出回调
 * 都在同一个任务里串行跑），所以裸访问没出问题。但模式切换现在会从按键任务里
 * 调用 storage_raw_sync()（见 mode_mgr_restart），一旦和 USB 写入并发，就可能
 * 同时 erase 同一个扇区、或往正被擦除的缓存里 memcpy，把盘写坏。
 *
 * 用递归互斥量：公开 API 入口加锁，内部 static 函数（cache_load/cache_flush）
 * 保持无锁，这样既保证原子性又不需要在内部重复加锁。
 */
static uint8_t s_cache[ERASE_SECTOR] __attribute__((aligned(4)));
static int32_t s_cache_idx = -1;
static bool s_cache_dirty;
static SemaphoreHandle_t s_lock;

/*
 * ---- 目录区写透：根治"文件变成 0 字节" ----
 *
 * 问题是怎么产生的：主机写入一个文件的顺序是
 *
 *     建目录项(size=0) -> 写 FAT -> 写数据簇(几百个扇区) -> 回写目录项(size=真值)
 *
 * 而 4KB 读改写缓存只有**一个**槽位，写数据簇时每一次换扇区都会把上一个脏扇区
 * 挤出去。于是"size=0 的目录项"在写数据的早期就被提交进了 Flash，而真正有用的
 * **最后一次目录项更新，恰好留在缓存里**。它要等到换扇区、2 秒周期回写、或主机
 * 发 SYNCHRONIZE CACHE（正常弹出才发）才落盘。拔线发生在这之前 ->
 * 目录项永远是 size=0、首簇=0，但 FAT 链已经提交 -> 主机看到 0 字节文件，
 * Android 的 fsck 把那一串没人指认的簇搬进 LOST.DIR。
 *
 * 修法：不对全盘写透（那会让 512B 一次回调的写放大 8 倍），只把"丢了就会变成
 * 0 字节"的区域改成写完立刻落盘 —— 也就是引导扇区所在保留区 + 根目录区。
 *
 * FAT 区刻意**不**写透：写目录项那次 storage_raw_write 一进来就会 cache_load()
 * 把挂着的 FAT 扇区先刷出去，再写目录项，写完立刻 flush —— 天然是"FAT 先、
 * 目录项后"，两者同时持久。跳过 FAT 区还省掉了拷贝大文件时十几倍的擦写。
 */
static fatdir_map_t s_pt;
static uint32_t s_pt_flush;      /* 因写目录区而立即落盘的次数（诊断） */

/*
 * 从引导扇区解析出目录区范围。只在 storage_init() 里调用一次，此时还没有并发，
 * 不需要拿锁。解析失败就退化成原来的行为（全部走缓存），不会更糟。
 */
static void passthru_init(void)
{
    uint8_t boot[BLOCK_SIZE];
    if (esp_partition_read(s_part, 0, boot, sizeof(boot)) != ESP_OK) {
        return;
    }
    if (!fatdir_parse(boot, storage_size(), &s_pt)) {
        ESP_LOGD(TAG, "引导扇区不像 FAT 卷，目录写透未启用（走纯缓存路径）");
        return;
    }
    if (s_pt.is_fat32) {
        /* FAT32 的根目录是普通簇，位置随簇链浮动，这里不追 */
        ESP_LOGW(TAG, "FAT32 根目录不在固定区，写透只覆盖保留区（建议把本分区格式化为 FAT16）");
        return;
    }
    ESP_LOGI(TAG, "目录区写透已启用: 保留区 [0, %lu) + 根目录 [%lu, %lu) 字节（%u 项）",
             (unsigned long)s_pt.range[0].end,
             (unsigned long)(s_pt.count > 1 ? s_pt.range[1].begin : 0),
             (unsigned long)(s_pt.count > 1 ? s_pt.range[1].end : 0),
             (unsigned)s_pt.root_entries);
}

static esp_err_t storage_lock(void)
{
    if (s_lock == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    return (xSemaphoreTakeRecursive(s_lock, portMAX_DELAY) == pdTRUE) ? ESP_OK : ESP_ERR_TIMEOUT;
}

static void storage_unlock(void)
{
    if (s_lock != NULL) {
        (void)xSemaphoreGiveRecursive(s_lock);
    }
}

static esp_err_t cache_flush(void)
{
    if (s_cache_idx < 0 || !s_cache_dirty) {
        return ESP_OK;
    }
    size_t off = (size_t)s_cache_idx * ERASE_SECTOR;
    esp_err_t err = esp_partition_erase_range(s_part, off, ERASE_SECTOR);
    if (err == ESP_OK) {
        err = esp_partition_write(s_part, off, s_cache, ERASE_SECTOR);
    }
    if (err == ESP_OK) {
        s_cache_dirty = false;
    } else {
        ESP_LOGE(TAG, "扇区写回失败 @0x%x: %s", (unsigned)off, esp_err_to_name(err));
    }
    return err;
}

static esp_err_t cache_load(int32_t idx)
{
    if (s_cache_idx == idx) {
        return ESP_OK;
    }
    esp_err_t err = cache_flush();
    if (err != ESP_OK) {
        return err;
    }
    if (idx >= 0) {
        err = esp_partition_read(s_part, (size_t)idx * ERASE_SECTOR, s_cache, ERASE_SECTOR);
        if (err != ESP_OK) {
            s_cache_idx = -1;
            return err;
        }
    }
    s_cache_idx = idx;
    s_cache_dirty = false;
    return ESP_OK;
}

esp_err_t storage_init(void)
{
    if (s_lock == NULL) {
        s_lock = xSemaphoreCreateRecursiveMutex();
        if (s_lock == NULL) {
            ESP_LOGE(TAG, "创建存储互斥量失败");
            return ESP_ERR_NO_MEM;
        }
    }
    if (s_part) {
        return ESP_OK;
    }
    s_part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_FAT,
                                      STORAGE_PARTITION_LABEL);
    if (s_part == NULL) {
        ESP_LOGE(TAG, "找不到分区 '%s'，检查 partitions.csv", STORAGE_PARTITION_LABEL);
        return ESP_ERR_NOT_FOUND;
    }
    ESP_LOGI(TAG, "storage 分区: offset=0x%lx size=%lu KB", (unsigned long)s_part->address,
             (unsigned long)(s_part->size / 1024));
    s_cache_idx = -1;
    s_cache_dirty = false;
    /* 只在初始化时解析一次。若之后在主机上重新格式化，重启一次即可生效。 */
    passthru_init();
    return ESP_OK;
}

const esp_partition_t *storage_partition(void)
{
    return s_part;
}

uint32_t storage_size(void)
{
    return s_part ? s_part->size : 0;
}

esp_err_t storage_raw_read(uint32_t offset, void *buf, size_t len)
{
    if (!s_part) {
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t err = storage_lock();
    if (err != ESP_OK) {
        return err;
    }
    /* 保证读到的是刚写下去的数据 */
    err = cache_flush();
    if (err == ESP_OK) {
        err = esp_partition_read(s_part, offset, buf, len);
    }
    storage_unlock();
    return err;
}

esp_err_t storage_raw_write(uint32_t offset, const void *buf, size_t len)
{
    if (!s_part) {
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t err = storage_lock();
    if (err != ESP_OK) {
        return err;
    }
    const uint32_t begin = offset;
    /* 整个多扇区写入都在锁内完成，避免中途被其它写者插进来打乱缓存 */
    const uint8_t *src = (const uint8_t *)buf;
    while (len > 0) {
        int32_t idx = (int32_t)(offset / ERASE_SECTOR);
        size_t in = offset % ERASE_SECTOR;
        size_t n = ERASE_SECTOR - in;
        if (n > len) {
            n = len;
        }
        err = cache_load(idx);
        if (err != ESP_OK) {
            break;
        }
        memcpy(s_cache + in, src, n);
        s_cache_dirty = true;
        offset += n;
        src += n;
        len -= n;
    }
    /*
     * 写到了引导扇区 / 目录项 -> 立刻落盘。
     *
     * 这一步是"0 字节文件"的根治点：主机回写目录项(size=真值)时，我们当场
     * 把它提交进 Flash，而不是等换扇区 / 2 秒周期 / 主机弹出。之后主机再怎么
     * 拔线，目录项都已经是对的。
     */
    if (fatdir_hits(&s_pt, begin, offset)) {
        esp_err_t ferr = cache_flush();
        if (ferr == ESP_OK) {
            /*
             * 只在第一次打日志：这是"0 字节根治"生效的可观测证据，
             * 之后每写一次目录项都会走到这里，全打会淹掉串口。
             */
            if (s_pt_flush == 0) {
                ESP_LOGI(TAG, "目录区写透首次触发 @0x%lx：目录项已立即落盘", (unsigned long)begin);
            }
            s_pt_flush++;
        }
        if (err == ESP_OK) {
            err = ferr;
        }
    }
    storage_unlock();
    return err;
}

esp_err_t storage_raw_sync(void)
{
    if (!s_part) {
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t err = storage_lock();
    if (err != ESP_OK) {
        return err;
    }
    err = cache_flush();
    storage_unlock();
    return err;
}

bool storage_cache_is_dirty(void)
{
    /*
     * 只用于诊断：切模式前问一句"缓存里还有没有没落盘的数据"，
     * 让"写完立刻切模式会不会丢数据"从推测变成日志里能看到的事实。
     * 加锁是因为可能和 TinyUSB 任务里的 MSC 写并发。
     */
    bool dirty = false;
    if (s_part && storage_lock() == ESP_OK) {
        dirty = s_cache_dirty && (s_cache_idx >= 0);
        storage_unlock();
    }
    return dirty;
}

uint32_t storage_passthru_flush_count(void)
{
    return s_pt_flush;
}

esp_err_t storage_mount_ro(void)
{
    if (s_mounted) {
        return ESP_OK;
    }
    if (!s_part) {
        return ESP_ERR_INVALID_STATE;
    }
    esp_vfs_fat_mount_config_t cfg = {
        .format_if_mount_failed = false,
        .max_files = 8,
        .allocation_unit_size = ERASE_SECTOR,
        .disk_status_check_enable = false,
        .use_one_fat = false,
    };
    esp_err_t err = esp_vfs_fat_spiflash_mount_ro(STORAGE_MOUNT_POINT, STORAGE_PARTITION_LABEL, &cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "FAT 只读挂载失败 (%s)。若为首次使用，请先烧写存储镜像：idf.py storage-flash",
                 esp_err_to_name(err));
        return err;
    }
    s_mounted = true;
    ESP_LOGI(TAG, "FAT 已挂载于 %s", STORAGE_MOUNT_POINT);
    return ESP_OK;
}

esp_err_t storage_unmount_ro(void)
{
    if (!s_mounted) {
        return ESP_OK;
    }
    esp_err_t err = esp_vfs_fat_spiflash_unmount_ro(STORAGE_MOUNT_POINT, STORAGE_PARTITION_LABEL);
    if (err == ESP_OK) {
        s_mounted = false;
    }
    return err;
}

bool storage_is_mounted(void)
{
    return s_mounted;
}

bool storage_looks_formatted(void)
{
    if (!s_part) {
        return false;
    }
    if (storage_lock() != ESP_OK) {
        return false;
    }
    uint8_t boot[BLOCK_SIZE];
    bool ok = false;
    if (esp_partition_read(s_part, 0, boot, sizeof(boot)) == ESP_OK &&
        boot[510] == 0x55 && boot[511] == 0xAA) {
        /* FAT12/16 在 0x36，FAT32 在 0x52 */
        ok = (memcmp(boot + 0x36, "FAT", 3) == 0 || memcmp(boot + 0x52, "FAT", 3) == 0);
    }
    storage_unlock();
    return ok;
}
