# ESP32-S3 虚拟 USB 麦克风（音频注入器）

把一块 ESP32-S3（N8R8）做成"插上就是一支麦克风"的小设备：
系统里看到的是普通 USB 麦克风，实际送进去的却是板载 Flash 里预存的 WAV。

手机、电脑**不装 App、不装驱动**，即插即用。

```
手机 Type-C ──▶ ESP32-S3 ──▶ 枚举为 USB 麦克风（48 kHz / 16 bit / 单声道）
                              └── 播放 Flash 里的 WAV
```

> English: **[README.en.md](README.en.md)**

---

## 三分钟上手（免编译）

需要：一块 ESP32-S3 N8R8 开发板、一根能传数据的 USB 线、Python。

```bash
pip install esptool

# 烧固件（约 400 KB，注意换成你的串口）
esptool.py --chip esp32s3 -p COM5 -b 460800 write_flash 0x0 prebuilt/esp32s3_usb_mic-full.bin

# 首次烧录建议连音频盘一起写（4.9 MB，会清空盘里已有的 WAV）
esptool.py --chip esp32s3 -p COM5 -b 460800 write_flash 0x300000 prebuilt/storage.bin
```

> 🟥 只烧第一行（固件）也能跑，但 `storage` 分区里还不是 FAT 卷，U 盘模式会认不出盘。
> 所以**第一次**请两行都烧；以后升级固件只烧第一行，盘里的 WAV 不会被清掉。

烧完拔线重插：

- 灯**常亮红** → 插进电脑，出现一个约 4.9 MB 的 U 盘，把 `.wav` 拖进去
- 灯**常亮绿** → 插进手机/电脑，出现名为 **ESP32-S3 USB Mic** 的录音设备

两种模式之间用**长按 BOOT 3 秒**切换。

> 详细烧录说明与图形化工具（Flash Download Tool）用法见 **[docs/02-烧录与使用.md](docs/02-烧录与使用.md)**。
> 想自己编译见下面「自己编译」，或直接看 **[prebuilt/README.md](prebuilt/README.md)**。

---

## 两种模式

| 模式 | 设备身份 | 状态灯 | 用途 |
|---|---|---|---|
| **A. U 盘模式**（MSC） | USB 大容量存储 | 🟥 常亮红 | PC/手机往盘里拖 WAV |
| **B. 麦克风模式**（UAC） | USB 麦克风 | 🟩 常亮绿（待机）/ 🟦 蓝（注入中） | 短按播放盘里的 WAV |

两种模式用**不同 PID**（`0x8000` / `0x8001`），避免主机把驱动缓存串到一起；
切模式会 `esp_restart()`，保证手机侧干净地重新枚举。

### 按键

| 操作 | 效果 |
|---|---|
| 长按 BOOT（GPIO0）**≥ 3 秒**后松开 | 切换模式并重启（两种模式都有效） |
| 短按 BOOT（< 0.6 s，麦克风模式） | 播放 / 播放中再按 = 从头重播 |
| 短按 BOOT（< 0.6 s，U 盘模式） | **校验盘里的 WAV 是否已完整落盘**，结果用灯语报 |

### U 盘模式的校验灯语（短按触发，闪完自动回红）

| 灯语 | 含义 |
|---|---|
| 红 → **绿闪 2 下** → 红 | 全部合法且已写进 Flash —— **可以安全拔线** |
| 红 → **蓝闪 2 下** → 红 | 有坏文件，串口日志会点名是哪个、为什么 |
| 一直红，不闪 | 盘里没有 `.wav` |

这不是装饰：校验会先把 4 KB 写回缓存刷进 Flash 再读盘，
所以"绿灯"= 数据真的在 Flash 里，不是猜的（原理见 [docs/03-测试报告.md](docs/03-测试报告.md) §6.9、§6.10）。

---

## 拷音频的推荐流程

1. 长按 BOOT 3 秒 → 红灯 → 插电脑
2. 把 `.wav` 拖进盘根目录（**建议只留一个**）
3. **短按 BOOT**，等绿灯闪两下（蓝闪说明文件有问题，看串口日志）
4. 安全弹出 → 长按 BOOT 3 秒切回麦克风模式 → 插手机
5. 在录音 App 里选 **ESP32-S3 USB Mic**，短按 BOOT 开始播放

### 选哪个文件播

**只播一个。** 盘里有两个及以上 `.wav` 时，始终选**修改时间最新**的那个
（时间相同则取文件名小的）。播完即停，不做循环、不做"短按切歌"。

