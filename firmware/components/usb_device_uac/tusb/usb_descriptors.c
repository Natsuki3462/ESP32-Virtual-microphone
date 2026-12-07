#include "tusb.h"
#include "uac_descriptors.h"

/* ============================================================================
 * 本文件基于 espressif/usb_device_uac v1.3.2 的 tusb/usb_descriptors.c
 * 本地改动（详见同目录 LOCAL_PATCH.md）：
 *   1) 增加一套 MSC(U 盘) 配置描述符；
 *   2) 设备/配置/字符串描述符在运行时按 uac_desc_want_msc() 二选一；
 *   3) MSC 模式使用独立 PID（避免主机端驱动缓存串味）。
 * 其余逻辑与原版一致。
 * ==========================================================================*/

/* ---- LOCAL PATCH: 模式选择钩子（应用层提供强符号覆盖） ---- */
__attribute__((weak)) bool uac_desc_want_msc(void)
{
    return false;
}

/*--------------------------------------------------------------------+
// Device Descriptors
//--------------------------------------------------------------------*/
static tusb_desc_device_t const desc_device_uac = {
    .bLength            = sizeof(tusb_desc_device_t),
    .bDescriptorType    = TUSB_DESC_DEVICE,
    .bcdUSB             = 0x0200,

    /* IAD: 复合设备必须用 MISC/Common/IAD */
    .bDeviceClass       = TUSB_CLASS_MISC,
    .bDeviceSubClass    = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol    = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0    = CFG_TUD_ENDPOINT0_SIZE,

    .idVendor           = CONFIG_UAC_TUSB_VID,
    .idProduct          = CONFIG_UAC_TUSB_PID,
    .bcdDevice          = 0x0100,

    .iManufacturer      = 0x01,
    .iProduct           = 0x02,
    .iSerialNumber      = 0x03,

    .bNumConfigurations = 0x01
};

/* ---- LOCAL PATCH: MSC 模式设备描述符（类定义在接口层） ---- */
static tusb_desc_device_t const desc_device_msc = {
    .bLength            = sizeof(tusb_desc_device_t),
    .bDescriptorType    = TUSB_DESC_DEVICE,
    .bcdUSB             = 0x0200,

    .bDeviceClass       = 0x00,
    .bDeviceSubClass    = 0x00,
    .bDeviceProtocol    = 0x00,
    .bMaxPacketSize0    = CFG_TUD_ENDPOINT0_SIZE,

    .idVendor           = CONFIG_UAC_TUSB_VID,
    .idProduct          = (CONFIG_UAC_TUSB_PID + 1),   /* 与麦克风模式区分 */
    .bcdDevice          = 0x0100,

    .iManufacturer      = 0x01,
    .iProduct           = 0x02,
    .iSerialNumber      = 0x03,

    .bNumConfigurations = 0x01
};

uint8_t const *tud_descriptor_device_cb(void)
{
    return (uint8_t const *)(uac_desc_want_msc() ? &desc_device_msc : &desc_device_uac);
}

/*--------------------------------------------------------------------+
// Configuration Descriptor
//--------------------------------------------------------------------*/
#define CONFIG_TOTAL_LEN        (TUD_CONFIG_DESC_LEN + CFG_TUD_AUDIO * TUD_AUDIO_DEVICE_DESC_LEN)
#define EPNUM_AUDIO_OUT   0x01
#define EPNUM_AUDIO_FB    0x81
#define EPNUM_AUDIO_IN    0x82

static uint8_t const desc_configuration_uac[] = {
    /* Config number, interface count, string index, total length, attribute, power in mA */
    TUD_CONFIG_DESCRIPTOR(1, ITF_NUM_TOTAL, 0, CONFIG_TOTAL_LEN, 0x00, 100),
    /* Interface number, string index, EP Out & EP In address, EP size */
    TUD_AUDIO_DESCRIPTOR(ITF_NUM_AUDIO_CONTROL, 4, EPNUM_AUDIO_OUT, EPNUM_AUDIO_IN, EPNUM_AUDIO_FB),
};

/* ---- LOCAL PATCH: MSC 配置 ---- */
#define MSC_ITF_NUM        0
#define EPNUM_MSC_OUT      0x01
#define EPNUM_MSC_IN       0x81

