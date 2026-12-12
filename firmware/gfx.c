#include "gfx.h"
#include "font8x16.h"
#include <string.h>

uint16_t g_gfx_buf[GFX_BUF_PIXELS];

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
void gfx_image(const img_t *im, int x, int y)
{
    int w = im->w, h = im->h;

    if (x < 0 || y < 0 || x + w > LCD_W || y + h > LCD_H)
        return;                             /* 超出屏幕的图片不画, 否则会写乱 */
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
    int r;

    for (r = 0; r < h; r++) {
        uint16_t *row = dst + r * w;

        if (im->fmt == IMG_RAW) {
            flash_read(im->off + ((uint32_t)(sy + r) * im->w + sx) * 2, row, w * 2);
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
    if (bg < g_n_images && g_images[bg].w >= x + w && g_images[bg].h >= y + h &&
        g_images[bg].w <= LCD_W && g_images[bg].h <= LCD_H) {       /* 方向不对的背景不用 */
        gfx_image_region(&g_images[bg], x, y, w, h, dst);
    } else {
        uint32_t n = (uint32_t)w * h, i;

        for (i = 0; i < n; i++)
            dst[i] = 0;
    }
}

/* ---------------- 文本 ---------------- */

static int glyph_find(int font, uint16_t code)
{
    int lo = 0, hi = (int)g_fonts[font].nglyph - 1;

    while (lo <= hi) {
        int mid = (lo + hi) >> 1;
        uint16_t v = g_codes[font][mid];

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
    uint8_t g[128];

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

void gfx_builtin_text(int x, int y, const char *s, int scale, uint16_t fg, uint16_t bg)
{
    for (; *s; s++, x += 8 * scale) {
        int c = (uint8_t)*s, r, col;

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
    }
}
