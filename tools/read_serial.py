#!/usr/bin/env python3
"""read_serial.py - 抓取开发板串口日志（非交互，适合脚本/自动化）

用法:
    python tools/read_serial.py COM7 8            # 读 8 秒，不动板子
    python tools/read_serial.py COM7 8 --reset    # 先复位再读（能抓到完整启动日志）

说明：板子上的 CH343/CH340 通常 RTS->EN、DTR->IO0。

注意：pyserial 默认在 open() 时把 DTR/RTS 都置为有效电平，而 RTS 接 EN，
所以"只是打开串口"也会把板子复位一次。本脚本在 open() 之前先把 dtr/rts 置为
False，这样默认读取完全不影响板子运行；需要复位时再用 --reset 显式跑一遍
esptool 的 classic reset 时序。
"""
import argparse
import sys
import time

import serial


def open_port(port, baud):
    """打开串口但不碰 EN/IO0：必须在 open() 之前设置 dtr/rts。"""
    ser = serial.Serial()
    ser.port = port
    ser.baudrate = baud
    ser.timeout = 0.2
    ser.dtr = False          # 关键：先置 False，open() 才不会拉高
    ser.rts = False          # 关键：RTS -> EN，拉高即复位
    ser.open()
    return ser


def do_reset(ser):
    """与 esptool 的 classic reset 一致：RTS->EN, DTR->IO0（经三极管反相）。"""
    ser.rts = True
    ser.dtr = False
    time.sleep(0.12)
    ser.dtr = True
    ser.rts = False
    time.sleep(0.05)
    ser.dtr = False
    time.sleep(0.05)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("port")
    ap.add_argument("seconds", nargs="?", type=float, default=8.0)
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--reset", action="store_true")
    ap.add_argument("--follow", metavar="FILE",
                    help="流式模式：边收边写入 FILE 并立即 flush，"
                         "后台跑时也能用 Get-Content 实时看（默认是收完才一次性输出）")
    args = ap.parse_args()

    try:
        ser = open_port(args.port, args.baud)
    except Exception as e:  # noqa: BLE001
        print(f"打开 {args.port} 失败: {e}", file=sys.stderr)
        return 1

    if args.reset:
        do_reset(ser)

    if args.follow:
        # 流式模式：每收到一块就解码、写文件、flush。
        # 后台运行时 stdout 被重定向会变成块缓冲，进程结束前什么都看不到，
        # 所以这里绕开 stdout 直接写文件并强制落盘。
        total = 0
        end = time.time() + args.seconds
        with open(args.follow, "a", encoding="utf-8", newline="") as fp:
            fp.write(f"=== 开始监听 {args.port} @ {args.baud}  "
                     f"{time.strftime('%Y-%m-%d %H:%M:%S')} ===\n")
            fp.flush()
            while time.time() < end:
                chunk = ser.read(4096)
                if chunk:
                    total += len(chunk)
                    fp.write(chunk.decode("utf-8", "replace"))
                    fp.flush()
        ser.close()
        with open(args.follow, "a", encoding="utf-8", newline="") as fp:
            fp.write(f"\n=== 结束：{total} bytes / {args.seconds:.0f}s ===\n")
        print(f"--- {total} bytes 已写入 {args.follow} ---")
        return 0

    buf = b""
    end = time.time() + args.seconds
    while time.time() < end:
        chunk = ser.read(4096)
        if chunk:
            buf += chunk
    ser.close()

    text = buf.decode("utf-8", "replace")
    sys.stdout.write(text)
    if buf and not text.endswith("\n"):
        sys.stdout.write("\n")
    print(f"\n--- {len(buf)} bytes / {args.seconds:.0f}s ---")
    return 0


if __name__ == "__main__":
    sys.exit(main())
