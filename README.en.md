# ESP32-S3 Virtual USB Microphone (Audio Injector)

Turn an ESP32-S3 (N8R8) into "a microphone you just plug in": the host sees an ordinary
USB microphone, but the audio it receives is whatever WAV file is stored in the board's flash.

No app, no driver — on phones and PCs alike.

```
Phone Type-C ──▶ ESP32-S3 ──▶ enumerates as USB microphone (48 kHz / 16 bit / mono)
                               └── plays a WAV from onboard flash
```

> 中文说明：**[README.md](README.md)**

---

## Three-minute start (no build required)

You need: an ESP32-S3 N8R8 board, a USB cable that carries data, and Python.

```bash
pip install esptool

# flash the firmware (~400 KB; replace COM5 with your port)
esptool.py --chip esp32s3 -p COM5 -b 460800 write_flash 0x0 prebuilt/esp32s3_usb_mic-full.bin

# for the first flash, write the audio disk too (4.9 MB — erases WAVs already on it)
esptool.py --chip esp32s3 -p COM5 -b 460800 write_flash 0x300000 prebuilt/storage.bin
```

> 🟥 The firmware alone will boot, but the `storage` partition would not be a FAT volume yet,
> so disk mode would not mount. Flash **both** lines the first time; afterwards firmware-only
> updates leave your WAVs untouched.

Unplug and replug:

- LED **steady red** → plug into a PC: a ~4.9 MB USB drive appears; drag `.wav` files in
- LED **steady green** → plug into a phone/PC: a recording device named **ESP32-S3 USB Mic** appears

Switch between the two modes by **holding BOOT for 3 s**.

> Full flashing notes (including the GUI Flash Download Tool) are in
> **[docs/02-烧录与使用.md](docs/02-烧录与使用.md)** (Chinese).
> To build from source see "Build it yourself" below, or read **[prebuilt/README.md](prebuilt/README.md)**.

---

## The two modes

| Mode | USB identity | LED | Purpose |
|---|---|---|---|
| **A. USB disk** (MSC) | mass storage | 🟥 steady red | copy WAVs onto the disk |
| **B. Microphone** (UAC) | USB microphone | 🟩 steady green (idle) / 🟦 blue (injecting) | press BOOT to play |

The two modes use **different PIDs** (`0x8000` / `0x8001`) so the host cannot reuse a cached
driver for the wrong descriptor set. Switching calls `esp_restart()`, which gives the phone a
clean re-enumeration.

### Buttons

| Action | Effect |
|---|---|
| Hold BOOT (GPIO0) **≥ 3 s**, release | switch mode and reboot (works in both modes) |
| Short press (< 0.6 s), microphone mode | play / press again while playing = restart from the top |
| Short press (< 0.6 s), USB-disk mode | **verify the WAVs on the disk are fully written**, report via LED |

### Verify blinks in USB-disk mode (short press; returns to red afterwards)

| Blink | Meaning |
|---|---|
| red → **2 green blinks** → red | all files valid and already in flash — **safe to unplug** |
| red → **2 blue blinks** → red | a file is broken; the serial log names it and says why |
| steady red, no blink | no `.wav` on the disk |

This is not decoration: the check flushes the write-back cache to flash before reading the disk,
so "green" means the data really is in flash (details in
[docs/03-测试报告.md](docs/03-测试报告.md) §6.9, §6.10 — Chinese).

---

## Recommended workflow for adding audio

1. Hold BOOT 3 s → red LED → plug into a PC
2. Drag `.wav` files into the root of the disk (**one file is best**)
3. **Short-press BOOT** and wait for two green blinks (blue = something is wrong, check the serial log)
4. Eject safely → hold BOOT 3 s to return to microphone mode → plug into the phone
5. Pick **ESP32-S3 USB Mic** in the recording app, short-press BOOT to play

### Which file plays

**Only one.** If the disk holds two or more `.wav` files, the one with the **newest modification
time** wins (ties broken by the smaller file name). Playback stops at the end — no looping, no
"press to skip".

### Supported formats

