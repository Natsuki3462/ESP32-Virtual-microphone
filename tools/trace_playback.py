#!/usr/bin/env python3
"""trace_playback.py - 追踪一段录音里"播放位置随时间怎么变"

用来区分三种行为：
    * 从头完整播放一次      -> 位置从 0 单调走到结尾
    * 播放中再按 -> 从头重播 -> 位置走到中途后跳回 0（轨迹出现回跳）
    * 取流卡住后恢复        -> 位置出现跳跃但方向不变

窗口取 1.0 秒、步进 0.2 秒：测试素材是单音序列（每 0.25-0.5 秒一个音），
窗口太短会和其它同音区混起来，1 秒窗口才够区分。

用法:
    python tools/trace_playback.py rec/xxx.wav [参考.wav]
"""

import sys
import wave

import numpy as np


def load_wav(path):
    with wave.open(path, "rb") as w:
        rate = w.getframerate()
        n = w.getnframes()
        a = np.frombuffer(w.readframes(n), dtype="<i2").astype(np.float64)
    return a, rate


def locate(seg, ref):
    """seg（比 ref 短）在 ref 中的最佳起点，归一化互相关。"""
    L, Lr = len(seg), len(ref)
    if L < 256 or L > Lr:
        return None, 0.0
    n = 1 << int(np.ceil(np.log2(Lr + L)))
    corr = np.fft.irfft(np.fft.rfft(ref, n) * np.conj(np.fft.rfft(seg, n)), n)
    num = corr[: Lr - L + 1]
    if len(num) == 0:
        return None, 0.0
    r = ref.astype(np.float64)
    cs = np.concatenate(([0.0], np.cumsum(r * r)))
    win_e = cs[L:] - cs[:-L]
    denom = np.sqrt(float(np.sum(seg ** 2)) * win_e)
    with np.errstate(divide="ignore", invalid="ignore"):
        score = np.where(denom > 0, num / denom, 0.0)
    k = int(np.argmax(score))
    return k, float(score[k])


def main():
    rec_path = sys.argv[1] if len(sys.argv) > 1 else "rec/live1.wav"
    ref_path = (sys.argv[2] if len(sys.argv) > 2
                else "firmware/storage_files/demo_01_48k_mono.wav")

    rec, rate = load_wav(rec_path)
    ref, _ = load_wav(ref_path)
    print(f"录音 {rec_path}: {len(rec)/rate:.2f}s")
    print(f"参考 {ref_path}: {len(ref)/rate:.2f}s")
    print()

    # 找有声区域
    flen = int(rate * 0.01)
    nfr = len(rec) // flen
    rms = np.sqrt((rec[: nfr * flen].reshape(nfr, flen) ** 2).mean(axis=1))
    loud = 20 * np.log10(np.maximum(rms, 1e-9) / 32768.0) > -55.0
    idx = np.flatnonzero(loud)
    if len(idx) == 0:
        print("全程静音")
        return 1
    start, end = idx[0] * flen, (idx[-1] + 1) * flen
    print(f"有声区域: {start/rate:.2f}s .. {end/rate:.2f}s  ({(end-start)/rate:.2f}s)")

    win = int(rate * 1.0)
    hop = int(rate * 0.2)
    pos = start
    rows = []
    while pos + win <= end:
        seg = rec[pos : pos + win]
        k, conf = locate(seg, ref)
        if k is not None and conf > 0.5:
            rows.append(((pos - start) / rate, k / rate, conf))
        pos += hop

    if not rows:
        print("没找到可对齐的窗口（可能播的不是这个参考文件）")
        return 1

    print()
    print(f"{'录音内相对时间(s)':>16}  {'对应源位置(s)':>13}  {'相关':>6}")
    print("-" * 44)
    prev = None
    jumps = []
    for rel, src, conf in rows:
        mark = ""
        if prev is not None:
            d_src = src - prev[1]
            d_rel = rel - prev[0]
            # 源位置应当以和录音相同的速度前进；差太多说明发生了跳转
            if abs(d_src - d_rel) > 0.35:
                mark = "  <== 跳转"
                jumps.append((rel, prev[1], src))
        print(f"{rel:16.2f}  {src:13.2f}  {conf:6.3f}{mark}")
        prev = (rel, src)
    print("-" * 44)

    total = len(ref) / rate
    if not jumps:
        print("轨迹连续、无跳转 -> 一次完整播放")
    else:
        for rel, a, b in jumps:
            if b < a - 0.3:
                print(f"在录音 {rel:.2f}s 处源位置从 {a:.2f}s 跳回 {b:.2f}s "
                      f"-> 从头重播（短按触发 PLAY_RESTART）")
            else:
                print(f"在录音 {rel:.2f}s 处源位置从 {a:.2f}s 跳到 {b:.2f}s "
                      f"-> 正向跳跃，可能是取流卡顿后恢复")
    print()
    print(f"参考文件长度 {total:.2f}s；轨迹最大源位置 "
          f"{max(r[1] for r in rows):.2f}s")
    return 0


if __name__ == "__main__":
    sys.exit(main())
