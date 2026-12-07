/*
 * ESP32-S3 虚拟 USB 麦克风（音频注入器）
 *
 * 模式 A（MSC / U 盘）：把 storage 分区当 U 盘暴露，PC/手机拖入 WAV，状态灯常亮红
 * 模式 B（UAC / 麦克风）：枚举为 48k/16bit/单声道麦克风，状态灯常亮绿；
 *                        短按 BOOT 播放 storage 里最新的 WAV，播放中灯变蓝
 *
 * 按键：长按 BOOT(GPIO0) ≥3s 松开 → 切换模式并重启重新枚举
 *       短按（仅麦克风模式）→ 播放 / 播放中从头重播
 */
#include <stdio.h>

#include "board.h"
#include "esp_idf_version.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "disk_check.h"
#include "mic_stream.h"
#include "mode_mgr.h"
#include "msc_flash.h"
#include "player.h"
#include "status_led.h"
#include "storage.h"
#include "usb_app.h"

static const char *TAG = "app";

static void run_msc_mode(void)
{
    if (!storage_looks_formatted()) {
        ESP_LOGW(TAG, "==================================================");
        ESP_LOGW(TAG, "storage 分区还没有 FAT 文件系统。");
        ESP_LOGW(TAG, "  方案一：在电脑上把新出现的 U 盘格式化为 FAT");
        ESP_LOGW(TAG, "  方案二：烧写内置存储镜像  idf.py storage-flash");
        ESP_LOGW(TAG, "==================================================");
    }

    ESP_ERROR_CHECK(msc_flash_init());
    ESP_ERROR_CHECK(usb_app_start(APP_MODE_MSC));

    status_led_set(STATUS_RED);          /* U 盘模式：常亮红 */

    ESP_LOGI(TAG, "U 盘模式就绪：把 .wav 拖进盘里，短按 BOOT 校验（绿闪=可拔），长按 3 秒切回麦克风");

    uint32_t tick = 0;
    while (1) {
        /*
         * 100 ms 轮询：既要及时响应短按，又不至于把 CPU 占满。
         * 校验放在这个任务里做 —— 它会读 Flash（几十毫秒），
         * 放到 TinyUSB 任务里会把 MSC 端点卡住，主机就超时了。
         */
        vTaskDelay(pdMS_TO_TICKS(100));

        if (mode_mgr_take_check_request()) {
            disk_check_report_t rep;
            disk_check_result_t r = disk_check_run(&rep);
            switch (r) {
            case DISK_CHECK_OK:
                ESP_LOGI(TAG, "校验通过：%u 个 WAV / %lu 字节 / %s",
                         (unsigned)rep.wav_total, (unsigned long)rep.total_bytes,
                         disk_check_str(r));
                status_led_flash(STATUS_GREEN, 2, 150, 150, STATUS_RED);
                break;
            case DISK_CHECK_BAD:
                ESP_LOGE(TAG, "校验失败：%u 个 WAV 中 %u 个不合格，第一个是 %s（%s）",
                         (unsigned)rep.wav_total, (unsigned)rep.wav_bad, rep.first_bad,
                         rep.first_bad_why ? rep.first_bad_why : "未知");
                status_led_flash(STATUS_BLUE, 2, 150, 150, STATUS_RED);
                break;
            case DISK_CHECK_NO_WAV:
                ESP_LOGW(TAG, "盘里没有 .wav 文件（拷进去之后短按再试）");
                status_led_set(STATUS_RED);
                break;
            default:
                ESP_LOGW(TAG, "无法校验（存储不可用或卷未格式化）");
                status_led_set(STATUS_RED);
                break;
            }
            tick = 0;
            continue;
        }

        if (++tick % 20 == 0) {
            storage_raw_sync();          /* 每 2 秒定期回写，降低拔线风险 */
        }
    }
}

static void run_mic_mode(void)
{
    esp_err_t err = storage_mount_ro();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "存储不可用，麦克风将持续输出静音");
    }

    ESP_ERROR_CHECK(mic_stream_init());
    ESP_ERROR_CHECK(player_start());
    ESP_ERROR_CHECK(usb_app_start(APP_MODE_MIC));

    status_led_set(STATUS_GREEN);        /* 麦克风待机：常亮绿 */

    ESP_LOGI(TAG, "麦克风模式就绪：插上手机后在录音 App 里选 'ESP32-S3 USB Mic'");
    ESP_LOGI(TAG, "短按 BOOT 播放（播放中再按 = 从头重播），长按 3 秒切到 U 盘模式");

    uint32_t tick = 0;
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        if (++tick % 10 == 0) {
            ESP_LOGI(TAG, "缓冲 %u/%u B | %s | USB主机:%s | 当前: %s", (unsigned)mic_stream_used(),
                     (unsigned)PLAYER_RING_BYTES,
                     player_is_playing() ? "播放中(蓝灯)" : "待机(绿灯)",
                     usb_app_host_mounted() ? "已连接" : "未连接",
                     player_current_track()[0] ? player_current_track() : "(无)");
        }
    }
}

void app_main(void)
{
    ESP_LOGI(TAG, "==================================================");
    ESP_LOGI(TAG, " ESP32-S3 虚拟 USB 麦克风 / 音频注入器");
    ESP_LOGI(TAG, " IDF %s | 目标 %s", esp_get_idf_version(), CONFIG_IDF_TARGET);
    ESP_LOGI(TAG, "==================================================");

    ESP_ERROR_CHECK(mode_mgr_init());
    ESP_ERROR_CHECK(storage_init());

    if (status_led_init() != ESP_OK) {
        ESP_LOGW(TAG, "状态灯初始化失败，继续运行（不影响音频）");
    }
    ESP_ERROR_CHECK(mode_mgr_start_button_task());

    app_mode_t mode = mode_mgr_current();
    ESP_LOGI(TAG, "启动模式: %s", mode_mgr_name(mode));

    if (mode == APP_MODE_MSC) {
        run_msc_mode();
    } else {
        run_mic_mode();
    }
}
