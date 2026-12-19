"""生成默认资源包 default.res.bin: 只有一页, 开机显示 GB90 电子的 logo (横屏 320x240)。

  python make_default.py            (在 demo\\default 目录运行)
"""
import json
import os
import sys

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools"))
import pack  # noqa: E402

W, H = 320, 240


def main():
    logo = Image.open(os.path.join(HERE, "..", "gb90-logo.png")).convert("RGB")
    canvas = Image.new("RGB", (W, H), logo.getpixel((0, 0)))
    logo = logo.resize((W, round(logo.height * W / logo.width)), Image.LANCZOS)
    canvas.paste(logo, (0, (H - logo.height) // 2))
    canvas.save(os.path.join(HERE, "logo.png"))
    proj = {"version": 100, "default_page": 0, "images": {"logo": "logo.png"},
            "pages": [{"name": "logo", "bg": "logo", "controls": []}]}
    data, st = pack.build(proj, HERE)
    out = os.path.join(HERE, "default.res.bin")
    open(out, "wb").write(data)
    print("default.res.bin: %d 字节" % st["total"])


if __name__ == "__main__":
    main()
