"""用原来 SPI Flash 里导出的素材 (SpiFlashDump\\files) 生成演示工程 demo.json 和图片。

页面:
  0  启动页: 开机动画 + 中文标题
  1  状态页: 数字/进度条/电池图标/文本, 由串口变量驱动
  2~ 故障页: 原有的故障动画 + 中文说明
"""
import json
import os
import re

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, "..", "..", "SpiFlashDump", "files")
IMG = os.path.join(HERE, "img")
WQY = os.path.join(HERE, "..", "..", "..", "..", "WenQuanWeiMiHei", "WenQuanWeiMiHei-1.ttf")  # 文泉驿微米黑, 开源字体


def frame(raw, w, h):
    v = np.frombuffer(raw, "<u2").reshape(h, w).astype(np.uint32)
    r, g, b = v >> 11, (v >> 5) & 63, v & 31
    return Image.fromarray(np.dstack([r * 255 // 31, g * 255 // 63, b * 255 // 31]).astype(np.uint8), "RGB")


def parse_script():
    text = open(os.path.join(SRC, "ADD_ELEM.SH"), "rb").read().decode("utf-8", "replace")
    items = []
    for line in text.splitlines():
        p = line.split()
        if len(p) >= 12 and p[0] == "add" and p[1] == "3":
            items.append(dict(file=int(p[9]), n=int(p[10]), ms=int(p[11]), x=int(p[4]), y=int(p[5]),
                              w=int(p[6]), h=int(p[7]), name=" ".join(p[12:])))
    return items


def save_frames(prefix, file_no, w, h, n):
    raw = open(os.path.join(SRC, "ANI%04d.BIN" % file_no), "rb").read()
    size = w * h * 2
    n = min(n, len(raw) // size)
    names = []
    for i in range(n):
        name = "%s_%02d.png" % (prefix, i)
        frame(raw[i * size:(i + 1) * size], w, h).save(os.path.join(IMG, name))
        names.append("img/" + name)
    return names


def gradient_bg(path):
    a = np.zeros((240, 320, 3), np.uint8)
    for y in range(240):
        a[y, :, 0] = 8 + y // 30
        a[y, :, 1] = 24 + y // 8
        a[y, :, 2] = 64 + y // 3
    Image.fromarray(a, "RGB").save(path)


def label(text, x, y, w, h, font, align="left", color="#FFFFFF"):
    return {"type": "label", "text": text, "x": x, "y": y, "w": w, "h": h, "font": font,
            "align": align, "color": color}


def widgets_page():
    """控件演示页: 指示灯 0x1100~02, 开关 0x1103~04, 圆弧 0x1105~06, 滚动文字 0x1110"""
    c = [label("控件演示", 0, 6, 320, 28, "f24", align="center")]
    for i, (name, on) in enumerate((("通信", "#20E040"), ("运行", "#30A0FF"), ("报警", "#FF3030"))):
        x = 24 + i * 100
        c.append({"type": "led", "vp": hex(0x1100 + i), "x": x, "y": 46, "size": 20, "color": on})
        c.append(label(name, x + 28, 48, 40, 16, "f16"))
    for i, name in enumerate(("自动模式", "加热开关")):
        x = 24 + i * 156
        c.append({"type": "switch", "vp": hex(0x1103 + i), "x": x, "y": 80, "w": 48, "h": 24})
        c.append(label(name, x + 56, 84, 72, 16, "f16"))
    for i, (name, col) in enumerate((("湿度", "#20C0F0"), ("负载", "#F0A000"))):
        x = 44 + i * 144
        vp = hex(0x1105 + i)
        c.append({"type": "arc", "vp": vp, "x": x, "y": 114, "size": 88, "thickness": 10, "color": col})
        c.append({"type": "number", "vp": vp, "x": x + 20, "y": 146, "w": 48, "h": 24, "font": "f24",
                  "align": "center", "color": "#FFFF00", "int_digits": 3})
        c.append(label(name, x + 24, 184, 40, 16, "f16", align="center", color="#C0E0FF"))
    c.append({"type": "scroll", "vp": "0x1110", "x": 0, "y": 212, "w": 320, "h": 24, "font": "f24",
              "color": "#FFFFFF", "bg": "#102040", "maxlen": 96, "speed": 2, "interval": 30})
    return {"name": "widgets", "bg": "status_bg", "controls": c}


def trend_page():
    """仪表与曲线: 仪表 0x1120, 曲线 0x1121 / 0x1122"""
    return {"name": "trend", "bg": "status_bg", "controls": [
        label("仪表与曲线", 0, 6, 320, 28, "f24", align="center"),
        {"type": "gauge", "vp": "0x1120", "x": 8, "y": 40, "size": 120, "warn": 80},
        {"type": "number", "vp": "0x1120", "x": 40, "y": 166, "w": 56, "h": 24, "font": "f24",
         "align": "center", "color": "#FFFF00", "int_digits": 3},
        label("压力 kPa", 32, 194, 72, 16, "f16", align="center", color="#C0E0FF"),
        {"type": "chart", "vp": "0x1121", "x": 140, "y": 40, "w": 172, "h": 150, "series": 2, "step": 4},
        label("温度", 152, 196, 48, 16, "f16", color="#30E060"),
        label("流量", 232, 196, 48, 16, "f16", color="#FFA020"),
    ]}


def table_page():
    """表格: 0x1200 = 高亮行, 0x1201 起 = 内容 (行用换行分隔, 列用 |)"""
    return {"name": "table", "bg": "status_bg", "controls": [
        label("设备列表", 0, 6, 320, 28, "f24", align="center"),
        {"type": "table", "vp": "0x1200", "x": 8, "y": 40, "w": 304, "h": 168, "font": "f16",
         "rows": 6, "widths": [120, 92, 92]},
        label("高亮行由变量 0x1200 指定", 8, 216, 304, 16, "f16", align="center", color="#C0E0FF"),
    ]}


def main():
    os.makedirs(IMG, exist_ok=True)
    items = {it["file"]: it for it in parse_script()}
    images = {}

    # 开机页: GB90 logo, 缩到屏宽后居中, 上下用 logo 的底色补齐
    logo = Image.open(os.path.join(HERE, "gb90-logo.png")).convert("RGB")
    canvas = Image.new("RGB", (320, 240), logo.getpixel((0, 0)))
    logo = logo.resize((320, round(logo.height * 320 / logo.width)), Image.LANCZOS)
    canvas.paste(logo, (0, (240 - logo.height) // 2))
    canvas.save(os.path.join(IMG, "boot_logo.png"))
    images["boot_logo"] = "img/boot_logo.png"

    # 状态页背景和电池图标
    gradient_bg(os.path.join(IMG, "status_bg.png"))
    images["status_bg"] = "img/status_bg.png"
    for k, no in (("bat1", 3), ("bat2", 4), ("bat3", 5)):
        it = items[no]
        images[k] = save_frames(k, no, it["w"], it["h"], 1)
        small = os.path.join(HERE, images[k][0])     # 原图 160x100, 放在状态页右下角要缩小
        Image.open(small).resize((96, 60), Image.LANCZOS).save(small)
    images["bat"] = [images["bat1"][0], images["bat2"][0], images["bat3"][0]]
    for k in ("bat1", "bat2", "bat3"):
        del images[k]

    fonts = [
        {"name": "f16", "file": WQY, "size": 16},
        {"name": "f24", "file": WQY, "size": 24},
        {"name": "f32", "file": WQY, "size": 32},
    ]

    pages = []
    pages.append({
        "name": "boot", "bg": "boot_logo",
        "controls": [
            {"type": "text", "x": 0, "y": 214, "w": 320, "h": 16, "font": "f16", "align": "center",
             "vp": "0x1030", "color": "#808080", "bg": "transparent", "maxlen": 40},
        ]})
    pages.append({
        "name": "status", "bg": "status_bg",
        "controls": [
            label("水箱状态", 0, 8, 320, 32, "f32", align="center"),
            label("水位", 12, 58, 64, 24, "f24", color="#C0E0FF"),
            {"type": "bar", "x": 80, "y": 60, "w": 150, "h": 22, "vp": "0x1000", "min": 0, "max": 100,
             "color": "#20C040", "track": "#102030", "border": "#FFFFFF"},
            {"type": "number", "x": 238, "y": 58, "w": 70, "h": 24, "font": "f24", "vp": "0x1000",
             "align": "right", "color": "#FFFF00", "int_digits": 3},
            label("电量", 12, 98, 64, 24, "f24", color="#C0E0FF"),
            {"type": "bar", "x": 80, "y": 100, "w": 150, "h": 22, "vp": "0x1001", "min": 0, "max": 100,
             "color": "#F0A000", "track": "#102030", "border": "#FFFFFF"},
            {"type": "number", "x": 238, "y": 98, "w": 70, "h": 24, "font": "f24", "vp": "0x1001",
             "align": "right", "color": "#FFFF00", "int_digits": 3},
            label("温度", 12, 138, 64, 24, "f24", color="#C0E0FF"),
            {"type": "number", "x": 80, "y": 138, "w": 120, "h": 24, "font": "f24", "vp": "0x1002",
             "align": "left", "color": "#FFFFFF", "int_digits": 3, "decimals": 1, "dtype": "int16"},
            {"type": "icon", "x": 212, "y": 128, "vp": "0x1003", "images": "bat"},
            {"type": "text", "x": 12, "y": 200, "w": 296, "h": 24, "font": "f24", "vp": "0x1010",
             "align": "center", "color": "#FFFFFF", "bg": "transparent", "maxlen": 24},
        ]})

    pages.append(widgets_page())
    pages.append(trend_page())
    pages.append(table_page())

    # 故障页: 每个原有故障动画一页
    err_pages = {}
    for no in (0, 1, 7, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 28):
        it = items.get(no)
        if not it:
            continue
        key = "err%d" % no
        images[key] = save_frames(key, no, it["w"], it["h"], it["n"])
        err_pages[no] = len(pages)
        pages.append({
            "name": key,
            "controls": [
                {"type": "text", "x": 0, "y": 6, "w": 320, "h": 32, "font": "f24", "align": "center",
                 "vp": "0x1060", "color": "#FF6060", "bg": "#000000", "maxlen": 24,
                 "sample": it["name"]},
                {"type": "anim", "vp": "0x1F01", "x": it["x"], "y": max(it["y"], 44), "images": key,
                 "interval": it["ms"]},
            ]})

    proj = {"version": 1, "gb2312": True, "default_page": 0, "charset": "，。：；！？（）、—…%℃",
            "fonts": fonts, "images": images, "pages": pages}
    with open(os.path.join(HERE, "demo.json"), "w", encoding="utf-8") as f:
        json.dump(proj, f, ensure_ascii=False, indent=1)
    json.dump({"err_pages": err_pages, "names": {str(k): v["name"] for k, v in items.items()}},
              open(os.path.join(HERE, "demo_meta.json"), "w", encoding="utf-8"), ensure_ascii=False, indent=1)
    print("pages:", len(pages), "images:", sum(len(v) if isinstance(v, list) else 1 for v in images.values()))


if __name__ == "__main__":
    main()
