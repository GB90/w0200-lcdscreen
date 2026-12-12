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


def main():
    os.makedirs(IMG, exist_ok=True)
    items = {it["file"]: it for it in parse_script()}
    images = {}

    # 开机 Logo
    logo = items[31]
    images["boot"] = save_frames("boot", 31, logo["w"], logo["h"], logo["n"])

    # 状态页背景和电池图标
    gradient_bg(os.path.join(IMG, "status_bg.png"))
    images["status_bg"] = "img/status_bg.png"
    for k, no in (("bat1", 3), ("bat2", 4), ("bat3", 5)):
        it = items[no]
        images[k] = save_frames(k, no, it["w"], it["h"], 1)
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
        "name": "boot",
        "controls": [
            {"type": "anim", "vp": "0x1F00", "x": 85, "y": 60, "images": "boot", "interval": 100},
            {"type": "text", "x": 0, "y": 170, "w": 320, "h": 32, "font": "f32", "align": "center",
             "vp": "0x1020", "color": "#FFFFFF", "bg": "#000000", "maxlen": 20},
            {"type": "text", "x": 0, "y": 210, "w": 320, "h": 24, "font": "f16", "align": "center",
             "vp": "0x1030", "color": "#808080", "bg": "#000000", "maxlen": 40},
        ]})
    pages.append({
        "name": "status", "bg": "status_bg",
        "controls": [
            {"type": "text", "x": 0, "y": 8, "w": 320, "h": 32, "font": "f32", "align": "center",
             "vp": "0x1040", "color": "#FFFFFF", "maxlen": 20},
            {"type": "text", "x": 12, "y": 58, "w": 64, "h": 24, "font": "f24", "vp": "0x1050",
             "color": "#C0E0FF", "maxlen": 8},
            {"type": "bar", "x": 80, "y": 60, "w": 150, "h": 22, "vp": "0x1000", "min": 0, "max": 100,
             "color": "#20C040", "track": "#102030", "border": "#FFFFFF"},
            {"type": "number", "x": 238, "y": 58, "w": 70, "h": 24, "font": "f24", "vp": "0x1000",
             "align": "right", "color": "#FFFF00", "int_digits": 3},
            {"type": "text", "x": 12, "y": 98, "w": 64, "h": 24, "font": "f24", "vp": "0x1054",
             "color": "#C0E0FF", "maxlen": 8},
            {"type": "bar", "x": 80, "y": 100, "w": 150, "h": 22, "vp": "0x1001", "min": 0, "max": 100,
             "color": "#F0A000", "track": "#102030", "border": "#FFFFFF"},
            {"type": "number", "x": 238, "y": 98, "w": 70, "h": 24, "font": "f24", "vp": "0x1001",
             "align": "right", "color": "#FFFF00", "int_digits": 3},
            {"type": "text", "x": 12, "y": 138, "w": 64, "h": 24, "font": "f24", "vp": "0x1058",
             "color": "#C0E0FF", "maxlen": 8},
            {"type": "number", "x": 80, "y": 138, "w": 120, "h": 24, "font": "f24", "vp": "0x1002",
             "align": "left", "color": "#FFFFFF", "int_digits": 3, "decimals": 1, "dtype": "int16"},
            {"type": "icon", "x": 210, "y": 128, "vp": "0x1003", "images": "bat"},
            {"type": "text", "x": 12, "y": 200, "w": 296, "h": 24, "font": "f24", "vp": "0x1010",
             "align": "center", "color": "#FFFFFF", "bg": "#000000", "maxlen": 24},
        ]})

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
