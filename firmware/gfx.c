#include "gfx.h"
#include "font8x16.h"
#include "cn16.h"
#include "third_party/tjpgd.h"
#include <string.h>

uint16_t g_gfx_buf[GFX_BUF_PIXELS];
uint16_t g_gfx_solid;                   /* 没有背景图时的底色 (弹窗里是底板颜色) */

void gfx_fill(int x, int y, int w, int h, uint16_t color)
{
    uint32_t n = (uint32_t)w * h;
    uint8_t hi = color >> 8, lo = (uint8_t)color;

    if (w <= 0 || h <= 0)
        return;
    lcd_window(x, y, w, h);
    lcd_begin_pixels();
    while (n--) {
        lcd_wr(hi);
        lcd_wr(lo);
    }
    lcd_end();
}

void gfx_push(int x, int y, int w, int h, const uint16_t *buf)
{
    uint32_t n = (uint32_t)w * h;

    lcd_window(x, y, w, h);
    lcd_begin_pixels();
    while (n--)
        lcd_px(*buf++);
    lcd_end();
}

/* ---------------- 图片 ---------------- */

/*
 * RLE 编码 (每一行独立): 控制字节 c
 *   c & 0x80: 接下来 2 字节 (小端 RGB565) 重复 (c & 0x7F) + 1 次
 *   否则:     接下来 (c + 1) 个像素 (各 2 字节) 原样
 * 每行解出的像素数恰好等于图片宽度。文件开头是 h 个 u32 的行偏移 (相对图片数据起点)。
 */

static uint16_t blend(uint16_t bg, uint16_t fg, uint8_t a)
{
    uint32_t k = (a + 4) >> 3;          /* 0~32 */
    uint32_t b = (bg | ((uint32_t)bg << 16)) & 0x07E0F81Fu;
    uint32_t f = (fg | ((uint32_t)fg << 16)) & 0x07E0F81Fu;
    uint32_t r = ((b * (32 - k) + f * k) >> 5) & 0x07E0F81Fu;

    return (uint16_t)(r | (r >> 16));
}

/* ---- JPEG ---- */

typedef struct {
    int       x, y;                     /* 整图解码: 屏上左上角 */
    int       sx, sy, w, h;             /* 区域解码: 图里要取的矩形 */
    uint16_t *dst;                      /* 0 = 直接送屏 */
} jpg_t;

static size_t jpg_in(JDEC *jd, uint8_t *buf, size_t n)
{
    size_t i;

    (void)jd;
    for (i = 0; i < n; i++) {           /* Flash 处于连续读状态, buf 为空表示跳过 */
        uint8_t b = flash_next();

        if (buf)
            buf[i] = b;
    }
    hw_wdt_feed();
    return n;
}

static int jpg_out(JDEC *jd, void *bitmap, JRECT *r)
{
    jpg_t *j = jd->device;
    const uint16_t *src = bitmap;
    int w = r->right - r->left + 1, h = r->bottom - r->top + 1, x, y;

    if (!j->dst) {
        gfx_push(j->x + r->left, j->y + r->top, w, h, src);
        return 1;
    }
    for (y = 0; y < h; y++) {
        int ry = r->top + y - j->sy;

        if (ry < 0 || ry >= j->h)
            continue;
        for (x = 0; x < w; x++) {
            int rx = r->left + x - j->sx;

            if (rx >= 0 && rx < j->w)
                j->dst[ry * j->w + rx] = src[y * w + x];
        }
    }
    return r->top < j->sy + j->h;       /* 已经解过要的区域就停 */
}

static void jpg_decode(const img_t *im, jpg_t *j)
{
    static uint32_t pool[1024];
    JDEC jd;

    flash_stream_begin(im->off);
    if (jd_prepare(&jd, jpg_in, pool, sizeof(pool), j) == JDR_OK &&
        jd.width == im->w && jd.height == im->h)
        jd_decomp(&jd, jpg_out, 0);
    flash_stream_end();
}