### 支持的格式

| 项 | 范围 |
|---|---|
| 容器 | RIFF/WAVE（PCM、IEEE float、WAVE_FORMAT_EXTENSIBLE） |
| 采样率 | 8k – 192k（内部线性插值到 48 kHz） |
| 位深 | 8 / 16 / 24 / 32 |
| 声道 | 1 – 8（下混为单声道） |

不支持 MP3，不支持压缩 WAV（ADPCM / ATRAC 等）。

---

## 自己编译

工具链**故意不在仓库里**（约 6 GB）。约定是放在仓库旁边：

```
<任意目录>/
├─ ESP32-Audio/     ← 本仓库
├─ esp-env/         ← ESP-IDF v5.4.1 + xtensa 工具链（整目录可删）
└─ pytools/         ← 主机端编译器 zig（可选，只跑单测才需要）
```

```powershell
# 1) 一键搭环境（约 10-15 分钟，占 6 GB）
pwsh -ExecutionPolicy Bypass -File tools\setup_env.ps1

# 2) 编译
pwsh -ExecutionPolicy Bypass -File tools\build.ps1

# 3) 烧录（换成你的串口）
pwsh -ExecutionPolicy Bypass -File tools\flash.ps1 -Port COM5

# 4) 首次使用 / 想重置音频盘：把 demo WAV 写进 storage 分区
pwsh -ExecutionPolicy Bypass -File tools\storage-flash.ps1 -Port COM5

# 5) 不需要开发板的主机端单测（125 项）
pwsh -ExecutionPolicy Bypass -File tools\selftest.ps1

# 6) 产物静态校验：分区表 / FAT 镜像 / USB 描述符逐字节（43 项）
. .\tools\env.ps1 ; Initialize-IdfEnv
& $global:IDF_PY tools\verify_build.py
```

已有 ESP-IDF？直接 `idf.py build` 也行，只要版本是 **v5.4.x** 且目标是 `esp32s3`。
环境已经放在别处就设 `$env:ESP_ENV_ROOT` / `$env:PY_TOOLS` 指过去，不用改代码。
踩过的坑（子模块、Xtensa vs RISC-V、PS1 编码…）整理在 [docs/05-环境重建.md](docs/05-环境重建.md)。

---

## 目录结构

```
ESP32-Audio/
├─ prebuilt/                免编译固件 + 烧写说明
├─ firmware/                ESP-IDF 工程
│  ├─ partitions.csv        分区表（8 MB Flash，storage 约 4.94 MB）
│  ├─ sdkconfig.defaults    默认配置（UAC 48k/16bit/单声道）
│  ├─ components/
│  │  └─ usb_device_uac/    官方组件（vendored，改动记录见 LOCAL_PATCH.md）
│  ├─ storage_files/        音频盘源文件（3 个演示 WAV + 中英文 README.TXT）
│  └─ main/                 应用代码
├─ host_test/               主机端单元测试（纯 C，不需要硬件）
├─ tools/                   构建 / 烧录 / 自测 / 分析 / 环境重建脚本
├─ docs/                    接线、烧录、测试报告、排错、环境重建
└─ THIRD_PARTY_NOTICES.md   第三方组件许可证
```

`firmware/main/` 里的模块：

| 文件 | 职责 |
|---|---|
| `main.c` | 启动、两种模式的顶层循环 |
| `mode_mgr.c/.h` | 模式持久化（NVS）、BOOT 长短按判定、切换重启 |
| `usb_app.c` | 枚举哪套描述符、总线断开时兜底同步 |
| `msc_flash.c` | U 盘模式的块读写回调 |
| `storage.c/.h` | 裸 FAT 分区读写 + 4 KB 读写缓存 + 目录区写透 |
| `fatdir.c/.h` | 从引导扇区算出"必须立即落盘"的区间、遍历根目录 |
| `disk_check.c/.h` | U 盘模式的落盘校验（短按 BOOT 触发） |
| `wav.c` / `wav_select.c` | WAV 头解析 / 选播哪个文件 |
| `pcm_conv.c` / `pcm_ring.c` | 位深·声道·采样率转换 / 环形缓冲 |
| `player.c` | 播放任务：读文件 → 转换 → 推给麦克风 |
| `mic_stream.c` | UAC 输入回调的供给端（欠载补静音） |
| `status_led.c` | WS2812 状态灯（GPIO48），单色常亮 + 闪 N 下 |

---

## 关键实现

