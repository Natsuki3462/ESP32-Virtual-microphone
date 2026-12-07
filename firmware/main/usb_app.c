#include "usb_app.h"

#include <stdbool.h>

#include "board.h"
#include "esp_log.h"
#include "mic_stream.h"
#include "storage.h"
#include "tusb.h"
#include "usb_device_uac.h"

static const char *TAG = "usb";

static app_mode_t s_mode = APP_MODE_MIC;

/*
 * ---- 断连兜底：USB 断开 / 总线挂起时把 storage 缓存写干净 ----
 *
 * 目录区写透（storage.c）已经保证文件不会变成 0 字节，但数据簇仍可能留在
 * 4KB 缓存里。主机主动关闭端口、安全弹出、进入睡眠时走这两条路径，能把它捞回来。
 *
 * 一句实话：如果板子完全靠 USB 供电，拔线瞬间芯片就掉电了，这两个钩子没有
 * 机会跑。它们救的是"还有电"的场景 —— 外部供电、主机侧断开、总线挂起。
 */
static void flush_storage_on_disconnect(const char *why)
{
    esp_err_t err = storage_raw_sync();
    if (err == ESP_OK) {
        ESP_LOGW(TAG, "%s，存储缓存已强制同步（本次上电目录区写透 %lu 次）", why,
                 (unsigned long)storage_passthru_flush_count());
    } else if (err != ESP_ERR_INVALID_STATE) {
        /* INVALID_STATE = 存储分区还没起来（麦克风模式初启），不是错误 */
        ESP_LOGE(TAG, "%s 时同步失败: %s", why, esp_err_to_name(err));
    }
}

void uac_bus_unmount_hook(void)
{
    flush_storage_on_disconnect("USB 断开");
}

void uac_bus_suspend_hook(bool remote_wakeup_en)
{
    (void)remote_wakeup_en;
    flush_storage_on_disconnect("USB 总线挂起");
}

/*
 * 覆盖 usb_device_uac/tusb/usb_descriptors.c 里的弱符号：
 * 返回 true 时枚举成 U 盘，false 时枚举成麦克风。
 * 描述符在枚举阶段被读取，此时 s_mode 已经确定（模式切换靠重启）。
 */
bool uac_desc_want_msc(void)
{
    return s_mode == APP_MODE_MSC;
}

bool usb_app_host_mounted(void)
{
    return tud_mounted();
}

static void on_set_mute(uint32_t mute, void *cb_ctx)
{
    (void)cb_ctx;
    ESP_LOGI(TAG, "主机设置静音: %s", mute ? "on" : "off");
}

static void on_set_volume(uint32_t volume, void *cb_ctx)
{
    (void)cb_ctx;
    /* volume 为 0.01 dB 单位，0 = 0 dB */
    ESP_LOGI(TAG, "主机设置音量: %ld (%.1f dB)", (long)volume, (double)volume / 256.0);
}

esp_err_t usb_app_start(app_mode_t mode)
{
    s_mode = mode;

    uac_device_config_t cfg = {
        .skip_tinyusb_init = false,
        .output_cb = NULL,                       /* 无扬声器 */
        .input_cb = (mode == APP_MODE_MIC) ? mic_stream_input_cb : NULL,
        .set_mute_cb = on_set_mute,
        .set_volume_cb = on_set_volume,
        .cb_ctx = NULL,
    };

    esp_err_t err = uac_device_init(&cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "USB 初始化失败: %s", esp_err_to_name(err));
        return err;
    }
    ESP_LOGI(TAG, "USB 已启动，身份: %s", mode == APP_MODE_MSC ? "U 盘 (MSC)" : "麦克风 (UAC 48k/16bit/mono)");
    return ESP_OK;
}
