"""生成快速入门用的背景图 bg.png (320x240)"""
from PIL import Image, ImageDraw

im = Image.new("RGB", (320, 240))
d = ImageDraw.Draw(im)
for y in range(240):
    d.line([(0, y), (320, y)], fill=(8, 24 + y // 9, 56 + y // 4))
im.save("bg.png")
