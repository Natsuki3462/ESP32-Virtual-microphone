#!/usr/bin/env python3
"""生成演示用 WAV 文件（纯标准库，无第三方依赖）。

用法:
    python tools/make_wav.py [输出目录]        # 默认 firmware/storage_files

生成 3 个不同格式的样本，覆盖固件的三条转换路径：
    demo_01_48k_mono.wav      48k/16bit/单声道（直通）
    demo_02_44k1_stereo.wav   44.1k/16bit/立体声（重采样 + 下混）
    demo_03_8k_8bit.wav       8k/8bit/单声道（大比例上采样 + 位深扩展）
"""
import math
import os
import struct
import sys
import wave


def write_wav(path, rate, channels, sampwidth, frames_bytes):
    with wave.open(path, "wb") as w:
        w.setnchannels(channels)
        w.setsampwidth(sampwidth)
        w.setframerate(rate)
        w.writeframes(frames_bytes)
    print(f"  {path}  ({len(frames_bytes)} bytes, {rate} Hz / {sampwidth*8} bit / {channels} ch)")


def pcm16(rate, seconds, notes):
    """生成一段带包络的简单旋律，返回 int16 单声道 bytes。"""
    out = bytearray()
    total = int(rate * seconds)
    seg = max(1, total // len(notes))
    for i in range(total):
        idx = min(len(notes) - 1, i // seg)
        freq = notes[idx]
        t = i / rate
        env = min(1.0, (i % seg) / (0.02 * rate)) * math.exp(-((i % seg) / seg) * 1.5)
        v = 0.55 * math.sin(2 * math.pi * freq * t) + 0.15 * math.sin(4 * math.pi * freq * t)
        s = int(max(-1.0, min(1.0, v * env)) * 30000)
        out += struct.pack("<h", s)
    return bytes(out)


def main():
    out_dir = sys.argv[1] if len(sys.argv) > 1 else os.path.join(
        os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "firmware", "storage_files")
    os.makedirs(out_dir, exist_ok=True)
    print(f"输出目录: {out_dir}")

    # 1) 48k / 16bit / mono  —— 直通
    notes = [523.25, 587.33, 659.25, 783.99, 659.25, 587.33, 523.25]
    mono48 = pcm16(48000, 3.0, notes)
    write_wav(os.path.join(out_dir, "demo_01_48k_mono.wav"), 48000, 1, 2, mono48)

    # 2) 44.1k / 16bit / stereo —— 重采样 + 下混（左右略有差异）
    mono44 = pcm16(44100, 3.0, [392.00, 440.00, 493.88, 587.33, 493.88, 440.00, 392.00])
    frames = bytearray()
    for i in range(0, len(mono44), 2):
        s = struct.unpack("<h", mono44[i:i + 2])[0]
        l = int(s * 0.9)
        r = int(s * 0.7)
        frames += struct.pack("<hh", max(-32768, min(32767, l)), max(-32768, min(32767, r)))
    write_wav(os.path.join(out_dir, "demo_02_44k1_stereo.wav"), 44100, 2, 2, bytes(frames))

    # 3) 8k / 8bit / mono —— 上采样 + 位深扩展
    notes8 = [440.00, 523.25, 659.25, 523.25]
    pcm = pcm16(8000, 2.0, notes8)
    b8 = bytearray()
    for i in range(0, len(pcm), 2):
        s = struct.unpack("<h", pcm[i:i + 2])[0]
        b8.append(max(0, min(255, 128 + (s >> 8))))
    write_wav(os.path.join(out_dir, "demo_03_8k_8bit.wav"), 8000, 1, 1, bytes(b8))

    readme = os.path.join(out_dir, "README.TXT")
    with open(readme, "w", encoding="utf-8", newline="\r\n") as f:
        f.write(
            "ESP32-S3 虚拟 USB 麦克风 —— 音频盘\r\n"
            "==================================\r\n\r\n"
            "用法：\r\n"
            "  1. 把 .wav 拷到本盘根目录（建议只留一个）。\r\n"
            "  2. 安全弹出，长按 BOOT 3 秒切回麦克风模式。\r\n"
            "  3. 短按 BOOT 播放；播放中再按 = 从头重播。\r\n\r\n"
            "格式：任意采样率(8k-192k) / 8/16/24/32bit / 单声道或立体声，\r\n"
            "      板子会自动转成 48kHz 16bit 单声道送进麦克风通道。\r\n"
            "      不支持 MP3、不支持压缩 WAV（ADPCM 等）。\r\n\r\n"
            "选哪个文件：只播一个。盘里有两个及以上 .wav 时，\r\n"
            "      始终播【修改时间最新】的那个（时间相同则取文件名小的）。\r\n\r\n"
            "状态灯：红灯=U盘模式 / 绿灯=麦克风待机 / 蓝灯=正在注入音频。\r\n"
            "容量：整盘约 4.9 MB，单个文件建议 < 4 MB。\r\n")
    print(f"  {readme}")


if __name__ == "__main__":
    main()