/*
 * LOCAL PATCH: Bulk 端点的 wMaxPacketSize 必须和实际总线速率匹配。
 *
 * USB 2.0 规范 5.8.3：全速（12 Mbps）下 Bulk 端点最大包长只能是 8/16/32/64；
 * 512 这个值是高速（480 Mbps）专属的。ESP32-S3 内部 USB PHY 只能跑全速
 * （sdkconfig 里 CONFIG_TINYUSB_RHPORT_FS=y），之前把 CFG_TUD_MSC_EP_BUFSIZE
 * 直接当 wMaxPacketSize 传进去，描述符里就写成了 512 —— Windows 认为描述符
 * 非法，设备能枚举但驱动起不来，表现为设备管理器里黄色感叹号 +
 * CM_PROB_FAILED_START（错误码 10），并且不分配盘符。
 *
 * 注意：内部缓冲 CFG_TUD_MSC_EP_BUFSIZE 仍保持 512，TinyUSB 会自动拆成多个
 * 64 字节的包发，吞吐不受影响。只改描述符上报的值。
 */
#if CONFIG_USB_HS
#define MSC_EP_SIZE        512          /* 高速：Bulk 允许 512 */
#else
#define MSC_EP_SIZE        64           /* 全速：Bulk 上限 64 */
#endif

#define MSC_CONFIG_TOTAL_LEN   (TUD_CONFIG_DESC_LEN + TUD_MSC_DESC_LEN)

static uint8_t const desc_configuration_msc[] = {
    TUD_CONFIG_DESCRIPTOR(1, 1, 0, MSC_CONFIG_TOTAL_LEN, 0x00, 100),
    TUD_MSC_DESCRIPTOR(MSC_ITF_NUM, 0, EPNUM_MSC_OUT, EPNUM_MSC_IN, MSC_EP_SIZE),
};

uint8_t const *tud_descriptor_configuration_cb(uint8_t index)
{
    (void)index; // for multiple configurations
    return uac_desc_want_msc() ? desc_configuration_msc : desc_configuration_uac;
}

/*--------------------------------------------------------------------+
// String Descriptors
//--------------------------------------------------------------------*/

/* array of pointer to string descriptors */
static char const *string_desc_arr_uac[] = {
    (const char[]) { 0x09, 0x04 },      /* 0: is supported language is English (0x0409) */
    CONFIG_UAC_TUSB_MANUFACTURER,       /* 1: Manufacturer */
    CONFIG_UAC_TUSB_PRODUCT,            /* 2: Product */
    CONFIG_UAC_TUSB_SERIAL_NUM,         /* 3: Serials, should use chip ID */
    "usb uac",                          /* 4: UAC control Interface */
#if SPEAK_CHANNEL_NUM
    "speaker",                          /* 5: Speak Interface */
#endif
#if MIC_CHANNEL_NUM
    "microphone",                       /* 6: Mic Interface */
#endif
};

/* ---- LOCAL PATCH: MSC 模式字符串 ---- */
static char const *string_desc_arr_msc[] = {
    (const char[]) { 0x09, 0x04 },
    CONFIG_UAC_TUSB_MANUFACTURER,
    "ESP32-S3 Audio Disk",
    CONFIG_UAC_TUSB_SERIAL_NUM,
    "mass storage",
};

static uint16_t _desc_str[32];

uint16_t const *tud_descriptor_string_cb(uint8_t index, uint16_t langid)
{
    (void)langid;

    char const **arr = uac_desc_want_msc() ? string_desc_arr_msc : string_desc_arr_uac;
    size_t arr_len = uac_desc_want_msc()
                     ? (sizeof(string_desc_arr_msc) / sizeof(string_desc_arr_msc[0]))
                     : (sizeof(string_desc_arr_uac) / sizeof(string_desc_arr_uac[0]));

    uint8_t chr_count;

    if (index == 0) {
        memcpy(&_desc_str[1], arr[0], 2);
        chr_count = 1;
    } else {

        if (!(index < arr_len)) {
            return NULL;
        }

        const char *str = arr[index];

        // Cap at max char
        chr_count = (uint8_t) strlen(str);
        if (chr_count > 31) {
            chr_count = 31;
        }

        for (uint8_t i = 0; i < chr_count; i++) {
            _desc_str[1 + i] = str[i];
        }
    }

    // first byte is length (including header), second byte is string type
    _desc_str[0] = (uint16_t)((TUSB_DESC_STRING << 8) | (2 * chr_count + 2));

    return _desc_str;
}
