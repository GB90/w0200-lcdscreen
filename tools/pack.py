"""资源打包工具: 工程描述 (JSON) -> res.bin (可通过串口升级到屏里)

用法:  python pack.py 工程.json [-o res.bin]

工程描述见 docs\\resource_format.md 和 demo\\demo.json。
"""
import argparse
import io
import json
import os
import struct
import sys
import zlib

from PIL import Image, ImageDraw, ImageFont

SECTOR = 0x1000
RES_MAX = 0x3FF000
MAX_GLYPHS = 24000


def rgb565(r, g, b):
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)


def color(s):
    """'#RRGGBB' 或整数 -> RGB565; 'transparent' -> 0xFFFF"""
    if isinstance(s, int):
        return s
    if s == "transparent":
        return 0xFFFF
    s = s.lstrip("#")
    return rgb565(int(s[0:2], 16), int(s[2:4], 16), int(s[4:6], 16))


def num(v):
    return int(v, 0) if isinstance(v, str) else int(v)


# ---------------------------------------------------------------- 图片

def encode_image(path):
    """返回 (宽, 高, 格式, 数据)。

    格式: 0=原始, 1=行程编码 (取较小者), 2=带透明度 (有透明像素的 PNG/GIF), 3=JPEG 原样存放
    """
    if path.lower().endswith((".jpg", ".jpeg")):
        return encode_jpeg(path)
    im = Image.open(path)
    if im.mode in ("RGBA", "LA", "P"):
        im = im.convert("RGBA")
        if im.getchannel("A").getextrema()[0] < 255:
            w, h = im.size
            data = bytearray()
            for r, g, b, a in im.getdata():
                data += struct.pack("<HB", rgb565(r, g, b), a)
            return w, h, 2, bytes(data)
    im = im.convert("RGB")
    w, h = im.size
    px = list(im.getdata())
    rows = [[rgb565(*px[y * w + x]) for x in range(w)] for y in range(h)]

    raw = b"".join(struct.pack("<%dH" % w, *r) for r in rows)
    rle_rows = [encode_row(r) for r in rows]
    table = bytearray()
    off = 4 * h
    for r in rle_rows:
        table += struct.pack("<I", off)
        off += len(r)
    rle = bytes(table) + b"".join(rle_rows)
    if len(rle) < len(raw):
        return w, h, 1, rle
    return w, h, 0, raw


def encode_jpeg(path):
    """屏上只能解基线 JPEG (灰度或 YCbCr), 其他的重新编码"""
    im = Image.open(path)
    w, h = im.size
    if im.format == "JPEG" and im.mode in ("RGB", "L") and not im.info.get("progressive"):
        with open(path, "rb") as f:
            return w, h, 3, f.read()
    out = io.BytesIO()
    im.convert("RGB").save(out, "JPEG", quality=90, progressive=False)
    return w, h, 3, out.getvalue()


def encode_row(row):
    out = bytearray()
    lit = []
    i, n = 0, len(row)

    def flush():
        while lit:
            part = lit[:128]
            del lit[:128]
            out.append(len(part) - 1)
            out.extend(struct.pack("<%dH" % len(part), *part))

    while i < n:
        j = i
        while j + 1 < n and row[j + 1] == row[i] and j - i < 127:
            j += 1
        run = j - i + 1
        if run >= 2:
            flush()
            out.append(0x80 | (run - 1))
            out.extend(struct.pack("<H", row[i]))
            i = j + 1
        else:
            lit.append(row[i])
            i += 1
    flush()
    return bytes(out)


# ---------------------------------------------------------------- 字体

def gb2312_chars(level=1):
    """level 1: 一级汉字 3755 个; 2: 两级汉字和全角符号; "gbk": 整个 GBK"""
    chars = []
    if level == "gbk":
        his, los = range(0x81, 0xFF), range(0x40, 0xFF)
    elif level == 2:
        his, los = list(range(0xA1, 0xAA)) + list(range(0xB0, 0xF8)), range(0xA1, 0xFF)
    else:
        his, los = range(0xB0, 0xD8), range(0xA1, 0xFF)
    for hi in his:
        for lo in los:
            try:
                chars.append(bytes([hi, lo]).decode("gbk"))
            except UnicodeDecodeError:
                pass
    return chars


