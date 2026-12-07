#!/usr/bin/env python3
"""verify_audio.py - 分析麦克风录音，找出"音频注入"段并核对内容

用法:
    python tools/verify_audio.py 录音.wav
    python tools/verify_audio.py 录音.wav --ref firmware/storage_files/demo_01_48k_mono.wav

做的事:
    1. 按 10ms 帧算 RMS，找出响度超过门限的连续段（= 有声音被注入）
    2. 每一段与参考 WAV 做 FFT 互相关，定位它对应参考文件里的第几个采样
       - 偏移 ≈ 0    -> 从头开始播（首次播放 / 重播）
       - 偏移 在中间 -> 接着上次的位置继续（取流恢复，不是重播）
    3. 打印判定结论

只依赖标准库 + numpy。
"""

import argparse
import struct
import sys
import wave

import numpy as np


def load_wav(path):
    with wave.open(path, "rb") as w:
        ch = w.getnchannels()
        width = w.getsampwidth()
        rate = w.getframerate()
        n = w.getnframes()
        raw = w.readframes(n)
    if width != 2:
        raise SystemExit(f"{path}: 只支持 16bit PCM，当前 {width * 8} bit")
    a = np.frombuffer(raw, dtype="<i2").astype(np.float32)
    if ch > 1:
        a = a.reshape(-1, ch).mean(axis=1)
    return a, rate


def to_db(x):
    rms = float(np.sqrt(np.mean(x.astype(np.float64) ** 2)))
    return 20 * np.log10(rms / 32768.0) if rms > 0 else -999.0


def find_bursts(a, rate, frame_ms=10, thresh_db=-55.0, min_ms=120, gap_ms=80):
    """返回 [(start_sample, end_sample)]，只保留够长、够响的段。"""
    flen = max(1, int(rate * frame_ms / 1000))
    nfr = len(a) // flen
    if nfr == 0:
        return []
    frames = a[: nfr * flen].reshape(nfr, flen).astype(np.float64)
    rms = np.sqrt((frames ** 2).mean(axis=1))
    loud = 20 * np.log10(np.maximum(rms, 1e-9) / 32768.0) > thresh_db

    # 填补短空隙，去掉短脉冲
    gap_fr = max(1, int(gap_ms / frame_ms))
    i = 0
    while i < len(loud):
        if not loud[i]:
            j = i
            while j < len(loud) and not loud[j]:
                j += 1
            if 0 < i and j < len(loud) and (j - i) <= gap_fr:
                loud[i:j] = True
            i = j
        else:
            i += 1

    min_fr = max(1, int(min_ms / frame_ms))
    out = []
    i = 0
    while i < len(loud):
        if loud[i]:
            j = i
            while j < len(loud) and loud[j]:
                j += 1
            if (j - i) >= min_fr:
                out.append((i * flen, min(j * flen, len(a))))
            i = j
        else:
            i += 1
    return out


def fit_ref_in_window(win, ref):
    """在录音窗口 win 里滑动整个参考文件 ref，返回 (起始偏移, 归一化相关系数)。

    比"拿一小段去 ref 里找"可靠得多：

    1. 用整段相关而不是开头 0.17 s —— 测试素材是对称旋律（524-588-660-660-784-784-
       660-588-588-524-524 Hz），前后半段高度相似，短探针会和后半段同音区打出一样高的
       峰，把"从头播放"误判成"从 2.57s 续播"。
    2. 允许参考在窗口里前后滑动 —— 有声段是按 RMS 门限切出来的，边界会偏早或偏晚几毫秒，
       固定用 seg 的开头去比对是错位的，相关系数会莫名其妙掉到 0.5 左右。
    """
    Lr = len(ref)
    Lw = len(win)
    if Lw < Lr:
        return None, 0.0

    n = 1 << int(np.ceil(np.log2(Lw + Lr)))
    corr = np.fft.irfft(np.fft.rfft(win, n) * np.conj(np.fft.rfft(ref, n)), n)
    num = corr[: Lw - Lr + 1]
    if len(num) == 0:
        return None, 0.0

    w = win.astype(np.float64)
    cs = np.concatenate(([0.0], np.cumsum(w * w)))
    win_energy = cs[Lr:] - cs[:-Lr]          # 每个偏移处窗口内的能量
    ref_energy = float(np.sum(ref.astype(np.float64) ** 2))

    denom = np.sqrt(ref_energy * win_energy)
    with np.errstate(divide="ignore", invalid="ignore"):
        score = np.where(denom > 0, num / denom, 0.0)

    k = int(np.argmax(score))
    return k, float(score[k])


