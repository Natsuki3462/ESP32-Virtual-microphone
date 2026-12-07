#include "mode_mgr.h"

#include <inttypes.h>
#include <stdatomic.h>

#include "board.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "storage.h"

static const char *TAG = "mode";

#define NVS_NS   "app"
#define NVS_KEY  "mode"

static app_mode_t s_mode = APP_MODE_MIC;
static atomic_bool s_play_request = false;
static atomic_bool s_check_request = false;

const char *mode_mgr_name(app_mode_t mode)
{
    return (mode == APP_MODE_MSC) ? "MSC(U盘)" : "UAC(麦克风)";
}

app_mode_t mode_mgr_current(void)
{
    return s_mode;
}

esp_err_t mode_mgr_init(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "NVS 需要重建 (%s)", esp_err_to_name(err));
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_flash_init 失败: %s", esp_err_to_name(err));
        s_mode = APP_MODE_MIC;
        return err;
    }

    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        uint8_t v = APP_MODE_MIC;
        if (nvs_get_u8(h, NVS_KEY, &v) == ESP_OK && v <= APP_MODE_MSC) {
            s_mode = (app_mode_t)v;
        }
        nvs_close(h);
    }
    ESP_LOGI(TAG, "当前模式: %s", mode_mgr_name(s_mode));
    return ESP_OK;
}

esp_err_t mode_mgr_save(app_mode_t mode)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_open 失败: %s", esp_err_to_name(err));
        return err;
    }
    err = nvs_set_u8(h, NVS_KEY, (uint8_t)mode);
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    if (err == ESP_OK) {
        s_mode = mode;
        ESP_LOGI(TAG, "模式已切换为 %s（重启生效）", mode_mgr_name(mode));
    }
    return err;
}

void mode_mgr_restart(void)
{
    ESP_LOGW(TAG, "重启以重新枚举 USB ...");

    /*
     * 重启前必须把存储缓存写回 Flash。
     *
     * U 盘模式下 MSC 的写入走 4KB 扇区读改写缓存（storage.c 的 s_cache），
     * 数据先落在内存里，只有跨扇区、主机发 SYNCHRONIZE CACHE、主机弹出、
     * 或 run_msc_mode 里那个 2 秒周期回写时才真正落到 Flash。
     *
     * "往盘里拖完文件立刻长按切模式"就落在这个窗口里：esp_restart() 一执行，
     * 缓存里没落地的部分直接丢失，表现是文件损坏或大小不对。
     *
     * 麦克风模式下 FAT 是只读挂载、缓存不脏，这个调用是空操作，无副作用。
     */
    bool was_dirty = storage_cache_is_dirty();
    esp_err_t err = storage_raw_sync();

    /*
     * 这行日志是"写完立刻切模式"这条链路的观测点：
     *   - 出现"有未落盘数据，已写回" -> 说明确实踩进了丢失窗口，这次是靠刷盘救回来的
     *   - 出现"缓存已干净"           -> 说明 2 秒周期回写先一步落了盘，本次刷新是空操作
     * 两种都不会丢数据，但只有前者能证明这段代码是必需的。
     */
    if (was_dirty && err == ESP_OK) {
        ESP_LOGW(TAG, "切模式前缓存有未落盘数据，已强制写回 Flash");
    } else if (!was_dirty && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGI(TAG, "切模式前缓存已干净（无待写数据）");
    }
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "本次上电 U 盘模式共触发目录区写透 %lu 次",
                 (unsigned long)storage_passthru_flush_count());
    }

    if (err == ESP_ERR_INVALID_STATE) {
        /* 存储分区不可用（本来就没有待写数据），不是错误 */
        ESP_LOGD(TAG, "存储不可用，跳过缓存写回");
    } else if (err != ESP_OK) {
        ESP_LOGE(TAG, "存储缓存写回失败 (%s)，最后写入的数据可能丢失", esp_err_to_name(err));
    }

    vTaskDelay(pdMS_TO_TICKS(150));   /* 让串口日志先出去 */
    esp_restart();
}

bool mode_mgr_take_play_request(void)
{
    return atomic_exchange(&s_play_request, false);
}

bool mode_mgr_take_check_request(void)
{
    return atomic_exchange(&s_check_request, false);
}

static void button_task(void *arg)
{
    (void)arg;

    gpio_config_t io = {
        .pin_bit_mask = 1ULL << BOARD_BOOT_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&io));

    int stable = 1;              /* 当前稳定电平（1=松开） */
    int raw_last = 1;
    int raw_same_ms = 0;
    TickType_t press_start = 0;
    bool pressed = false;

    const TickType_t period = pdMS_TO_TICKS(20);

    while (1) {
        int raw = gpio_get_level(BOARD_BOOT_GPIO) == BOARD_BOOT_PRESSED_LEVEL ? 0 : 1;

        if (raw == raw_last) {
            raw_same_ms += 20;
        } else {
            raw_last = raw;
            raw_same_ms = 0;
        }

        if (raw_same_ms >= 60 && raw != stable) {     /* 60 ms 消抖 */
            stable = raw;
            if (stable == 0) {
                pressed = true;
                press_start = xTaskGetTickCount();
            } else if (pressed) {
                pressed = false;
                uint32_t held_ms = (uint32_t)((xTaskGetTickCount() - press_start) * portTICK_PERIOD_MS);
                if (held_ms >= BOARD_BOOT_LONGPRESS_MS) {
                    app_mode_t next = (s_mode == APP_MODE_MIC) ? APP_MODE_MSC : APP_MODE_MIC;
                    ESP_LOGW(TAG, "长按 %" PRIu32 " ms -> 切换到 %s", held_ms, mode_mgr_name(next));
                    mode_mgr_save(next);
                    mode_mgr_restart();
                } else if (held_ms >= 40 && held_ms < BOARD_BOOT_SHORTPRESS_MS) {
                    if (s_mode == APP_MODE_MIC) {
                        ESP_LOGI(TAG, "短按 -> 播放 / 重播");
                        atomic_store(&s_play_request, true);
                    } else {
                        /*
                         * U 盘模式：短按 -> 校验盘里的 WAV 是否已完整落盘。
                         * 这是"主机说写完了，设备上到底写完没有"的人工确认，
                         * 结果用灯语告诉用户（绿闪 2 下 = 可以安全拔线）。
                         */
                        ESP_LOGI(TAG, "短按 -> 校验磁盘上的 WAV");
                        atomic_store(&s_check_request, true);
                    }
                }
            }
        }

        vTaskDelay(period);
    }
}

esp_err_t mode_mgr_start_button_task(void)
{
    BaseType_t ok = xTaskCreate(button_task, "boot_btn", 3072, NULL, 5, NULL);
    return ok == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}
