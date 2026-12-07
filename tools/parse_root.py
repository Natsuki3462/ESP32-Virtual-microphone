import struct
import sys

if len(sys.argv) < 2:
    print("用法: python tools/parse_root.py <根目录区快照文件>")
    print("     快照怎么来：esptool.py read_flash 0x300000 0x4000 root.bin 之后")
    print("     取其中的根目录区即可，或直接把整个 storage 分区镜像喂进来。")
    sys.exit(2)

path = sys.argv[1]
raw = open(path, "rb").read()
print("文件: %s" % path)
print("根目录区 %d 字节，共 %d 个目录项槽\n" % (len(raw), len(raw) // 32))

lfn = {}
n = 0
bad = 0
for i in range(len(raw) // 32):
    e = raw[i * 32:(i + 1) * 32]
    if e[0] == 0x00:
        print("-- 空槽从 [%d] 开始 --" % i)
        break
    if e[0] == 0xE5:
        lfn.clear()
        continue
    attr = e[11]
    if attr == 0x0F:
        seq = e[0] & 0x1F
        chars = e[1:11] + e[14:26] + e[28:32]
        s = chars.decode("utf-16-le", "ignore").split("\x00")[0]
        lfn[seq] = s
        continue
    name = "".join(lfn[k] for k in sorted(lfn)) if lfn else None
    if not name:
        base = e[0:8].decode("gbk", "replace").strip()
        ext = e[8:11].decode("gbk", "replace").strip()
        name = base + ("." + ext if ext else "")
    size = struct.unpack_from("<I", e, 28)[0]
    clus = struct.unpack_from("<H", e, 26)[0]
    typ = "目录" if attr & 0x10 else ("卷标" if attr & 0x08 else "文件")
    flag = ""
    if typ == "文件" and size == 0:
        flag = "   <-- 0 字节！"
        bad += 1
    print("[%3d] %-36s %s  首簇=%-6d size=%-9d%s" % (i, name, typ, clus, size, flag))
    lfn.clear()
    n += 1

print("\n共 %d 个有效条目，其中 0 字节文件 %d 个" % (n, bad))