def trace_burst(rec, s, e, ref, rate, win_s=1.0, hop_s=0.2, conf_min=0.9):
    """在有声段 [s, e) 内按窗口追踪播放位置，判断里面是否发生了"从头重播"。

    返回 (rows, verdict, detail)：
        rows    所有可信窗口 [(相对时间, 源位置, 相关)]
        verdict 'restart' / 'continuous' / 'unknown'
        detail  用于打印的一句话说明

    判定不用那些跨在"打断点"上的窗口 —— 它们一半属于上一次播放、一半属于下一次，
    相关只有 0.5~0.8，会给出假的极值。真正的证据是：

        高可信窗口里出现"源位置接近 0，但已经离段起点有一段距离"的点。

    因为正常播放时源位置和录音时间同步前进，源位置回到 0 只可能是重新开始。
    """
    win = int(rate * win_s)
    hop = int(rate * hop_s)
    span = e - s
    if win > span:                      # 段太短，缩窗口
        win = max(int(rate * 0.25), span // 2)
        hop = max(1, win // 4)
    if win < 256:
        return [], "unknown", "段太短，无法追踪"

    raw = []
    pos = s
    while pos + win <= e:
        seg = rec[pos : pos + win]
        k, conf = locate_in(seg, ref)
        if k is not None:
            raw.append(((pos - s) / rate, k / rate, conf))
        pos += hop

    rows = [r for r in raw if r[2] >= conf_min]
    if not rows:
        return raw, "unknown", "没有足够可信的窗口"

    # 找"源位置≈0 但离段起点不近"的点 => 发生了从头重播
    starts = [r for r in rows if r[1] < 0.12 and r[0] > 0.30]
    if starts:
        t = starts[0][0]
        # 只用高可信窗口统计"打断前播到哪"，低可信窗口是跨在打断点上的混合波形，
        # 会给出像 1.91s / 2.00s 这种假位置
        before = [r[1] for r in rows if r[0] < t - 0.25]
        if before:
            msg = f"在 {t:.2f}s 处重新从 0.00s 开始（打断前已播到 {max(before):.2f}s）"
        else:
            msg = f"在 {t:.2f}s 之前有一次播放被打断，随后从头重播"
        return rows, "restart", msg

    mono = all(
        abs(rows[i][1] - rows[i - 1][1] - (rows[i][0] - rows[i - 1][0])) <= 0.35
        for i in range(1, len(rows))
    )
    if mono:
        return rows, "continuous", "位置连续前进，一次完整播放"
    return rows, "unknown", "位置有跳转但方向不明确（可能取流卡顿）"


def locate_in(seg, ref):
    """seg（可短于 ref）在 ref 里的最佳起点 + 归一化相关。"""
    L, Lr = len(seg), len(ref)
    if L < 256:
        return None, 0.0
    if L > Lr:
        seg = seg[:Lr]
        L = Lr
    n = 1 << int(np.ceil(np.log2(Lr + L)))
    corr = np.fft.irfft(np.fft.rfft(ref, n) * np.conj(np.fft.rfft(seg, n)), n)
    num = corr[: Lr - L + 1]
    if len(num) == 0:
        return None, 0.0
    r = ref.astype(np.float64)
    cs = np.concatenate(([0.0], np.cumsum(r * r)))
    win_e = cs[L:] - cs[:-L]
    denom = np.sqrt(float(np.sum(seg.astype(np.float64) ** 2)) * win_e)
    with np.errstate(divide="ignore", invalid="ignore"):
        score = np.where(denom > 0, num / denom, 0.0)
    k = int(np.argmax(score))
    return k, float(score[k])


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("rec")
    ap.add_argument("--ref", default="firmware/storage_files/demo_01_48k_mono.wav")
    ap.add_argument("--thresh", type=float, default=-55.0)
    ap.add_argument("--log", default="", help="额外把报告写成这个 UTF-8 文件")
    args = ap.parse_args()

    lines = []

    def out(s=""):
        print(s)
        lines.append(s)

    rec, rate = load_wav(args.rec)
    ref, ref_rate = load_wav(args.ref)
    out(f"录音 : {args.rec}  {len(rec) / rate:.2f} s @ {rate} Hz")
    out(f"参考 : {args.ref}  {len(ref) / ref_rate:.2f} s @ {ref_rate} Hz")

    # 采样率不同会直接毁掉互相关：设备把 24k 的源文件重采样到 48k 注入，
    # 拿原文件去比就完全对不上（曾出现相关 0.48 的假失败）。这里先线性插值
    # 把参考重采样到录音的采样率，再走后面的比对。
    if rate != ref_rate:
        out(f"  参考重采样 {ref_rate} -> {rate} Hz 以便比对")
        n_out = int(round(len(ref) * rate / ref_rate))
        if n_out < 2:
            raise SystemExit("参考文件太短，无法重采样")
        x_old = np.arange(len(ref)) / ref_rate
        x_new = np.arange(n_out) / rate
        ref = np.interp(x_new, x_old, ref).astype(np.float32)
        ref_rate = rate
        out(f"  重采样后参考时长 {len(ref) / ref_rate:.2f} s")
    out()

    bursts = find_bursts(rec, rate, thresh_db=args.thresh)
    if not bursts:
        out("没有检测到任何有声段 —— 录到的全程是静音。")
        out("可能原因: 键没按到 / 板子不在麦克风模式 / 存储里没有 WAV。")
        _write_log(args.log, lines)
        return 1

    out(f"检测到 {len(bursts)} 个有声段：")
    out(f"{'#':>2}  {'开始(s)':>8}  {'时长(s)':>8}  {'电平':>9}  {'峰值':>7}  "
        f"{'对应源位置':>12}  {'相关':>6}")
    out("-" * 78)
    for i, (s, e) in enumerate(bursts, 1):
        seg = rec[s:e]
        db = to_db(seg)
        peak = int(np.max(np.abs(seg)))

        # 在"有声段前后各留 80 ms"的窗口里滑动参考文件做对齐，
        # 避开 RMS 门限切边界造成的几毫秒错位
        pad = int(rate * 0.08)
        ws = max(0, s - pad)
        we = min(len(rec), e + pad)
        win = rec[ws:we]
        # 窗口至少要装得下整个参考文件，不够就往前扩
        if len(win) < len(ref):
            ws = max(0, min(ws, e - len(ref)))
            we = min(len(rec), ws + len(ref) + 2 * pad)
            win = rec[ws:we]
        k, conf = fit_ref_in_window(win, ref)

        # k 是"参考文件在窗口里的起点"，减掉有声段之前那段填充才是它在文件里的真实位置
        lead = s - ws
        off = None if k is None else k - lead

        if off is None:
            pos, conf_s = "?", "-"
        else:
            if abs(off) < rate * 0.005:      # 0.2 ms 以内算 0，避免打印 "-0.00s"
                off = 0
            pos = f"{off / rate:.2f}s"
            conf_s = f"{conf:.3f}"
        out(f"{i:>2}  {s / rate:8.2f}  {(e - s) / rate:8.2f}  {db:9.1f}  {peak:7d}  "
            f"{pos:>12}  {conf_s:>6}")

        # 这一段比参考文件长 -> 里面很可能包含多次播放（被打断后重播）
        total = len(ref) / ref_rate
        dur = (e - s) / rate
        rows, verdict, detail = ([], "unknown", "")
        if dur > total * 1.25:
            rows, verdict, detail = trace_burst(rec, s, e, ref, rate)

        if off is not None:
            if conf < 0.5:
                out("      -> 与参考文件相关性低，可能播的是别的 WAV 或经过变调/重采样")
            elif verdict == "restart":
                out(f"      -> 判定为 **从头重播**：{detail}")
                out(f"         整段 {dur:.2f}s = 第一次被打断 + 完整重播 {total:.2f}s")
            elif verdict == "continuous":
                out("      -> 位置连续前进，一次完整播放")
            elif off < rate * 0.05:
                out("      -> 从文件开头开始（首次播放或重播）")
            elif dur < total * 0.8:
                out(f"      -> 只注入了 {dur:.2f}s，对应文件 {off / rate:.2f}s 起的一段")
            else:
                out(f"      -> 从文件 {off / rate:.2f}s / {total:.2f}s 处开始（续播，不是重播）")

        # 段内含多次播放时，把可信轨迹打出来
        if verdict == "restart" and rows:
            out("      可信播放位置轨迹（相关 >= 0.9）：")
            prev = None
            for rel, src, c in rows:
                mark = ""
                if prev is not None and abs(src - prev[1] - (rel - prev[0])) > 0.35:
                    mark = "  <== 跳转"
                out(f"        {rel:6.2f}s -> 源 {src:5.2f}s  (相关 {c:.3f}){mark}")
                prev = (rel, src)

    out("-" * 78)
    out("判定提示:")
    out("  按一次 BOOT          -> 1 段，从 0.00s 开始，时长≈源文件长度")
    out("  播放中再按一次       -> 出现第二个'从 0.00s 开始'的段，说明从头重播")
    out("  取流中断后恢复       -> 段从中间位置开始，说明是续播")

    # ------------------------------------------------------------------
    # 能量包络整段比对
    #
    # 上面按 RMS 门限切段、逐段套整个参考的做法，对"连续音调的测试音"很好用，
    # 但对真实语音不行：语音中间有停顿，会被切成好几段，每段只对应参考文件的一
    # 小部分，相关性必然很低（实测真实人声只到 0.48，会被误判成"播的是别的文件"）。
    #
    # 这里改用 50 ms 帧的能量包络做整段匹配。包络对相位、重采样、微小增益差异
    # 都不敏感，只反映"哪里响、哪里轻"，正好是判断"是不是同一个文件"需要的。
    # ------------------------------------------------------------------
    env_note = check_envelope(rec, ref, rate, ref_rate, out)
    if env_note is not None:
        lines.append(env_note)

    _write_log(args.log, lines)
    return 0


def _envelope(x, rate, win=0.05):
    """按 win 秒一帧算 RMS 包络。"""
    fl = max(1, int(win * rate))
    n = len(x) // fl
    if n == 0:
        return np.zeros(0, dtype=np.float64)
    frames = x[: n * fl].reshape(n, fl).astype(np.float64)
    return np.sqrt((frames ** 2).mean(axis=1))


def check_envelope(rec, ref, rate, ref_rate, out):
    """在录音里滑动参考文件的能量包络，判断是否为同一次完整播放。

    返回一行摘要字符串（供 --log 写盘），失败返回 None。
    """
    er = _envelope(rec, rate)
    ef = _envelope(ref, ref_rate)
    if len(ef) < 4 or len(er) < len(ef):
        out("")
        out("包络比对: 录音太短，装不下整个参考文件，跳过")
        return None

    best = (-2.0, 0)
    b = ef - ef.mean()
    b_norm = float(np.sqrt((b ** 2).sum()))
    if b_norm <= 0:
        return None
    for off in range(0, len(er) - len(ef) + 1):
        a = er[off: off + len(ef)]
        a = a - a.mean()
        den = float(np.sqrt((a ** 2).sum())) * b_norm
        if den <= 0:
            continue
        c = float((a * b).sum() / den)
        if c > best[0]:
            best = (c, off)

    conf, off = best
    start_s = off * 0.05

    # 有声帧上的 dB 差，用来判断"响的地方对不对得上"
    a = er[off: off + len(ef)]
    da = 20 * np.log10(np.maximum(a, 1e-9) / 32768.0)
    db = 20 * np.log10(np.maximum(ef, 1e-9) / 32768.0)
    mask = (db > -80) & (da > -80)
    if mask.sum() < 4:
        diff_mean = diff_med = float("nan")
    else:
        diff = np.abs(da[mask] - db[mask])
        diff_mean = float(diff.mean())
        diff_med = float(np.median(diff))

    out("")
    out("能量包络比对（对语音更可靠）:")
    out(f"  最佳对齐起点 : 录音 {start_s:.2f}s")
    out(f"  包络相关     : {conf:.4f}")
    if not np.isnan(diff_med):
        out(f"  有声帧 dB 差 : 均值 {diff_mean:.2f} dB / 中位 {diff_med:.2f} dB")
    out(f"  峰值         : 录音 {np.abs(rec).max():.0f} / 参考 {np.abs(ref).max():.0f}")

    if conf >= 0.95:
        verdict = "确认是同一次完整播放（包络吻合）"
    elif conf >= 0.85:
        verdict = "很可能是同一次播放（包络基本吻合）"
    elif conf >= 0.6:
        verdict = "部分吻合，可能是片段或经过处理"
    else:
        verdict = "不吻合，播的应该是别的文件"
    out(f"  结论         : {verdict}")
    return f"包络相关 {conf:.4f} @ {start_s:.2f}s -> {verdict}"


def _write_log(path, lines):
    if not path:
        return
    with open(path, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")


if __name__ == "__main__":
    sys.exit(main())
