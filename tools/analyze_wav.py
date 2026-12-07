#!/usr/bin/env python3
"""把一段录音按固定窗口切片，打印每片的 RMS 电平（dBFS），用来判断有没有声音被注入。

只依赖标准库。用法：
    python tools/analyze_wav.py 录音.wav [窗口秒数]
"""

import math
import struct
import sys
import wave


def main() -> int:
    if len(sys.argv) < 2:
        print(__doc__)
        return 2

    path = sys.argv[1]
    win = float(sys.argv[2]) if len(sys.argv) > 2 else 0.25

    with wave.open(path, "rb") as w:
        ch = w.getnchannels()
        width = w.getsampwidth()
        rate = w.getframerate()
        nframes = w.getnframes()
        raw = w.readframes(nframes)

    if width != 2:
        print(f"只支持 16bit PCM，当前 {width * 8} bit")
        return 2

    total = len(raw) // 2
    samples = struct.unpack("<%dh" % total, raw[: total * 2])

    per_win = max(1, int(rate * win))
    print(f"文件: {path}")
    print(f"格式: {rate} Hz / {ch} ch / {width * 8} bit / {nframes / rate:.2f} s")
    print()
    print(f"{'时间(s)':>10}  {'RMS(dBFS)':>9}  {'峰值':>7}  波形")
    print("-" * 68)

    loudest = -999.0
    loudest_at = 0.0
    for start in range(0, total, per_win * ch):
        block = samples[start : start + per_win * ch]
        if not block:
            break
        acc = 0
        peak = 0
        for s in block:
            acc += s * s
            if abs(s) > peak:
                peak = abs(s)
        rms = math.sqrt(acc / len(block))
        db = 20 * math.log10(rms / 32768.0) if rms > 0 else -999.0
        t = start / ch / rate
        if db > loudest:
            loudest = db
            loudest_at = t
        # 柱状条：-90 dB -> 0 格，0 dB -> 50 格
        bars = 0 if db < -90 else int((db + 90) / 90 * 50)
        print(f"{t:10.2f}  {db:9.1f}  {peak:7d}  {'#' * bars}")

    print("-" * 68)
    print(f"最响窗口: {loudest_at:.2f} s @ {loudest:.1f} dBFS")
    if loudest < -80:
        print("结论: 全程接近数字静音，没有检测到注入的音频。")
    elif loudest < -45:
        print("结论: 有极微弱信号（可能是底噪或极低音量素材）。")
    else:
        print("结论: 检测到明显音频信号。")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
