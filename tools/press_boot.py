#!/usr/bin/env python3
"""press_boot.py - 通过串口 DTR 模拟一次 BOOT 按键（不用手按）

原理：这块板 CH343/CH340 的 DTR 接 IO0(BOOT)、RTS 接 EN。
只在需要按下时拉 dtr，不动 rts，就不会触发复位。

用法:
    python tools/press_boot.py COM7 0.15 8
    # 参数：串口 按住时长(秒) 之后继续读日志的秒数

注意：不能与 read_serial.py 同时打开同一个串口。
"""
import sys
import time

import serial


def open_port(port, baud=115200):
    ser = serial.Serial()
    ser.port = port
    ser.baudrate = baud
    ser.timeout = 0.1
    ser.dtr = False          # 必须在 open() 之前设置，否则 open() 会拉高
    ser.rts = False
    ser.open()
    return ser


def main():
    port = sys.argv[1] if len(sys.argv) > 1 else "COM7"
    hold = float(sys.argv[2]) if len(sys.argv) > 2 else 0.15
    after = float(sys.argv[3]) if len(sys.argv) > 3 else 8.0

    ser = open_port(port)
    try:
        # 按下：DTR 高 -> IO0 低（经反相三极管）
        ser.dtr = True
        print(f"[press] 按住 BOOT {hold * 1000:.0f} ms")
        time.sleep(hold)
        ser.dtr = False
        print("[press] 松开")

        buf = b""
        end = time.time() + after
        while time.time() < end:
            chunk = ser.read(4096)
            if chunk:
                buf += chunk
    finally:
        ser.close()

    text = buf.decode("utf-8", "replace")
    sys.stdout.write(text)
    if buf and not text.endswith("\n"):
        sys.stdout.write("\n")
    print(f"\n--- 收到 {len(buf)} bytes / {after:.0f}s ---")
    return 0


if __name__ == "__main__":
    sys.exit(main())
