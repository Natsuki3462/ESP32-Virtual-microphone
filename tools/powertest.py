#!/usr/bin/env python3
"""powertest.py - 模拟拔线：拷贝文件后立刻硬复位，验证目录项是否已落盘

用途：验证 storage.c 的"目录区写透"是否真的堵住了 0 字节文件。

原理：
    主机写完一个文件的最后一步是"回写目录项(size=真值)"。这一笔如果还留在
    固件的 4KB 读改写缓存里，拔线就变成 0 字节。所以这里在拷贝结束的瞬间用
    RTS/EN 硬复位芯片 —— 等价于断电，RAM 里的缓存全丢，Flash 上剩下什么就是
    什么。之后再读 Flash 的根目录区看 size 字段。

    注意：硬复位不会触发 tud_umount_cb（芯片直接重启），所以不会掩盖问题；
    周期回写（2 s）则可能来不及 —— 这正是我们要抢的时间窗。

用法:
    python tools/powertest.py COM7 <源文件> <目标盘符> <目标文件名>
    然后用 esptool read_flash 读根目录区核对
"""
import os
import shutil
import sys
import time

import serial


def open_port(port, baud=115200):
    ser = serial.Serial()
    ser.port = port
    ser.baudrate = baud
    ser.timeout = 0.1
    ser.dtr = False
    ser.rts = False
    ser.open()
    return ser


def hard_reset(ser):
    """只拉 EN 复位，不动 IO0（不进下载模式）。"""
    ser.rts = True
    time.sleep(0.10)
    ser.rts = False
    time.sleep(0.05)


def main():
    if len(sys.argv) < 5:
        print(__doc__)
        return 2
    port, src, drive, dst_name = sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4]
    if not drive.endswith(":"):
        drive += ":"
    dst = os.path.join(drive + os.sep, dst_name)

    size = os.path.getsize(src)
    print(f"源文件 {src}  {size} 字节")
    print(f"目标   {dst}")

    ser = open_port(port)
    try:
        t0 = time.time()
        shutil.copyfile(src, dst)
        # 关键：copyfile 返回只代表写进了 Windows 的文件缓存，不代表到了设备。
        # fsync 会走 FlushFileBuffers，把数据真正推给 U 盘 —— 这时设备的 4KB
        # 读改写缓存里才有"目录项"，才是我们要测的状态。
        fd = os.open(dst, os.O_RDWR)
        try:
            os.fsync(fd)
        finally:
            os.close(fd)
        t1 = time.time()
        # 数据已到设备、且没有任何 SYNCHRONIZE CACHE -> 立刻断电
        hard_reset(ser)
        t2 = time.time()
    finally:
        ser.close()

    print(f"拷贝+刷主机缓存 耗时 {t1 - t0:.2f} s，复位耗时 {(t2 - t1) * 1000:.0f} ms")
    print(f"目标文件可见大小 {os.path.getsize(dst)} 字节（主机视角）")
    print("请立刻用 esptool 读 Flash 根目录区核对 size 字段")
    return 0


if __name__ == "__main__":
    sys.exit(main())
