"""生成固件里的内置 16x16 汉字 (firmware\\cn16.h), 只在错误提示时使用。

改提示文字后, 把用到的字加进 CHARS 再运行本脚本。
"""
import os

from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "firmware", "cn16.h")
FONT = os.path.join(HERE, "..", "..", "..", "..", "WenQuanWeiMiHei", "WenQuanWeiMiHei-1.ttf")
CHARS = "未找到资源文件请用一键烧录软件检测查硬异常"


def main():
    font = ImageFont.truetype(FONT, 16)
    chars = sorted(set(CHARS))
    rows = []
    for ch in chars:
        im = Image.new("1", (16, 16), 0)
        d = ImageDraw.Draw(im)
        d.fontmode = "1"
        d.text((0, 0), ch, font=font, fill=1)
        data = im.tobytes()
        rows.append("    { 0x%04X, {%s} }, /* %s */" % (ord(ch), ",".join("0x%02X" % b for b in data), ch))
    with open(OUT, "w", encoding="utf-8") as f:
        f.write("/* 由 tools\\gen_builtin_cn.py 生成, 请勿手改 (字体: 文泉驿微米黑) */\n")
        f.write("#include <stdint.h>\n#define CN16_N %d\n" % len(chars))
        f.write("static const struct { uint16_t u; uint8_t d[32]; } cn16[CN16_N] = {\n")
        f.write("\n".join(rows) + "\n};\n")
    print("OK", OUT, len(chars), "字")


if __name__ == "__main__":
    main()