- **音频链路**：FAT 只读挂载 → WAV 解析 → 统一成 48k/16bit/mono → 32 KB 环形缓冲 → UAC 输入回调。恒定输出，欠载补静音，主机侧不断流
- **存储**：`storage` 分区是**裸 FAT**（不用 wear levelling），PC 才能按块读写；麦克风模式只读挂载
- **模式切换**：模式存 NVS，切换后重启重新枚举（USB 设备端运行中换描述符不可靠）
- **USB 描述符**：在 vendored 的 `usb_device_uac` 里加了一整套 MSC 配置，用弱符号 `uac_desc_want_msc()` 运行时二选一
- **防僵死**：缓冲连续满 2.5 秒就认定主机没取流，放弃本次播放、清缓冲、灯回绿 —— 避免"设备枚举了但没人开麦"时蓝灯永久亮着
- **坏文件回退**：`play_file()` 遇到打不开/太小/头非法的文件返回 `PLAY_SKIPPED`，自动退到下一个候选；全失败时红灯快闪两下。一个坏文件不会让播放功能整体哑掉
- **写盘保护**：
  1. 4 KB 读改写缓存用递归互斥量保护（周期回写与 MSC 回调是两个任务）
  2. 切模式重启前强制 `storage_raw_sync()`
  3. **目录区写透** —— 写到引导扇区 / 根目录项时立刻落盘，FAT 与数据簇照旧走缓存
  4. **断连兜底** —— USB 断开/挂起时再同步一次

第 3 条是为一个真实的坑准备的：4 KB 缓存只有一个槽位时，主机回写目录项 `size` 的那一次更新会滞留在缓存里，
一拔线就丢，而 `size=0` 的旧目录项早就被数据簇写入挤出落盘了 —— 表现就是"拷进去的 WAV 变成 0 字节"。
根因分析、复现步骤和断电等价测试（拷完 151 ms 内硬复位）见 [docs/03-测试报告.md](docs/03-测试报告.md) §6.9。

---

## 实机验证过的部分

| 项 | 结果 |
|---|---|
| USB 枚举 | `VID_303A&PID_8000` → `麦克风 (usb uac)` |
| 注入质量 | 48k/16bit/mono，99.8% 采样差 ≤ 1 LSB；待机 −91 dBFS 真静音 |
| U 盘模式 | `PID_8001` → F: 盘，写入约 384 KB/s |
| 按键 | 长按 3.86 s 切模式 / 短按播放 / 播放中重播 / 播完回绿 |
| 多文件 | 选中时间戳最新的那个（相关 1.000 vs 旧文件 0.001） |
| U 盘短按校验 | 4 条路径全过（通过 / 0 字节 / 垃圾头 / 无 wav） |
| 0 字节根治 | 拷完 151 ms 内硬复位，目录项 `size` 仍完整 |
| 主机端单测 | 125 / 125 |
| 产物静态校验 | 43 / 43 |

**代价与限制**

- 只做**麦克风**方向，无扬声器通道（要双向音频需要改 UAC 配置并加 I2S 输出）
- `storage` 分区约 4.94 MB，单个 WAV 建议 < 4 MB
- 手机端兼容性只做过部分机型的点测（Android 的 MSC 支持参差），**首选还是 PC 拷文件**
- 不支持 MP3 / 压缩 WAV

---

## 文档

| 文档 | 内容 |
|---|---|
| [01-硬件与接线](docs/01-硬件与接线.md) | 板型要求、USB 口、BOOT 键、灯珠 |
| [02-烧录与使用](docs/02-烧录与使用.md) | 烧录、切模式、拷音频、灯语、串口 |
| [03-测试报告](docs/03-测试报告.md) | 125 项单测 + 43 项静态校验 + 实机数据 + 根因分析 |
| [04-排错](docs/04-排错.md) | 枚举不出来、0 字节文件、盘里多出目录、编译报错… |
| [05-环境重建](docs/05-环境重建.md) | ESP-IDF 搭建、网络受限对策、踩过的坑 |

## 许可证

自有代码 MIT，见 [LICENSE](LICENSE)。第三方组件（usb_device_uac / TinyUSB / ESP-IDF / cmake_utilities）
各自许可证见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。

`firmware/components/usb_device_uac/` 是 Espressif 的 Apache-2.0 组件，本项目对其做了 5 处修改，
按 Apache-2.0 要求逐条记录在 [LOCAL_PATCH.md](firmware/components/usb_device_uac/LOCAL_PATCH.md)。
