#!/usr/bin/env python3
"""verify_build.py - 无硬件条件下的产物静态校验

检查项：
  1. 分区表：名称/偏移/大小是否与 partitions.csv 一致，是否越界
  2. 应用镜像是否装得进 factory 分区
  3. storage.bin 是否是合法 FAT 卷、根目录是否含预期文件
  4. USB 描述符：从 ELF 里取出 desc_device_* / desc_configuration_*，
     校验 wTotalLength、接口数、设备类、音频通道/位深、MSC 接口类

用法（用 IDF 的 python，里面有 pyelftools）：
  <idf_py> tools/verify_build.py
"""
import os
import struct
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BUILD = os.path.join(REPO, "firmware", "build")
ELF = os.path.join(BUILD, "esp32s3_usb_mic.elf")
APP = os.path.join(BUILD, "esp32s3_usb_mic.bin")
PT = os.path.join(BUILD, "partition_table", "partition-table.bin")
STORAGE = os.path.join(BUILD, "storage.bin")

FLASH_SIZE = 8 * 1024 * 1024
ok = 0
bad = 0


def check(cond, msg):
    global ok, bad
    if cond:
        ok += 1
        print(f"  [ OK ] {msg}")
    else:
        bad += 1
        print(f"  [FAIL] {msg}")


def section(t):
    print(f"\n== {t} ==")


# ---------------------------------------------------------------- 分区表
section("分区表")
parts = {}
data = open(PT, "rb").read()
for i in range(0, len(data), 32):
    e = data[i:i + 32]
    if len(e) < 32 or e[0] != 0xAA or e[1] != 0x50:
        continue
    ptype, subtype = e[2], e[3]
    off, size = struct.unpack("<II", e[4:12])
    name = e[12:28].split(b"\x00")[0].decode()
    parts[name] = (ptype, subtype, off, size)
    print(f"  {name:10s} type={ptype} sub={subtype} offset=0x{off:06x} size={size//1024} KB")

check(set(parts) == {"nvs", "phy_init", "factory", "storage"}, "四个分区齐全")
check(parts["storage"][2] == 0x300000, "storage 偏移 0x300000")
check(parts["storage"][2] + parts["storage"][3] <= FLASH_SIZE, "storage 不越界 8MB")
check(parts["factory"][2] == 0x10000, "factory 偏移 0x10000")

# ---------------------------------------------------------------- 应用镜像
section("应用镜像")
app_size = os.path.getsize(APP)
factory_size = parts["factory"][3]
print(f"  app = {app_size} B ({app_size/1024:.0f} KB), factory 分区 = {factory_size/1024:.0f} KB")
check(app_size < factory_size, f"应用装得进分区（占用 {app_size*100//factory_size}%）")
with open(APP, "rb") as f:
    magic = f.read(1)
check(magic == b"\xe9", "ESP 镜像魔数 0xE9")

# ---------------------------------------------------------------- 存储镜像
section("storage.bin（FAT 镜像）")
img = open(STORAGE, "rb").read()
check(len(img) == parts["storage"][3], f"镜像大小 = 分区大小（{len(img)} B）")

bs = img[0:512]
bps = struct.unpack("<H", bs[11:13])[0]
spc = bs[13]
rsvd = struct.unpack("<H", bs[14:16])[0]
nfat = bs[16]
rootent = struct.unpack("<H", bs[17:19])[0]
totsect = struct.unpack("<H", bs[19:21])[0] or struct.unpack("<I", bs[32:36])[0]
fatsz = struct.unpack("<H", bs[22:24])[0] or struct.unpack("<I", bs[36:40])[0]
print(f"  {bps} B/sector, {spc} sec/cluster, rsvd={rsvd}, FATs={nfat}, "
      f"root={rootent}, total={totsect}, FAT={fatsz} sectors")

check(bs[510] == 0x55 and bs[511] == 0xAA, "引导扇区签名 0x55AA")
check(bps in (512, 1024, 2048, 4096), f"每扇区字节数合法 ({bps})")
check(spc in (1, 2, 4, 8, 16, 32, 64, 128), f"每簇扇区数合法 ({spc})")
check(nfat == 2, f"FAT 副本数 = 2 ({nfat})")
check(totsect * bps == len(img), f"总扇区数 x 扇区大小 = 镜像大小 ({totsect*bps})")