# 有些字体没有这些符号, 用两个字符拼出来
FALLBACK = {"\u2103": "\u00b0C", "\u2109": "\u00b0F"}


def render_glyph(font, ch, size, half, dx, dy):
    """渲染成 size x size 的 1 位图。ASCII 只用左半边, 太宽的字母挤窄而不是裁掉"""
    cell = size // 2 if half else size
    wide = Image.new("1", (size * 3, size), 0)
    d = ImageDraw.Draw(wide)
    d.fontmode = "1"
    d.text((dx, dy), ch, font=font, fill=1)
    box = wide.getbbox()
    if box is None and ch in FALLBACK:
        d.text((dx, dy), FALLBACK[ch], font=font, fill=1)
        box = wide.getbbox()
    im = Image.new("1", (size, size), 0)
    if box is None or box[2] <= cell:
        im.paste(wide.crop((0, 0, size, size)), (0, 0))
    elif box[2] - box[0] < cell:            # 放得下, 只是偏右
        im.paste(wide.crop((box[0], 0, box[2], size)), (cell - (box[2] - box[0]), 0))
    else:                                   # 挤窄, 右边留 1 点字距
        part = wide.crop((box[0], 0, box[2], size)).convert("L")
        part = part.resize((max(cell - 1, 1), size), Image.BOX)
        im.paste(part.point(lambda v: 255 if v >= 96 else 0).convert("1"), (0, 0))
    return im


def build_font(spec, extra_chars, use_gb2312):
    size = spec["size"]
    font = ImageFont.truetype(spec["file"], size, index=spec.get("index", 0))
    chars = {chr(c) for c in range(0x20, 0x7F)}
    chars.update(c for c in extra_chars if ord(c) >= 0x80 or c.isprintable())
    if use_gb2312:
        chars.update(gb2312_chars(use_gb2312 if use_gb2312 in (2, "gbk") else 1))
    glyphs = {}
    for ch in chars:
        try:
            code = ord(ch) if ord(ch) < 0x80 else int.from_bytes(ch.encode("gbk"), "big")
        except UnicodeEncodeError:
            continue
        if code < 0x20 or (code >= 0x80 and code < 0x8140):
            continue
        glyphs[code] = ch
    if len(glyphs) > MAX_GLYPHS:
        raise SystemExit("字体 %s 字符数 %d 超过上限 %d" % (spec["name"], len(glyphs), MAX_GLYPHS))

    codes, bitmaps = [], bytearray()
    rowbytes = (size + 7) // 8
    dy = spec.get("dy", 0)
    for code in sorted(glyphs):
        im = render_glyph(font, glyphs[code], size, code < 0x80, spec.get("dx", 0), dy)
        bitmaps += im.tobytes()             # 1 位图, 每行按字节补齐, 高位在左
        codes.append(code)
    blob = struct.pack("<%dH" % len(codes), *codes) + bytes(bitmaps)
    # 同时返回 unicode -> gbk 对照, 供 UNICODE / UTF-8 编码使用
    u2g = {ord(glyphs[c]): c for c in codes if c >= 0x80}
    return size, len(codes), blob, u2g


# ---------------------------------------------------------------- 打包

class Pack:
    def __init__(self, base_dir):
        self.base = base_dir
        self.body = bytearray()             # 从资源区偏移 SECTOR 开始
        self.images = []                    # (off, w, h, fmt)
        self.image_idx = {}                 # 名称 -> (起始编号, 帧数)
        self.fonts = []                     # (off, nglyph, h)
        self.font_idx = {}

    def add_blob(self, data):
        while len(self.body) % 4:
            self.body.append(0xFF)
        off = SECTOR + len(self.body)
        self.body += data
        return off

    def path(self, p):
        return p if os.path.isabs(p) else os.path.join(self.base, p)

    def add_image(self, name, src):
        files = src if isinstance(src, list) else [src]
        first = len(self.images)
        for f in files:
            w, h, fmt, data = encode_image(self.path(f))
            self.images.append((self.add_blob(data), w, h, fmt))
        self.image_idx[name] = (first, len(files))

    def img(self, name):
        if name not in self.image_idx:
            raise SystemExit("找不到图片: %s" % name)
        return self.image_idx[name]


