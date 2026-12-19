"""把若干 .bin 按地址合成一个 Intel HEX。

  python make_hex.py 输出.hex  文件1.bin@0x08000000  文件2.bin@0x08004000 ...
"""
import sys


def rec(addr, typ, data=b""):
    b = bytes([len(data), addr >> 8 & 0xFF, addr & 0xFF, typ]) + data
    return ":" + (b + bytes([(-sum(b)) & 0xFF])).hex().upper()


def main():
    out = [sys.argv[1]]
    lines = []
    for spec in sys.argv[2:]:
        path, base = spec.rsplit("@", 1)
        base = int(base, 0)
        data = open(path, "rb").read()
        for off in range(0, len(data), 16):
            a = base + off
            if off == 0 or (a & 0xFFFF) < 16:
                lines.append(rec(0, 4, bytes([a >> 24 & 0xFF, a >> 16 & 0xFF])))
            lines.append(rec(a & 0xFFFF, 0, data[off:off + 16]))
    lines.append(rec(0, 1))
    open(out[0], "w", newline="\r\n").write("\n".join(lines) + "\n")
    print("OK", out[0], len(lines), "行")


if __name__ == "__main__":
    main()