| Item | Range |
|---|---|
| Container | RIFF/WAVE (PCM, IEEE float, WAVE_FORMAT_EXTENSIBLE) |
| Sample rate | 8k – 192k (linearly resampled to 48 kHz) |
| Bit depth | 8 / 16 / 24 / 32 |
| Channels | 1 – 8 (downmixed to mono) |

No MP3, no compressed WAV (ADPCM / ATRAC etc.).

---

## Build it yourself

The toolchain is **deliberately not in this repo** (~6 GB). The convention is to put it next to
the repo:

```
<any directory>/
├─ ESP32-Audio/     ← this repo
├─ esp-env/         ← ESP-IDF v5.4.1 + xtensa toolchain (delete the folder to reclaim space)
└─ pytools/         ← host C compiler (zig; only needed for the unit tests)
```

```powershell
# 1) set up the toolchain (~10-15 min, 6 GB)
pwsh -ExecutionPolicy Bypass -File tools\setup_env.ps1

# 2) build
pwsh -ExecutionPolicy Bypass -File tools\build.ps1

# 3) flash (replace COM5)
pwsh -ExecutionPolicy Bypass -File tools\flash.ps1 -Port COM5

# 4) first use / reset the audio disk: write the demo WAVs into the storage partition
pwsh -ExecutionPolicy Bypass -File tools\storage-flash.ps1 -Port COM5

# 5) host-side unit tests, no hardware needed (125 checks)
pwsh -ExecutionPolicy Bypass -File tools\selftest.ps1

# 6) static verification of the artifacts: partition table / FAT image / USB descriptors (43 checks)
. .\tools\env.ps1 ; Initialize-IdfEnv
& $global:IDF_PY tools\verify_build.py
```

Already have ESP-IDF? `idf.py build` works too, as long as it is **v5.4.x** targeting `esp32s3`.
If your toolchain lives elsewhere, point `$env:ESP_ENV_ROOT` / `$env:PY_TOOLS` at it — no code
edits needed. The pitfalls we hit (submodules, Xtensa vs RISC-V, PowerShell encoding…) are
collected in [docs/05-环境重建.md](docs/05-环境重建.md) (Chinese).

---

## Repository layout

```
ESP32-Audio/
├─ prebuilt/                ready-to-flash binaries + instructions
├─ firmware/                ESP-IDF project
│  ├─ partitions.csv        partition table (8 MB flash, ~4.94 MB for storage)
│  ├─ sdkconfig.defaults    defaults (UAC 48k/16bit/mono)
│  ├─ components/
│  │  └─ usb_device_uac/    vendored Espressif component (edits in LOCAL_PATCH.md)
│  ├─ storage_files/        audio-disk source (3 demo WAVs + bilingual README.TXT)
│  └─ main/                 application code
├─ host_test/               host-side unit tests (plain C, no hardware)
├─ tools/                   build / flash / selftest / analysis / env setup
├─ docs/                    wiring, flashing, test report, troubleshooting, env setup
└─ THIRD_PARTY_NOTICES.md   third-party licenses
```

Modules in `firmware/main/`:

| File | Responsibility |
|---|---|
| `main.c` | boot and the top-level loop of both modes |
| `mode_mgr.c/.h` | mode persistence (NVS), BOOT short/long press, reboot on switch |
| `usb_app.c` | which descriptor set to enumerate, flush on bus disconnect |
| `msc_flash.c` | block read/write callbacks for USB-disk mode |
| `storage.c/.h` | raw FAT reads/writes, 4 KB cache, directory-region write-through |
| `fatdir.c/.h` | derive "must flush now" ranges from the boot sector, walk the root directory |
| `disk_check.c/.h` | the on-disk verification triggered by a short press in disk mode |
| `wav.c` / `wav_select.c` | WAV header parsing / picking which file to play |
| `pcm_conv.c` / `pcm_ring.c` | bit-depth / channel / rate conversion / ring buffer |
| `player.c` | playback task: read → convert → push to the mic stream |
| `mic_stream.c` | the supply side of the UAC IN callback (pads with silence) |
| `status_led.c` | WS2812 status LED (GPIO48), steady colour + N blinks |

---

## Implementation notes

- **Audio path**: read-only FAT mount → WAV parse → normalize to 48k/16bit/mono → 32 KB ring
  buffer → UAC IN callback. Output is constant-rate; underruns are padded with silence so the
  host never sees a gap
