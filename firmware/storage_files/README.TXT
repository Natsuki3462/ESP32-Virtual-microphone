ESP32-S3 USB Mic - Audio Disk
=============================
This disk holds the WAV files that get injected into the USB microphone.
This disk 里放的是要注入麦克风通道的 WAV 文件。


[ 中文 ]
--------
拷音频：
  1. 把 .wav 拖到本盘根目录（建议只留一个）。
  2. 短按 BOOT 校验：绿闪 2 下 = 已完整写入 Flash，可以安全拔出；
     蓝闪 2 下 = 有坏文件（串口日志会点名）；一直红不闪 = 盘里没有 .wav。
  3. 安全弹出，长按 BOOT 3 秒切回麦克风模式。
  4. 短按 BOOT 播放；播放中再按 = 从头重播。播完灯回绿。

格式：任意采样率 (8k-192k) / 8/16/24/32 bit / 单声道或立体声。
      板子会自动转成 48kHz 16bit 单声道送进麦克风通道。
      不支持 MP3，不支持压缩 WAV（ADPCM 等）。

选哪个文件：只播一个。盘里有两个及以上 .wav 时，
      始终播【修改时间最新】的那个（时间相同则取文件名小的）。

状态灯：红灯 = U 盘模式 / 绿灯 = 麦克风待机 / 蓝灯 = 正在注入音频。
容量：整盘约 4.9 MB，单个文件建议 < 4 MB。


[ English ]
-----------
Copying audio in:
  1. Drop .wav files into the root of this disk (one file is best).
  2. Short-press BOOT to verify: 2 green blinks = fully written to flash,
     safe to unplug; 2 blue blinks = some file is broken (the serial log
     names it); steady red with no blink = no .wav on the disk.
  3. Eject safely, then hold BOOT for 3 s to switch back to microphone mode.
  4. Short-press BOOT to play; press again while playing to restart.
     The LED returns to green when playback ends.

Formats: any sample rate (8k-192k), 8/16/24/32 bit, mono or stereo.
     Everything is converted to 48 kHz / 16 bit / mono for the mic stream.
     No MP3, no compressed WAV (ADPCM etc.).

Which file plays: only one. If two or more .wav files exist, the one with
     the newest modification time wins (ties broken by file name).

LED: red = USB disk mode / green = mic idle / blue = injecting audio.
Capacity: about 4.9 MB total, keep a single file under 4 MB.