def collect_text(proj):
    s = set(proj.get("charset", ""))
    for p in proj["pages"]:
        for c in p.get("controls", []):
            s.update(c.get("sample", ""))
            s.update(c.get("text", ""))
    return s


def check_bounds(pk, page, c, rec, screen=(320, 240)):
    """控件 (含图标/动画的每一帧) 不能超出屏幕, 否则屏上会显示错乱"""
    x, y, w, h = rec[3:7]
    if c["type"] in ("icon", "anim"):
        first, count = pk.img(c["images"])
        w = max(pk.images[first + i][1] for i in range(count))
        h = max(pk.images[first + i][2] for i in range(count))
    if x + w > screen[0] or y + h > screen[1]:
        raise SystemExit("页面 %s 的 %s 控件超出屏幕: x=%d y=%d w=%d h=%d" % (
            page.get("name", "?"), c["type"], x, y, w, h))


def build(proj, base_dir):
    pk = Pack(base_dir)
    for name, src in proj.get("images", {}).items():
        pk.add_image(name, src)

    extra = collect_text(proj)
    u2g = {}
    for spec in proj.get("fonts", []):
        size, n, blob, table = build_font(dict(spec, file=pk.path(spec["file"])), extra,
                                       spec.get("gb2312", proj.get("gb2312", False)))
        pk.font_idx[spec["name"]] = len(pk.fonts)
        pk.fonts.append((pk.add_blob(blob), n, size))
        u2g.update(table)

    pages, ctrls, sps = [], [], []
    for page in proj["pages"]:
        bg = pk.img(page["bg"])[0] if page.get("bg") else 0xFFFF
        first = len(ctrls)
        for c in page.get("controls", []):
            ctrls.append(make_ctrl(pk, c))
            sp = num(c.get("sp", 0))
            if sp and not 0x1000 <= sp <= 0x10000 - 12:
                raise SystemExit("描述指针地址要在 0x1000 ~ 0xFFF4: %s" % c.get("sp"))
            sps.append(sp)
            check_bounds(pk, page, c, ctrls[-1],
                         (240, 320) if proj.get("orientation") == "portrait" else (320, 240))
        pages.append((bg, first, len(ctrls) - first, 1 if page.get("popup") else 0))

    ctrl_blob = b"".join(struct.pack("<BBH4H10H", *c) for c in ctrls)
    page_blob = b"".join(struct.pack("<HHHH", *p) for p in pages)
    img_blob = b"".join(struct.pack("<IHHB3x", *i) for i in pk.images)
    font_blob = b"".join(struct.pack("<IHBx", *f) for f in pk.fonts)
    off_ctrl = pk.add_blob(ctrl_blob or b"\xff\xff\xff\xff")
    off_pages = pk.add_blob(page_blob)
    off_images = pk.add_blob(img_blob or b"\xff\xff\xff\xff")
    off_fonts = pk.add_blob(font_blob or b"\xff\xff\xff\xff")

    off_sp = pk.add_blob(struct.pack("<%dH" % len(sps), *sps)) if any(sps) else 0
    off_u2g = 0
    if u2g:
        off_u2g = pk.add_blob(struct.pack("<I", len(u2g)) +
                              b"".join(struct.pack("<HH", k, u2g[k]) for k in sorted(u2g)))

    while len(pk.body) % SECTOR:
        pk.body.append(0xFF)
    total = SECTOR + len(pk.body)
    if total > RES_MAX:
        raise SystemExit("资源包 %d 字节, 超过上限 %d" % (total, RES_MAX))
    crc = zlib.crc32(bytes(pk.body)) & 0xFFFFFFFF
    hdr = struct.pack("<4sHHII HHHH IIII HH II", b"LRES", 1, proj.get("version", 1), total, crc,
                      len(pages), len(ctrls), len(pk.images), len(pk.fonts),
                      off_pages, off_ctrl, off_images, off_fonts,
                      proj.get("default_page", 0), 0, off_sp, off_u2g)
    out = hdr + b"\xff" * (SECTOR - len(hdr)) + bytes(pk.body)
    stats = dict(total=total, pages=len(pages), ctrls=len(ctrls), images=len(pk.images),
                 fonts=[(f[1], f[2]) for f in pk.fonts],
                 rle=sum(1 for i in pk.images if i[3] == 1))
    return out, stats