- **Storage**: the `storage` partition is **raw FAT** (no wear levelling) so a PC can read/write
  it block-by-block; microphone mode mounts it read-only
- **Mode switching**: stored in NVS, then reboot to re-enumerate (changing descriptors on a
  running USB device is not reliable)
- **Descriptors**: a complete MSC configuration was added to the vendored `usb_device_uac`,
  selected at runtime with the weak symbol `uac_desc_want_msc()`
- **Anti-stall**: if the buffer stays full for 2.5 s, assume nobody is reading, drop the playback,
  clear the buffer and go back to green — so a blue LED can't stay on forever when the device is
  enumerated but no app has opened the mic
- **Bad-file fallback**: `play_file()` returns `PLAY_SKIPPED` for files it cannot open or that are
  too small / have a broken header, and the player moves on to the next candidate; if everything
  fails it blinks red twice. One bad file never kills playback
- **Write safety**:
  1. the 4 KB read-modify-write cache is guarded by a recursive mutex (periodic flush and the MSC
     callback are different tasks)
  2. `storage_raw_sync()` is forced before a mode-switch reboot
  3. **directory-region write-through** — writes that touch the boot sector or root-directory
     entries are flushed immediately; FAT and data clusters still go through the cache
  4. **disconnect fallback** — one more sync when USB is unmounted or suspended

Item 3 exists because of a real bug: with a single 4 KB cache slot, the host's final directory-entry
update (the one that sets `size`) can sit in the cache and die on unplug, while the old `size=0`
entry has long since been evicted to flash — the symptom is "the WAV I copied became 0 bytes".
Root-cause analysis, reproduction and the power-loss-equivalent test (hard reset 151 ms after the
copy) are in [docs/03-测试报告.md](docs/03-测试报告.md) §6.9 (Chinese).

---

## Verified on hardware

| Item | Result |
|---|---|
| USB enumeration | `VID_303A&PID_8000` → `Microphone (usb uac)` |
| Injection quality | 48k/16bit/mono, 99.8 % of samples within 1 LSB; idle floor −91 dBFS |
| USB-disk mode | `PID_8001` → drive F:, ~384 KB/s writes |
| Buttons | 3.86 s long press to switch / short press to play / restart while playing / green when done |
| Multiple files | newest timestamp wins (correlation 1.000 vs 0.001 for the older file) |
| Short-press verify | all 4 paths pass (ok / 0-byte / garbage header / no wav) |
| 0-byte fix | hard reset 151 ms after copy — directory entry `size` still intact |
| Host unit tests | 125 / 125 |
| Static verification | 43 / 43 |

**Limits**

- **Microphone direction only** — no speaker channel (two-way audio needs a UAC reconfiguration
  plus an I2S output path)
- ~4.94 MB of storage; keep individual WAVs under 4 MB
- Phone compatibility was spot-checked on a few models only (Android MSC support varies) —
  **copying files from a PC is the recommended path**
- No MP3, no compressed WAV

---

## Documentation

| Doc | Contents |
|---|---|
| [01-硬件与接线](docs/01-硬件与接线.md) | board requirements, USB port, BOOT key, LED |
| [02-烧录与使用](docs/02-烧录与使用.md) | flashing, mode switching, copying audio, blink codes, serial |
| [03-测试报告](docs/03-测试报告.md) | 125 unit checks + 43 static checks + hardware data + root causes |
| [04-排错](docs/04-排错.md) | won't enumerate, 0-byte files, extra directories on the disk, build errors |
| [05-环境重建](docs/05-环境重建.md) | ESP-IDF setup, restricted-network workarounds, pitfalls |

(The docs are written in Chinese; the source comments are Chinese too.)

## License

Our own code is MIT — see [LICENSE](LICENSE). Third-party components (usb_device_uac / TinyUSB /
ESP-IDF / cmake_utilities) keep their own licenses, listed in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

`firmware/components/usb_device_uac/` is an Apache-2.0 component from Espressif; this project
modifies it in 5 places, documented one by one in
[LOCAL_PATCH.md](firmware/components/usb_device_uac/LOCAL_PATCH.md) as Apache-2.0 requires.
