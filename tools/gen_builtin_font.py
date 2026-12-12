"""生成固件里的内置 8x16 英文字体 (firmware\\font8x16.h), 只在错误提示时使用。"""
import os

from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "firmware", "font8x16.h")


def main():
    font = ImageFont.truetype(r"C:\Windows\Fonts\consola.ttf", 15)
    rows = []
    for c in range(0x20, 0x7F):
        im = Image.new("1", (8, 16), 0)
        ImageDraw.Draw(im).text((0, -1), chr(c), font=font, fill=1)
        data = [sum((im.getpixel((x, y)) != 0) << (7 - x) for x in range(8)) for y in range(16)]
        rows.append("    {" + ",".join("0x%02X" % b for b in data) + "}, /* %r */" % chr(c))
    with open(OUT, "w", encoding="utf-8") as f:
        f.write("/* 由 tools\\gen_builtin_font.py 生成, 请勿手改 */\n")
        f.write("#include <stdint.h>\nstatic const uint8_t font8x16[95][16] = {\n")
        f.write("\n".join(rows) + "\n};\n")
    print("OK", OUT)


if __name__ == "__main__":
    main()