def make_ctrl(pk, c):
    t = c["type"]
    vp = num(c.get("vp", 0))
    x, y = num(c.get("x", 0)), num(c.get("y", 0))
    w, h = num(c.get("w", 0)), num(c.get("h", 0))
    p = [0] * 10
    flags = 0
    align = {"left": 0, "center": 1, "right": 2}[c.get("align", "left")]

    def font():
        if c["font"] not in pk.font_idx:
            raise SystemExit("找不到字体: %s" % c["font"])
        return pk.font_idx[c["font"]]

    if t == "text":
        code = 1
        p[0], p[1], p[2], p[3] = font(), color(c.get("color", "#FFFFFF")), color(c.get("bg", "transparent")), align
        p[4] = c.get("maxlen", 32)
    elif t == "number":
        code = 2
        p[0], p[1], p[2], p[3] = font(), color(c.get("color", "#FFFFFF")), color(c.get("bg", "transparent")), align
        p[4], p[5] = c.get("int_digits", 1), c.get("decimals", 0)
        p[6] = {"int16": 0, "uint16": 1, "int32": 2, "uint32": 3}[c.get("dtype", "int16")]
        p[7] = 1 if c.get("zero_pad") else 0
    elif t == "icon":
        code = 3
        first, count = pk.img(c["images"])
        p[0], p[1] = first, count
        w, h = pk.images[first][1:3]
    elif t == "bar":
        code = 4
        p[0], p[1] = c.get("min", 0) & 0xFFFF, c.get("max", 100) & 0xFFFF
        p[2], p[3] = color(c.get("color", "#00C000")), color(c.get("track", "#303030"))
        if "border" in c:
            flags |= 1
            p[4] = color(c["border"])
        p[5] = 1 if c.get("dir") == "up" else 0
    elif t == "anim":
        code = 5
        first, count = pk.img(c["images"])
        p[0], p[1], p[2], p[3] = first, count, c.get("interval", 100), 1 if c.get("autorun", True) else 0
        w, h = pk.images[first][1:3]
    elif t == "rect":
        code = 6
    elif t == "gauge":
        code = 13
        h = w = w or num(c.get("size", 120))
        if w > 128:
            raise SystemExit("仪表直径不能超过 128")
        lo, hi = c.get("min", 0), c.get("max", 100)
        p[0], p[1] = lo & 0xFFFF, hi & 0xFFFF
        p[2], p[3] = color(c.get("color", "#FF4030")), color(c.get("face", "#101C30"))
        p[4] = color(c.get("tick", "#C0C8D8"))
        p[5], p[6] = c.get("start", 225) % 360, c.get("sweep", 270)
        p[7], p[8] = c.get("warn", hi + 1) & 0xFFFF, color(c.get("warn_color", "#FF3030"))
    elif t == "chart":
        code = 14
        p[0], p[1] = c.get("min", 0) & 0xFFFF, c.get("max", 100) & 0xFFFF
        p[2], p[3] = color(c.get("color", "#30E060")), color(c.get("color2", "#FFA020"))
        p[4], p[5] = color(c.get("bg", "#0A1424")), color(c.get("grid", "#405070"))
        p[6], p[7] = c.get("series", 1), c.get("step", 4)
        if p[6] not in (1, 2) or p[7] < 1 or w // p[7] > 320:
            raise SystemExit("曲线: series 只能是 1 或 2, step 至少 1")
    elif t == "table":
        code = 15
        p[0], p[1], p[2] = font(), color(c.get("color", "#FFFFFF")), color(c.get("bg", "#0E1A2C"))
        p[3] = color(c.get("header", "#2A3F63"))
        widths = c.get("widths", [])
        cols = c.get("cols", len(widths) or 1)
        if cols > 4 or w * (h // c.get("rows", 4)) > 16384:
            raise SystemExit("表格: 最多 4 列, 单行面积不能超过 16384 像素")
        p[4], p[5], p[6] = c.get("maxlen", 240), c.get("rows", 4), cols
        for i, cw in enumerate(widths[:cols - 1]):
            p[7 + i] = cw
    elif t == "graph":                      # 绘图: 变量区里是迪文基本图形指令
        code = 16
        p[0] = c.get("words", 1024)
    elif t == "qr":
        code = 17
        h = w = w or num(c.get("size", 100))
        p[0], p[1] = color(c.get("color", "#000000")), color(c.get("bg", "#FFFFFF"))
        p[2] = {"L": 0, "M": 1, "Q": 2, "H": 3}[c.get("ecc", "M")]
        p[3] = c.get("maxlen", 200)
    elif t == "panel":
        code = 18
        p[0], p[1] = color(c.get("color", "#203050")), color(c.get("border", "#FFFFFF"))
        p[2] = c.get("thickness", 2)
        vp = 0
    elif t == "label":                      # 静态文本: 字符串存进资源包, p5/p6 是它的偏移
        code = 8
        data = c["text"].encode("gbk")
        if len(data) > 128:
            raise SystemExit("静态文本超过 128 字节: %s" % c["text"])
        off = pk.add_blob(data)
        p[0], p[1], p[2], p[3] = font(), color(c.get("color", "#FFFFFF")), color(c.get("bg", "transparent")), align
        p[4], p[5], p[6] = len(data), off & 0xFFFF, off >> 16
        vp = 0
    elif t == "led":
        code = 9
        w = h = num(c.get("size", 20))
        p[0], p[1] = color(c.get("color", "#20E040")), color(c.get("off", "#404850"))
        p[2] = color(c.get("border", "#C0C8D0"))
    elif t == "switch":
        code = 10
        w, h = w or 48, h or 24
        p[0], p[1] = color(c.get("color", "#2090F0")), color(c.get("off", "#606870"))
        p[2] = color(c.get("knob", "#FFFFFF"))
    elif t == "arc":
        code = 11
        h = w = w or num(c.get("size", 80))
        p[0], p[1] = c.get("min", 0) & 0xFFFF, c.get("max", 100) & 0xFFFF
        p[2], p[3] = color(c.get("color", "#20C0F0")), color(c.get("track", "#203048"))
        p[4], p[5], p[6] = c.get("thickness", 10), c.get("start", 225) % 360, c.get("sweep", 270)
    elif t == "scroll":
        code = 12
        p[0], p[1], p[2] = font(), color(c.get("color", "#FFFFFF")), color(c.get("bg", "transparent"))
        p[4], p[5], p[6] = c.get("maxlen", 64), c.get("speed", 2), c.get("interval", 40)
    elif t == "image":
        code = 7
        first, _ = pk.img(c["image"])
        p[0] = first
        w, h = pk.images[first][1:3]
    else:
        raise SystemExit("未知控件类型: %s" % t)
    return (code, flags, vp, x, y, w, h, *p)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("project")
    ap.add_argument("-o", "--output", default=None)
    a = ap.parse_args()
    with open(a.project, encoding="utf-8") as f:
        proj = json.load(f)
    out, st = build(proj, os.path.dirname(os.path.abspath(a.project)))
    path = a.output or os.path.splitext(a.project)[0] + ".res.bin"
    with open(path, "wb") as f:
        f.write(out)
    print("已生成 %s: %d 字节 (上限 %d)" % (path, st["total"], RES_MAX))
    print("  页面 %d, 控件 %d, 图片 %d (其中压缩 %d), 字体 %s" % (
        st["pages"], st["ctrls"], st["images"], st["rle"],
        ", ".join("%d字/%dpx" % g for g in st["fonts"])))


if __name__ == "__main__":
    main()
