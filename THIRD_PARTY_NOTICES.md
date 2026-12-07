# 第三方组件与许可证

本仓库自有的代码（`firmware/main/`、`host_test/`、`tools/`、`docs/`）以 **MIT** 许可证发布，
全文见 [`LICENSE`](LICENSE)。

> 注意：`LICENSE` 里只放纯 MIT 文本，不要往里加别的内容 —— GitHub 按整篇文本匹配许可证类型，
> 掺入其他段落会让仓库侧的许可证徽标变成 "Other"。第三方说明就写在本文件里。

下面这些组件来自第三方，按各自许可证使用。

## 1. usb_device_uac（`firmware/components/usb_device_uac/`）

- 来源：Espressif esp-iot-solution，`components/usb/usb_device_uac` v1.3.2
  <https://github.com/espressif/esp-iot-solution>
- 许可证：**Apache License 2.0**，全文见 `firmware/components/usb_device_uac/license.txt`
- 修改：本项目对其做了 5 处本地修改（增加 MSC 配置描述符、总线断开钩子等），
  逐条记录在 `firmware/components/usb_device_uac/LOCAL_PATCH.md`

> Apache-2.0 要求保留版权声明与许可文本，并**声明修改过的文件**。
> `LOCAL_PATCH.md` 就是这份声明，请勿删除。

## 2. TinyUSB（`espressif/tinyusb`，构建时由 IDF 组件管理器下载）

- 来源：<https://github.com/hathach/tinyusb>（Espressif 打包版 `espressif/tinyusb`）
- 许可证：**MIT**
- 不随本仓库分发，`idf.py build` 时自动拉取到 `firmware/managed_components/`

## 3. ESP-IDF（外部，v5.4.1）

- 来源：<https://github.com/espressif/esp-idf>
- 许可证：**Apache License 2.0**
- 不随本仓库分发，由 `tools/setup_env.ps1` 或官方安装器提供

## 4. cmake_utilities（`espressif/cmake_utilities`）

- 来源：<https://github.com/espressif/esp-idf-lib> 同源的组件管理器包
- 许可证：**Apache License 2.0**
- 不随本仓库分发，构建时自动拉取

## 5. 演示音频（`firmware/storage_files/*.wav`）

- 由 `tools/make_wav.py` 生成的正弦波 / 扫频测试音，**无第三方版权**
- 可自由替换、删除

## 6. 预编译固件（`prebuilt/*.bin`）

由本仓库源码编译产出，同样以 MIT 发布；其中静态链接了上述 Apache-2.0 / MIT 组件，
因此整体分发时请一并保留本文件与各组件许可文本。