data_sectors = totsect - (rsvd + nfat * fatsz + rootent * 32 // bps)
clusters = data_sectors // spc
fat_type = "FAT12" if clusters < 4085 else ("FAT16" if clusters < 65525 else "FAT32")
print(f"  簇数 = {clusters} -> {fat_type}")
check(clusters > 0, f"簇数 > 0（{clusters}）")

# 根目录（支持长文件名 LFN）
root_off = (rsvd + nfat * fatsz) * bps
files = []
lfn_parts = {}
for i in range(rootent):
    e = img[root_off + i * 32: root_off + (i + 1) * 32]
    if len(e) < 32 or e[0] == 0:
        break
    if e[0] == 0xE5:
        lfn_parts.clear()
        continue
    attr = e[11]
    if attr == 0x0F:                     # LFN 片段
        seq = e[0] & 0x1F
        raw = e[1:11] + e[14:26] + e[28:32]
        lfn_parts[seq] = raw.decode("utf-16-le", "ignore").split("\x00")[0]
        continue
    if attr & 0x08:                      # 卷标
        lfn_parts.clear()
        continue

    short = e[0:8].decode("ascii", "ignore").strip()
    ext = e[8:11].decode("ascii", "ignore").strip()
    size = struct.unpack("<I", e[28:32])[0]
    if lfn_parts:
        name = "".join(lfn_parts[k] for k in sorted(lfn_parts))
        lfn_parts.clear()
    else:
        name = short + ("." + ext if ext else "")
    files.append((name, size))
    print(f"  - {name:28s} {size:>8} B   (短名 {short + '.' + ext if ext else short})")

names = {f[0].upper() for f in files}
check("README.TXT" in names, "根目录含 README.TXT")
check(any(n.startswith("DEMO_01_48K_MONO") for n in names), "根目录含 demo_01_48k_mono.wav")
check(any(n.startswith("DEMO_02_44K1_STEREO") for n in names), "根目录含 demo_02_44k1_stereo.wav")
check(any(n.startswith("DEMO_03_8K_8BIT") for n in names), "根目录含 demo_03_8k_8bit.wav")

# ---------------------------------------------------------------- USB 描述符
section("USB 描述符（从 ELF 读取）")
try:
    from elftools.elf.elffile import ELFFile
except ImportError:
    print("  [SKIP] 没有 pyelftools，用 IDF 的 python 运行本脚本")
    print(f"\nPASS {ok} / FAIL {bad}")
    sys.exit(1 if bad else 0)

elf = ELFFile(open(ELF, "rb"))
symtab = elf.get_section_by_name(".symtab")
syms = {}
for s in symtab.iter_symbols():
    if s.name:
        syms[s.name] = (s["st_value"], s["st_size"])


def read_sym(name, length=None):
    addr, size = syms[name]
    for seg in elf.iter_segments():
        if seg["p_type"] != "PT_LOAD":
            continue
        va = seg["p_vaddr"]
        if va <= addr < va + seg["p_filesz"]:
            off = addr - va + seg["p_offset"]
            n = length or size
            with open(ELF, "rb") as f:
                f.seek(off)
                return f.read(n)
    raise KeyError(name)


def walk(desc):
    out = []
    i = 0
    while i + 2 <= len(desc):
        ln, tp = desc[i], desc[i + 1]
        if ln < 2:
            break
        out.append((tp, desc[i:i + ln]))
        i += ln
    return out


# --- 设备描述符
for tag, want_pid in (("desc_device_uac", 0x8000), ("desc_device_msc", 0x8001)):
    d = read_sym(tag)
    vid, pid = struct.unpack("<HH", d[8:12])
    cls = d[4]
    print(f"  {tag}: VID=0x{vid:04X} PID=0x{pid:04X} class=0x{cls:02X} len={d[0]}")
    check(d[0] == 18 and d[1] == 1, f"{tag} 长度/类型正确")
    check(vid == 0x303A, f"{tag} VID = 0x303A")
    check(pid == want_pid, f"{tag} PID = 0x{want_pid:04X}")

# --- 配置描述符
for tag in ("desc_configuration_uac", "desc_configuration_msc"):
    d = read_sym(tag)
    total, nitf = struct.unpack("<HB", d[2:5])
    print(f"  {tag}: wTotalLength={total} bNumInterfaces={nitf} 实际字节={len(d)}")
    check(total == len(d), f"{tag} wTotalLength 与实际长度一致")
    descs = walk(d)
    check(len(descs) > 1, f"{tag} 能解析出子描述符（{len(descs)} 个）")

    if tag.endswith("uac"):
        types = [t for t, _ in descs]
        check(0x0B in types, "含 IAD (0x0B)")
        itfs = [b for t, b in descs if t == 0x04]
        ac = [b for b in itfs if b[5] == 0x01 and b[6] == 0x01]
        check(len(ac) == 1, "含 1 个 Audio Control 接口（class 1 / subclass 1）")
        check(len(itfs) == 3, f"接口描述符共 3 个（AC + AS alt0 + AS alt1），实际 {len(itfs)}")
        # Class-specific AC header: bcdADC
        cs_ac = [b for t, b in descs if t == 0x24 and b[2] == 0x01 and b[0] == 9]
        bcdadc = struct.unpack("<H", cs_ac[0][3:5])[0] if cs_ac else 0
        print(f"    bcdADC = 0x{bcdadc:04X} ({'UAC2.0' if bcdadc == 0x0200 else 'UAC1.0' if bcdadc == 0x0100 else '?'})")
        check(bcdadc in (0x0100, 0x0200), "Audio Class 版本可识别")
        # Type I Format（UAC2 里固定 6 字节：len,0x24,0x02,bFormatType,bSubslotSize,bBitResolution）
        fmt = [b for t, b in descs if t == 0x24 and b[2] == 0x02 and b[0] == 6]
        check(len(fmt) == 1, "含 1 个 Type I Format 描述符")
        if fmt:
            sub, bits = fmt[0][4], fmt[0][5]
            print(f"    bSubslotSize={sub} B, bBitResolution={bits}")
            check(sub == 2, "子帧大小 = 2 字节（16bit）")
            check(bits == 16, "位深 = 16")
        # AS 通用描述符（UAC2: len=16, bNrChannels 在下标 10）
        asgen = [b for t, b in descs if t == 0x24 and b[2] == 0x01 and b[0] == 16]
        check(len(asgen) == 1, "含 1 个 AS 通用描述符")
        if asgen:
            nrch = asgen[0][10]
            bmfmt = asgen[0][6:10]
            print(f"    bNrChannels = {nrch}, bmFormats = {bmfmt.hex(' ')} (PCM=01 00 00 00)")
            check(nrch == 1, "麦克风通道数 = 1")
            check(bmfmt[0] == 0x01, "格式 = PCM")
        # 等时端点
        iso = [b for t, b in descs if t == 0x05 and (b[3] & 0x03) == 0x01]
        check(len(iso) >= 1, "含等时(isochronous)端点")
        if iso:
            mps = struct.unpack("<H", iso[0][4:6])[0]
            print(f"    等时端点 wMaxPacketSize = {mps} B/ms")
            check(mps >= 96, "端点包长 >= 96 B（48k x 2B）")
    else:
        itf = [b for t, b in descs if t == 0x04]
        check(len(itf) == 1, "MSC 只有 1 个接口")
        check(itf[0][5] == 0x08, f"MSC 接口类 = 0x08 ({itf[0][5]:#04x})")
        check(itf[0][6] == 0x06, f"MSC 子类 = 0x06 (SCSI) ({itf[0][6]:#04x})")
        eps = [b for t, b in descs if t == 0x05]
        check(len(eps) == 2, "MSC 含 2 个批量端点（IN/OUT）")
        for b in eps:
            print(f"    端点 0x{b[2]:02X} attr=0x{b[3]:02X} mps={struct.unpack('<H', b[4:6])[0]}")

print(f"\n----------------------------------------")
print(f"PASS {ok} / FAIL {bad}")
print(f"----------------------------------------")
sys.exit(1 if bad else 0)