void gfx_image(const img_t *im, int x, int y, uint16_t bg)
{
    int w = im->w, h = im->h;

    if (x < 0 || y < 0 || x + w > LCD_W || y + h > LCD_H)
        return;                             /* 超出屏幕的图片不画, 否则会写乱 */
    if (im->fmt == IMG_JPEG) {
        jpg_t j;

        memset(&j, 0, sizeof(j));
        j.x = x;
        j.y = y;
        jpg_decode(im, &j);
        return;
    }
    if (im->fmt == IMG_ALPHA) {             /* 分条: 先铺背景, 再叠图 */
        int rows = GFX_BUF_PIXELS / w, top;

        for (top = 0; top < h; top += rows) {
            int n = h - top < rows ? h - top : rows;

            gfx_bg_region(bg, x, y + top, w, n, g_gfx_buf);
            gfx_image_region(im, 0, top, w, n, g_gfx_buf);
            gfx_push(x, y + top, w, n, g_gfx_buf);
        }
        return;
    }
    lcd_window(x, y, w, h);
    lcd_begin_pixels();
    if (im->fmt == IMG_RAW) {
        uint32_t n = (uint32_t)w * h;

        flash_stream_begin(im->off);
        while (n--) {
            uint8_t lo = flash_next();
            uint8_t hi = flash_next();
            lcd_wr(hi);
            lcd_wr(lo);
            if ((n & 0x3FF) == 0)
                hw_wdt_feed();
        }
        flash_stream_end();
    } else {
        uint32_t first;
        int left = w * h;

        flash_read(im->off, &first, 4);
        flash_stream_begin(im->off + first);
        while (left > 0) {
            uint8_t c = flash_next();
            int n = (c & 0x7F) + 1;

            left -= n;
            if (c & 0x80) {
                uint8_t lo = flash_next();
                uint8_t hi = flash_next();
                while (n--) {
                    lcd_wr(hi);
                    lcd_wr(lo);
                }
            } else {
                while (n--) {
                    uint8_t lo = flash_next();
                    uint8_t hi = flash_next();
                    lcd_wr(hi);
                    lcd_wr(lo);
                }
            }
            hw_wdt_feed();
        }
        flash_stream_end();
    }
    lcd_end();
}

void gfx_image_region(const img_t *im, int sx, int sy, int w, int h, uint16_t *dst)
{
    int r, i;

    if (im->fmt == IMG_JPEG) {
        jpg_t j;

        j.x = j.y = 0;
        j.sx = sx; j.sy = sy; j.w = w; j.h = h;
        j.dst = dst;
        jpg_decode(im, &j);
        return;
    }
    for (r = 0; r < h; r++) {
        uint16_t *row = dst + r * w;

        if (im->fmt == IMG_RAW) {
            flash_read(im->off + ((uint32_t)(sy + r) * im->w + sx) * 2, row, w * 2);
        } else if (im->fmt == IMG_ALPHA) {
            flash_stream_begin(im->off + ((uint32_t)(sy + r) * im->w + sx) * 3);
            for (i = 0; i < w; i++) {
                uint16_t p = flash_next();
                uint8_t a;

                p |= (uint16_t)flash_next() << 8;
                a = flash_next();
                if (a)
                    row[i] = a >= 250 ? p : blend(row[i], p, a);
            }
            flash_stream_end();
        } else {
            uint32_t ro;
            int pos = 0;

            flash_read(im->off + (sy + r) * 4, &ro, 4);
            flash_stream_begin(im->off + ro);
            while (pos < sx + w) {
                uint8_t c = flash_next();
                int n = (c & 0x7F) + 1;

                if (c & 0x80) {
                    uint16_t p = flash_next();
                    p |= (uint16_t)flash_next() << 8;
                    while (n--) {
                        if (pos >= sx && pos < sx + w)
                            row[pos - sx] = p;
                        pos++;
                    }
                } else {
                    while (n--) {
                        uint16_t p = flash_next();
                        p |= (uint16_t)flash_next() << 8;
                        if (pos >= sx && pos < sx + w)
                            row[pos - sx] = p;
                        pos++;
                    }
                }
            }
            flash_stream_end();
        }
        hw_wdt_feed();
    }
}

void gfx_bg_region(uint16_t bg, int x, int y, int w, int h, uint16_t *dst)
{
    uint32_t n = (uint32_t)w * h, i;
    int ok = bg < g_n_images && g_images[bg].w >= x + w && g_images[bg].h >= y + h &&
             g_images[bg].w <= LCD_W && g_images[bg].h <= LCD_H;    /* 方向不对的背景不用 */

    if (!ok || g_images[bg].fmt == IMG_ALPHA)
        for (i = 0; i < n; i++)
            dst[i] = g_gfx_solid;
    if (ok)
        gfx_image_region(&g_images[bg], x, y, w, h, dst);
}

/* ---------------- 文本 ---------------- */

static int glyph_find(int font, uint16_t code)
{
    int lo = 0, hi = (int)g_fonts[font].nglyph - 1;

    while (lo <= hi) {                  /* 编码表在 Flash 里, 二分查找 */
        int mid = (lo + hi) >> 1;
        uint16_t v;

        flash_read(g_fonts[font].off + mid * 2u, &v, 2);
        if (v == code)
            return mid;
        if (v < code)
            lo = mid + 1;
        else
            hi = mid - 1;
    }
    return -1;
}

