"""生成上位机配套的"控件演示"资源包: res\\ctrl.res.bin

横屏包 ctrl.res.bin (320x240) 和竖屏包 ctrl_p.res.bin (240x320), 页序和变量地址相同。

每种控件一页。变量地址约定: 第 n 页用 0x1000 + n*0x100 起的地址 (上位机 main.cpp 里同样的约定)。
图片表的第 0 项是开机画面, 第 1 项是自定义图片页背景, 上位机下载图片时就替换这两项。

  python make_resources.py
"""
import json
import math
import os
import sys

from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "tools"))
import pack  # noqa: E402

RES = os.path.join(HERE, "res")
WQY = os.path.join(HERE, "..", "..", "..", "..", "WenQuanWeiMiHei", "WenQuanWeiMiHei-1.ttf")


def save(im, name):
    im.save(os.path.join(RES, name))
    return name


W, H = 320, 240             # 当前生成的画面尺寸, main() 里切换


def boot_image():
    logo = Image.open(os.path.join(HERE, "..", "demo", "gb90-logo.png")).convert("RGB")
    canvas = Image.new("RGB", (W, H), logo.getpixel((0, 0)))
    logo = logo.resize((W, round(logo.height * W / logo.width)), Image.LANCZOS)
    canvas.paste(logo, (0, (H - logo.height) // 2))
    return canvas


def gradient():
    im = Image.new("RGB", (W, H))
    d = ImageDraw.Draw(im)
    for y in range(H):
        d.line([(0, y), (W, y)], fill=(8 + y // 30, 24 + y // 9, 56 + y // 4))
    return im


def custom_placeholder():
    im = gradient()
    d = ImageDraw.Draw(im)
    d.rectangle([12, 20, W - 13, H - 21], outline=(120, 160, 220), width=2)
    f = ImageFont.truetype(WQY, 24 if W >= 320 else 18)
    for text, y in (("自定义图片页", H // 2 - 40), ("在上位机里点“下载图片”", H // 2 + 10)):
        w = d.textsize(text, font=f)[0]
        d.text(((W - w) // 2, y), text, font=f, fill=(230, 240, 255))
    return im


def icons():
    """三个状态图标: 正常 / 警告 / 故障"""
    out = []
    f = ImageFont.truetype(WQY, 40)
    for i, (col, ch) in enumerate((((40, 180, 80), "✓"), ((230, 160, 20), "!"), ((220, 50, 50), "×"))):
        big = Image.new("RGB", (192, 192), (16, 36, 66))
        d = ImageDraw.Draw(big)
        d.ellipse([8, 8, 183, 183], fill=col)
        if i == 0:
            d.line([(48, 100), (84, 136), (148, 62)], fill=(255, 255, 255), width=20)
        elif i == 1:
            d.rectangle([86, 44, 106, 120], fill=(255, 255, 255))
            d.ellipse([84, 134, 108, 158], fill=(255, 255, 255))
        else:
            d.line([(56, 56), (136, 136)], fill=(255, 255, 255), width=22)
            d.line([(136, 56), (56, 136)], fill=(255, 255, 255), width=22)
        out.append(save(big.resize((64, 64), Image.LANCZOS), "icon%d.png" % i))
    del f
    return out


def spinner():
    """12 帧转圈动画"""
    out = []
    for k in range(12):
        big = Image.new("RGB", (240, 240), (16, 36, 66))
        d = ImageDraw.Draw(big)
        for i in range(12):
            a = i * math.pi / 6
            level = 255 - ((k - i) % 12) * 18
            x, y = 120 + 85 * math.sin(a), 120 - 85 * math.cos(a)
            d.ellipse([x - 20, y - 20, x + 20, y + 20], fill=(level // 4, level * 3 // 4, level))
        out.append(save(big.resize((80, 80), Image.LANCZOS), "spin%02d.png" % k))
    return out


def picture():
    """图片控件用的插图: 一个简单的风景"""
    big = Image.new("RGB", (480, 300), (90, 160, 230))
    d = ImageDraw.Draw(big)
    d.ellipse([340, 30, 420, 110], fill=(255, 220, 80))
    d.polygon([(0, 260), (140, 90), (290, 260)], fill=(60, 110, 90))
    d.polygon([(150, 260), (320, 120), (480, 260)], fill=(40, 90, 80))
    d.rectangle([0, 250, 480, 300], fill=(30, 130, 70))
    return big.resize((240, 150), Image.LANCZOS)


def alpha_icons():
    """带透明度的圆形图标 (PNG alpha), 直接叠在渐变背景上"""
    out = []
    for i, col in enumerate(((40, 190, 90), (235, 165, 20), (225, 55, 55))):
        big = Image.new("RGBA", (256, 256), (0, 0, 0, 0))
        d = ImageDraw.Draw(big)
        d.ellipse([8, 8, 247, 247], fill=col + (255,))
        d.ellipse([48, 30, 208, 130], fill=(255, 255, 255, 70))     # 半透明高光
        if i == 0:
            d.line([(64, 134), (112, 182), (196, 84)], fill=(255, 255, 255, 255), width=28)
        elif i == 1:
            d.rectangle([114, 58, 142, 160], fill=(255, 255, 255, 255))
            d.ellipse([111, 178, 145, 212], fill=(255, 255, 255, 255))
        else:
            d.line([(76, 76), (180, 180)], fill=(255, 255, 255, 255), width=30)
            d.line([(180, 76), (76, 180)], fill=(255, 255, 255, 255), width=30)
        out.append(save(big.resize((64, 64), Image.LANCZOS), "aicon%d.png" % i))
    return out


def jpeg_picture():
    im = Image.new("RGB", (200, 120))
    d = ImageDraw.Draw(im)
    for x in range(200):
        for y in range(120):
            im.putpixel((x, y), (40 + x, 60 + y, 220 - x // 2 - y // 2))
    for k, col in enumerate(((255, 220, 80), (250, 130, 90), (120, 230, 200))):
        d.ellipse([20 + 56 * k, 30 + 10 * k, 80 + 56 * k, 90 + 10 * k], fill=col)
    im.save(os.path.join(RES, "photo.jpg"), "JPEG", quality=85)
    return "photo.jpg"


def more_pages():
    """第 17 页起: 绘图、二维码、弹窗、动态属性、图片格式、文字编码; 最后是弹窗页。横竖屏通用"""
    v = lambda p, i=0: 0x1000 + p * 0x100 + i
    tall = H > W
    pages = [page(17, "绘图", "主机发画线画框指令", [
        C("graph", v(17, 0), 8, 36, W - 16, H - 60, words=1024),
    ])]

    q = 160 if not tall else 200
    pages.append(page(18, "二维码", "内容由主机写入", [
        C("qr", v(18, 0), (W - q) // 2, 38, size=q, maxlen=100),
        C("text", v(18, 0), 8, 38 + q + 4, W - 16, 16, font="f16", align="center", maxlen=100),
    ]))

    pages.append(page(19, "弹窗", "每 6 秒弹出一次, 3 秒后自动关", [
        T("后台数据照常刷新", 0, H // 2 - 50, W, 24, "f24", "center"),
        C("number", v(19, 0), 0, H // 2 - 10, W, 24, font="f24", align="center", color="#FFFF40"),
        C("bar", v(19, 1), 20, H - 56, W - 40, 16, min=0, max=100, color="#30A0FF", border="#FFFFFF"),
    ]))

    pages.append(page(20, "动态属性", "改描述指针: 移动 变色 隐藏", [
        C("number", v(20, 0x40), 20, 50, 100, 24, font="f24", color="#FFFF40", sp=v(20, 0x00)),
        C("text", v(20, 0x42), 20, 100, 150, 24, font="f24", color="#FFFFFF", maxlen=20, sp=v(20, 0x10)),
        C("rect", v(20, 0x60), 20, 150, 40, 40, sp=v(20, 0x20)),
    ]))

    x0 = (W - 3 * 64 - 2 * 20) // 2
    pages.append(page(21, "透明图标与 JPEG", "PNG 透明 / JPEG 原样存放", [
        C("icon", v(21, 0), x0, 40, images="aicons"), C("icon", v(21, 1), x0 + 84, 40, images="aicons"),
        C("icon", v(21, 2), x0 + 168, 40, images="aicons"),
        C("image", 0, (W - 200) // 2, 110 if not tall else 140, image="photo"),
    ]))

    pages.append(page(22, "文字编码", "GBK / UNICODE / UTF-8", [
        C("text", v(22, 0), 0, 60, W, 24, font="f24", color="#60E0A0", align="center", maxlen=32),
        C("text", v(22, 0x20), 0, 110, W, 24, font="f24", align="center", maxlen=64),
        C("text", v(22, 0x60), 0, 160, W, 16, font="f16", color="#FFD040", align="center", maxlen=64),
    ]))

    bx, by = (W - 220) // 2, (H - 110) // 2
    pages.append({"name": "popup", "popup": True, "controls": [
        C("panel", 0, bx, by, 220, 110, color="#203050", border="#FFD040", thickness=3),
        C("text", v(23, 0), bx + 10, by + 16, 200, 24, font="f24", color="#FFD040", align="center", maxlen=32),
        C("text", v(23, 0x20), bx + 10, by + 62, 200, 24, font="f24", align="center", maxlen=32),
    ]})
    return pages


def T(text, x, y, w, h, font="f16", align="left", color="#FFFFFF", **kw):
    return dict(type="label", text=text, x=x, y=y, w=w, h=h, font=font, align=align, color=color, **kw)


def C(kind, vp, x, y, w=0, h=0, **kw):
    return dict(type=kind, vp=vp, x=x, y=y, w=w, h=h, **kw)


def page(n, title, note, controls):
    head = [T("%d. %s" % (n, title), 0, 4, W, 28, "f24", "center")]
    foot = [T(note, 0, H - 20, W, 16, "f16", "center", "#80B0E0")]
    return {"name": "p%d" % n, "bg": "back", "controls": head + controls + foot}


def build_pages():
    v = lambda p, i=0: 0x1000 + p * 0x100 + i
    pages = [{"name": "home", "bg": "boot", "controls": [T("控件演示", 0, 212, 320, 24, "f24", "center", "#A0A8B8")]}]

    pages.append(page(1, "文本", "主机写 GBK 字符串", [
        C("text", v(1, 0), 16, 48, 288, 24, font="f24", maxlen=32),
        C("text", v(1, 32), 16, 88, 288, 24, font="f24", color="#FFD040", align="center", maxlen=32),
        C("text", v(1, 64), 16, 128, 288, 24, font="f24", color="#60E0A0", align="right", maxlen=32),
        C("text", v(1, 96), 16, 172, 288, 24, font="f16", bg="#203860", align="center", maxlen=40),
    ]))
    pages.append(page(2, "数字", "整数 / 小数 / 补零 / 32 位", [
        T("整数", 24, 48, 80, 24, "f24"), C("number", v(2, 0), 130, 48, 160, 24, font="f24", align="right", color="#FFFF40"),
        T("一位小数", 24, 84, 100, 24, "f24"),
        C("number", v(2, 1), 130, 84, 160, 24, font="f24", align="right", color="#FFFF40", decimals=1),
        T("补零", 24, 120, 80, 24, "f24"),
        C("number", v(2, 2), 130, 120, 160, 24, font="f24", align="right", color="#FFFF40", int_digits=5, zero_pad=True, dtype="uint16"),
        T("32 位", 24, 156, 80, 24, "f24"),
        C("number", v(2, 4), 130, 156, 160, 24, font="f24", align="right", color="#FFFF40", dtype="uint32"),
    ]))
    pages.append(page(3, "图标", "变量值选择显示第几个图标", [
        C("icon", v(3, 0), 48, 70, images="icons"), C("icon", v(3, 1), 128, 70, images="icons"),
        C("icon", v(3, 2), 208, 70, images="icons"),
        T("正常 / 警告 / 故障", 0, 160, 320, 16, "f16", "center"),
    ]))
    pages.append(page(4, "进度条", "横向和纵向, 带边框", [
        C("bar", v(4, 0), 20, 54, 210, 22, min=0, max=100, color="#20C040", border="#FFFFFF"),
        C("number", v(4, 0), 20, 84, 210, 16, font="f16", align="center"),
        C("bar", v(4, 1), 20, 120, 210, 22, min=0, max=100, color="#F0A000", border="#FFFFFF"),
        C("number", v(4, 1), 20, 150, 210, 16, font="f16", align="center"),
        C("bar", v(4, 2), 260, 48, 30, 150, min=0, max=100, color="#30A0FF", border="#FFFFFF", dir="up"),
    ]))
    pages.append(page(5, "动画", "变量非 0 播放, 0 停止", [
        C("anim", v(5, 0), 60, 70, images="spin", interval=80),
        C("anim", v(5, 1), 180, 70, images="spin", interval=160),
        T("快", 60, 164, 80, 16, "f16", "center"), T("慢", 180, 164, 80, 16, "f16", "center"),
    ]))
    pages.append(page(6, "矩形色块", "变量值是 RGB565 颜色", [
        C("rect", v(6, i), 20 + (i % 3) * 100, 52 + (i // 3) * 80, 80, 64) for i in range(6)
    ]))
    pages.append(page(7, "图片", "固定图片, 写在资源包里", [C("image", 0, 40, 50, image="picture")]))
    pages.append(page(8, "静态文本", "不用主机控制", [
        T("左对齐 16 号", 16, 46, 288, 16), T("居中 16 号", 16, 70, 288, 16, "f16", "center", "#FFD040"),
        T("右对齐 16 号", 16, 94, 288, 16, "f16", "right", "#60E0A0"),
        T("24 号字：远程测控终端", 16, 126, 288, 24, "f24", "center"),
        T("带底色的文字 ABC 123", 40, 168, 240, 24, "f24", "center", "#FFFFFF", bg="#C04040"),
    ]))
    led = []
    for i, (name, col) in enumerate((("通信", "#20E040"), ("运行", "#30A0FF"), ("报警", "#FF3030"))):
        led += [C("led", v(9, i), 40 + i * 100, 70, size=40, color=col), T(name, 30 + i * 100, 120, 60, 24, "f24", "center")]
    pages.append(page(9, "指示灯", "0 灭  1 亮  2 闪烁", led))
    sw = []
    for i, name in enumerate(("水泵", "风机", "加热", "照明")):
        sw += [T(name, 50, 50 + i * 40, 80, 24, "f24"), C("switch", v(10, i), 200, 48 + i * 40, 56, 28)]
    pages.append(page(10, "开关状态", "0 关  非 0 开", sw))
    arc = []
    for i, (name, col) in enumerate((("湿度", "#20C0F0"), ("负载", "#F0A000"))):
        x = 40 + i * 140
        arc += [C("arc", v(11, i), x, 50, size=100, thickness=12, color=col),
                C("number", v(11, i), x + 26, 88, 48, 24, font="f24", align="center", color="#FFFF40"),
                T(name, x + 26, 130, 48, 16, "f16", "center")]
    pages.append(page(11, "圆弧进度", "中间可以叠数字", arc))
    pages.append(page(12, "滚动文字", "长文字自动横向滚动", [
        C("scroll", v(12, 0), 0, 70, 320, 24, font="f24", bg="#203860", maxlen=96, speed=2, interval=30),
        C("scroll", v(12, 64), 20, 130, 280, 24, font="f24", color="#FFD040", maxlen=96, speed=3, interval=40),
    ]))
    pages.append(page(13, "指针仪表", "超过告警值的刻度变红", [
        C("gauge", v(13, 0), 24, 44, size=128, warn=80),
        C("gauge", v(13, 1), 176, 56, size=112, warn=60, color="#40D0FF"),
        C("number", v(13, 0), 60, 176, 56, 24, font="f24", align="center", color="#FFFF40"),
        C("number", v(13, 1), 204, 176, 56, 24, font="f24", align="center", color="#FFFF40"),
    ]))
    pages.append(page(14, "实时曲线", "每写一次变量加一个点", [
        C("chart", v(14, 0), 8, 40, 304, 150, series=2, step=4),
        T("温度", 60, 198, 60, 16, "f16", color="#30E060"), T("流量", 200, 198, 60, 16, "f16", color="#FFA020"),
    ]))
    pages.append(page(15, "表格", "高亮行由变量指定", [
        C("table", v(15, 0), 8, 40, 304, 168, font="f16", rows=6, widths=[120, 92, 92]),
    ]))
    pages.append({"name": "custom", "bg": "custom", "controls": []})
    return pages + more_pages()


def build_pages_portrait():
    """竖屏 240x320 的排版; 页序、控件种类和变量地址与横屏一致"""
    v = lambda p, i=0: 0x1000 + p * 0x100 + i
    pages = [{"name": "home", "bg": "boot", "controls": [T("控件演示", 0, 284, 240, 24, "f24", "center", "#A0A8B8")]}]
    pages.append(page(1, "文本", "主机写 GBK 字符串", [
        C("text", v(1, 0), 8, 52, 224, 24, font="f24", maxlen=32),
        C("text", v(1, 32), 8, 100, 224, 24, font="f24", color="#FFD040", align="center", maxlen=32),
        C("text", v(1, 64), 8, 148, 224, 24, font="f24", color="#60E0A0", align="right", maxlen=32),
        C("text", v(1, 96), 8, 200, 224, 24, font="f16", bg="#203860", align="center", maxlen=40),
    ]))
    num = []
    for name, off, y, kw in (("整数", 0, 60, {}), ("一位小数", 1, 110, {"decimals": 1}),
                             ("补零", 2, 160, {"int_digits": 5, "zero_pad": True, "dtype": "uint16"}),
                             ("32 位", 4, 210, {"dtype": "uint32"})):
        num += [T(name, 12, y, 100, 24, "f24"),
                C("number", v(2, off), 112, y, 116, 24, font="f24", align="right", color="#FFFF40", **kw)]
    pages.append(page(2, "数字", "整数 / 小数 / 补零 / 32 位", num))
    pages.append(page(3, "图标", "变量值选择第几个图标", [
        C("icon", v(3, 0), 16, 110, images="icons"), C("icon", v(3, 1), 88, 110, images="icons"),
        C("icon", v(3, 2), 160, 110, images="icons"), T("正常 / 警告 / 故障", 0, 200, 240, 16, "f16", "center"),
    ]))
    pages.append(page(4, "进度条", "横向和纵向, 带边框", [
        C("bar", v(4, 0), 12, 70, 150, 24, min=0, max=100, color="#20C040", border="#FFFFFF"),
        C("number", v(4, 0), 12, 102, 150, 16, font="f16", align="center"),
        C("bar", v(4, 1), 12, 160, 150, 24, min=0, max=100, color="#F0A000", border="#FFFFFF"),
        C("number", v(4, 1), 12, 192, 150, 16, font="f16", align="center"),
        C("bar", v(4, 2), 192, 50, 32, 230, min=0, max=100, color="#30A0FF", border="#FFFFFF", dir="up"),
    ]))
    pages.append(page(5, "动画", "非 0 播放, 0 停止", [
        C("anim", v(5, 0), 28, 110, images="spin", interval=80),
        C("anim", v(5, 1), 132, 110, images="spin", interval=160),
        T("快", 28, 204, 80, 16, "f16", "center"), T("慢", 132, 204, 80, 16, "f16", "center"),
    ]))
    pages.append(page(6, "矩形色块", "变量值是 RGB565", [
        C("rect", v(6, i), 20 + (i % 2) * 110, 48 + (i // 2) * 80, 90, 64) for i in range(6)
    ]))
    pages.append(page(7, "图片", "固定图片", [C("image", 0, 0, 90, image="picture")]))
    pages.append(page(8, "静态文本", "不用主机控制", [
        T("左对齐 16 号", 8, 56, 224, 16), T("居中 16 号", 8, 88, 224, 16, "f16", "center", "#FFD040"),
        T("右对齐 16 号", 8, 120, 224, 16, "f16", "right", "#60E0A0"),
        T("远程测控终端", 8, 168, 224, 24, "f24", "center"),
        T("带底色 ABC 123", 16, 220, 208, 24, "f24", "center", "#FFFFFF", bg="#C04040"),
    ]))
    led = []
    for i, (name, col) in enumerate((("通信", "#20E040"), ("运行", "#30A0FF"), ("报警", "#FF3030"))):
        led += [C("led", v(9, i), 60, 60 + i * 72, size=40, color=col), T(name, 128, 68 + i * 72, 60, 24, "f24")]
    pages.append(page(9, "指示灯", "0 灭  1 亮  2 闪烁", led))
    sw = []
    for i, name in enumerate(("水泵", "风机", "加热", "照明")):
        sw += [T(name, 36, 68 + i * 54, 80, 24, "f24"), C("switch", v(10, i), 148, 66 + i * 54, 56, 28)]
    pages.append(page(10, "开关状态", "0 关  非 0 开", sw))
    arc = []
    for i, (name, col) in enumerate((("湿度", "#20C0F0"), ("负载", "#F0A000"))):
        y = 44 + i * 124
        arc += [C("arc", v(11, i), 70, y, size=100, thickness=12, color=col),
                C("number", v(11, i), 96, y + 30, 48, 24, font="f24", align="center", color="#FFFF40"),
                T(name, 96, y + 72, 48, 16, "f16", "center")]
    pages.append(page(11, "圆弧进度", "中间可以叠数字", arc))
    pages.append(page(12, "滚动文字", "长文字自动滚动", [
        C("scroll", v(12, 0), 0, 100, 240, 24, font="f24", bg="#203860", maxlen=96, speed=2, interval=30),
        C("scroll", v(12, 64), 8, 180, 224, 24, font="f24", color="#FFD040", maxlen=96, speed=3, interval=40),
    ]))
    pages.append(page(13, "指针仪表", "超过告警值变红", [
        C("gauge", v(13, 0), 12, 40, size=120, warn=80),
        C("gauge", v(13, 1), 12, 170, size=120, warn=60, color="#40D0FF"),
        C("number", v(13, 0), 156, 88, 64, 24, font="f24", align="center", color="#FFFF40"),
        C("number", v(13, 1), 156, 218, 64, 24, font="f24", align="center", color="#FFFF40"),
    ]))
    pages.append(page(14, "实时曲线", "写一次加一个点", [
        C("chart", v(14, 0), 8, 40, 224, 228, series=2, step=4),
        T("温度", 40, 276, 60, 16, "f16", color="#30E060"), T("流量", 150, 276, 60, 16, "f16", color="#FFA020"),
    ]))
    pages.append(page(15, "表格", "高亮行由变量指定", [
        C("table", v(15, 0), 4, 60, 232, 180, font="f16", rows=6, widths=[96, 68, 68]),
    ]))
    pages.append({"name": "custom", "bg": "custom", "controls": []})
    return pages + more_pages()


def build(portrait):
    global W, H
    W, H = (240, 320) if portrait else (320, 240)
    sfx = "_p" if portrait else ""
    # 顺序不能变: boot 是图片 0, custom 是图片 1
    images = {"boot": save(boot_image(), "boot%s.png" % sfx), "custom": save(custom_placeholder(), "custom%s.png" % sfx)}
    images["back"] = save(gradient(), "back%s.png" % sfx)
    images["icons"] = icons()
    images["spin"] = spinner()
    images["picture"] = save(picture(), "picture.png")
    images["aicons"] = alpha_icons()
    images["photo"] = jpeg_picture()
    proj = {"version": 100, "gb2312": True, "default_page": 0, "charset": "，。：；！？（）“”、—…%℃✓×",
            "orientation": "portrait" if portrait else "landscape",
            "fonts": [{"name": "f16", "file": WQY, "size": 16, "gb2312": 2}, {"name": "f24", "file": WQY, "size": 24}],
            "images": images, "pages": build_pages_portrait() if portrait else build_pages()}
    data, st = pack.build(proj, RES)
    name = "ctrl%s.res.bin" % sfx
    with open(os.path.join(RES, name), "wb") as f:
        f.write(data)
    print("res\\%s: %d 字节, %d 页, %d 控件, %d 图片" % (name, st["total"], st["pages"], st["ctrls"], st["images"]))


def main():
    os.makedirs(RES, exist_ok=True)
    build(False)
    build(True)


if __name__ == "__main__":
    main()
