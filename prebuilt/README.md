# prebuilt · 免编译固件

这里是用本仓库源码（`firmware/`，ESP-IDF v5.4.1，`CONFIG_UAC_TUSB_MANUFACTURER="ESP32-Audio"`）
编译出来的产物，**不需要装 ESP-IDF** 就能烧进板子。

| 文件 | 烧写偏移 | 大小 | 说明 |
|---|---|---|---|
| `esp32s3_usb_mic-full.bin` | `0x0` | 404 KB | **推荐**：bootloader + 分区表 + 应用合并成的一个文件 |
| `esp32s3_usb_mic.bin` | `0x10000` | 340 KB | 应用本体（单独升级时用） |
| `bootloader.bin` | `0x0` | 22 KB | 二级引导 |
| `partition-table.bin` | `0x8000` | 3 KB | 分区表 |
| `storage.bin` | `0x300000` | 4.9 MB | FAT 音频盘镜像（含 3 个演示 WAV + README.TXT） |
| `flash_args` | — | — | 分文件烧写时给 esptool 用 |
| `SHA256SUMS.txt` | — | — | 校验和 |

## 烧写

只需要 Python + esptool：

```bash
pip install esptool
```

### 方案 A：一次写固件（推荐，约 400 KB，10 秒）

```bash
esptool.py --chip esp32s3 -p COM5 -b 460800 \
    write_flash 0x0 esp32s3_usb_mic-full.bin
```

### 方案 B：连音频盘一起写（约 5.3 MB，1 分钟）

```bash
esptool.py --chip esp32s3 -p COM5 -b 460800 \
    write_flash 0x0 esp32s3_usb_mic-full.bin
esptool.py --chip esp32s3 -p COM5 -b 460800 \
    write_flash 0x300000 storage.bin
```

> **`storage.bin` 什么时候必须烧？** 只要 `storage` 分区里还不是 FAT 卷就必须烧 ——
> 换了新板子、`esptool erase_flash` 之后、或者从没烧过本项目，U 盘模式都会认不出盘。
> 也可以改成用 U 盘模式让电脑格式化该分区，但那样盘里就没有演示 WAV 和 README.TXT 了。
>
> **什么时候不用烧？** 日常升级固件（只有 0x0 那段变了）就别碰它。
>
> ⚠️ 写 `storage.bin` 会**清空盘里已有的 WAV**。

## 校验

```bash
# Linux / macOS
sha256sum -c SHA256SUMS.txt
# Windows PowerShell
Get-FileHash *.bin -Algorithm SHA256
```

## 这些 bin 是怎么来的

```powershell
pwsh -File tools\build.ps1                      # 产出 firmware/build/*.bin
pwsh -File tools\storage-flash.ps1 -Port COM5   # 或在板上直接重写 storage 分区
```

合并镜像用的是 IDF 自带的 esptool：

```bash
python -m esptool --chip esp32s3 merge_bin -o esp32s3_usb_mic-full.bin \
    --flash_mode dio --flash_freq 80m --flash_size 8MB \
    0x0 bootloader.bin 0x8000 partition-table.bin 0x10000 esp32s3_usb_mic.bin
```