/* 取下一个字符: ASCII 返回 1 字节编码, GBK 返回 2 字节编码; 返回占用字节数 */
static int next_char(const uint8_t *s, int n, uint16_t *code)
{
    if (s[0] >= 0x81 && n >= 2 && s[1] >= 0x40) {
        *code = (uint16_t)(s[0] << 8) | s[1];
        return 2;
    }
    *code = s[0];
    return 1;
}

int gfx_text_width(int font, const uint8_t *s, int n)
{
    int w = 0, h;

    if (font < 0 || font >= g_n_fonts)
        return 0;
    h = g_fonts[font].h;
    while (n > 0) {
        uint16_t code;
        int used = next_char(s, n, &code);

        w += code < 0x100 ? h / 2 : h;
        s += used;
        n -= used;
    }
    return w;
}

void gfx_text_draw(int font, const uint8_t *s, int n, uint16_t *dst, int bw, int bh,
                   int x0, int y0, uint16_t fg)
{
    int h, rowbytes;
    uint32_t gbytes;
    uint8_t g[512];                     /* 字高最大 64 */

    if (font < 0 || font >= g_n_fonts)
        return;
    h = g_fonts[font].h;
    rowbytes = (h + 7) / 8;
    gbytes = (uint32_t)rowbytes * h;
    if (gbytes > sizeof(g))
        return;

    while (n > 0) {
        uint16_t code;
        int used = next_char(s, n, &code);
        int cw = code < 0x100 ? h / 2 : h;
        int idx = glyph_find(font, code);

        s += used;
        n -= used;
        if (idx >= 0 && x0 + cw > 0 && x0 < bw) {
            int r, c;

            flash_read(g_fonts[font].off + g_fonts[font].nglyph * 2u + idx * gbytes, g, gbytes);
            for (r = 0; r < h; r++) {
                int y = y0 + r;

                if (y < 0 || y >= bh)
                    continue;
                for (c = 0; c < cw; c++) {
                    int x = x0 + c;

                    if (x >= 0 && x < bw && (g[r * rowbytes + (c >> 3)] & (0x80 >> (c & 7))))
                        dst[y * bw + x] = fg;
                }
            }
        }
        x0 += cw;
    }
}

/* ---------------- 内置字体 (错误提示用) ---------------- */

/* 取一个 UTF-8 字符的 Unicode, 并返回它的字节数 */
static int utf8_next(const char *s, uint16_t *u)
{
    uint8_t b = (uint8_t)s[0];

    if (b < 0x80) {
        *u = b;
        return 1;
    }
    if (b >= 0xE0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80) {
        *u = (uint16_t)(((b & 0x0F) << 12) | ((s[1] & 0x3F) << 6) | (s[2] & 0x3F));
        return 3;
    }
    *u = '?';
    return 1;
}

static void builtin_cn(int x, int y, uint16_t u, int scale, uint16_t fg, uint16_t bg)
{
    int i, r, col;

    for (i = 0; i < CN16_N && cn16[i].u != u; i++) { }
    lcd_window(x, y, 16 * scale, 16 * scale);
    lcd_begin_pixels();
    for (r = 0; r < 16 * scale; r++) {
        for (col = 0; col < 16 * scale; col++) {
            int on = i < CN16_N && (cn16[i].d[(r / scale) * 2 + (col / scale) / 8] & (0x80 >> ((col / scale) & 7)));

            lcd_px(on ? fg : bg);
        }
    }
    lcd_end();
}

/* 内置字体: ASCII 8x16, 常用提示汉字 16x16; 字符串用 UTF-8 */
void gfx_builtin_text(int x, int y, const char *s, int scale, uint16_t fg, uint16_t bg)
{
    uint16_t u;
    int n;

    for (; *s; s += n) {
        int c, r, col;

        n = utf8_next(s, &u);
        if (u >= 0x80) {
            builtin_cn(x, y, u, scale, fg, bg);
            x += 16 * scale;
            continue;
        }
        c = u;
        if (c < 0x20 || c > 0x7E)
            c = '?';
        lcd_window(x, y, 8 * scale, 16 * scale);
        lcd_begin_pixels();
        for (r = 0; r < 16 * scale; r++) {
            uint8_t bits = font8x16[c - 0x20][r / scale];

            for (col = 0; col < 8 * scale; col++)
                lcd_px((bits & (0x80 >> (col / scale))) ? fg : bg);
        }
        lcd_end();
        x += 8 * scale;
    }
}
