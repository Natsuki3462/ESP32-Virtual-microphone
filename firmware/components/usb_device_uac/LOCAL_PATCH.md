# LOCAL_PATCH — usb_device_uac 本地改动说明

上游：`espressif/usb_device_uac` v1.3.2（esp-iot-solution / components/usb/usb_device_uac）
引入方式：整目录 vendor 到 `firmware/components/usb_device_uac/`，保证构建可复现、可离线。

## 改了什么

| 文件 | 改动 | 原因 |
|---|---|---|
| `tusb/usb_descriptors.c` | 重写为**双配置**：`desc_configuration_uac`（麦克风）与 `desc_configuration_msc`（U 盘），由弱符号 `uac_desc_want_msc()` 在运行时二选一；MSC 用独立 PID（PID+1） | 组件本身只支持单一 UAC 配置，而本项目需要"同一固件、重启后以另一种设备身份枚举" |
| `tusb/tusb_config.h` | 增加 `CFG_TUD_MSC=1`、`CFG_TUD_MSC_EP_BUFSIZE=512` | 让 TinyUSB 编入 MSC 类驱动 |
| `tusb/usb_descriptors.c` | 设备描述符拆成 `desc_device_uac` / `desc_device_msc` | 两者 bDeviceClass 不同（UAC 用 IAD/MISC，MSC 用 0x00） |
| `usb_device_uac.c` | 新增 `uac_bus_unmount_hook()` / `uac_bus_suspend_hook()`（**空弱定义**），并在 `tud_umount_cb` / `tud_suspend_cb` 末尾各调一次 | 这两个回调被组件独占，应用层无法强定义。组件无权知道应用层在用 U 盘缓存，只负责转发事件；本项目在 `main/usb_app.c` 实现强符号，把 storage 的 4KB 读改写缓存刷进 Flash |
| `include/usb_device_uac.h` | 声明上述两个钩子 | 同上 |

其余文件（`Kconfig*`、`tusb_config_uac.h`、`uac_descriptors.h`、`uac_config.h`）**未改动**。

## 应用层契约

```c
/* 应用层必须提供强符号，返回 true 表示当前要枚举成 U 盘 */
bool uac_desc_want_msc(void);

/* 可选：组件内的空弱定义，实现了就会在对应事件里被调用 */
void uac_bus_unmount_hook(void);                 /* USB 断开 */
void uac_bus_suspend_hook(bool remote_wakeup_en); /* 总线挂起 */
```

见 `main/usb_app.c`。

## 升级上游时怎么做

1. 用新版 `components/usb/usb_device_uac/` 覆盖本目录（保留本文件）；
2. 按上表把 5 处改动重新套到新版 `usb_descriptors.c` / `tusb_config.h` / `usb_device_uac.c` / `usb_device_uac.h`；
3. `idf.py build` 通过即可（改动点都在描述符层和两个 USB 事件回调，不涉及音频逻辑）。

## 为什么不启用 CONFIG_USB_DEVICE_UAC_AS_PART

`AS_PART` 需要项目自己提供 `tusb_config.h` + `usb_descriptors.c` + `uac_config.h` + `uac_descriptors.h` 四件套（含大量内部宏），
且这些头文件必须出现在组件自身的 include 路径里，维护成本高于直接 patch 一个文件。当前方案改动面更小、可读性更好。
