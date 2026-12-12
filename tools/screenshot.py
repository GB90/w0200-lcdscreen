"""把屏上正在显示的画面读回来存成 PNG (用 0x90 07 读屏命令)。

用法: python screenshot.py COM14 输出.png [页号]
"""
import struct
import sys

from PIL import Image

from dwscreen import Screen, SerialTransport


def capture(s):
    w, h = (240, 320) if s.read_words(0x0E04)[0] & 1 else (320, 240)
    im = Image.new("RGB", (w, h))
    px = im.load()
    for y in range(h):
        for x in range(0, w, 100):
            n = min(100, w - x)
            r = s.request(b"\x90\x07" + struct.pack(">HHB", x, y, n))
            if r[2] != 0:
                raise RuntimeError("读屏失败 %d" % r[2])
            for i, (c,) in enumerate(struct.iter_unpack(">H", r[3:3 + 2 * n])):
                px[x + i, y] = ((c >> 8) & 0xF8, (c >> 3) & 0xFC, (c << 3) & 0xF8)
    return im


def main():
    s = Screen(SerialTransport(sys.argv[1], 115200))
    if len(sys.argv) > 3:
        s.set_page(int(sys.argv[3]))
    capture(s).save(sys.argv[2])


if __name__ == "__main__":
    main()
