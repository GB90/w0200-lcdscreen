#include "ui.h"
#include "gfx.h"
#include "hw.h"
#include <string.h>
#include <math.h>

#define TEXT_MAX        128
#define BLINK_MS        500

uint16_t g_vp[VP_WORDS];
uint16_t g_page;

static ctrl_t   pc[MAX_PAGE_CTRLS];
static int      npc;
static uint16_t anim_frame[MAX_PAGE_CTRLS];
static uint32_t anim_next[MAX_PAGE_CTRLS];
static uint8_t  anim_shown[MAX_PAGE_CTRLS];

static uint16_t vp_word(uint16_t addr)
{
    return (addr >= VP_BASE && addr < VP_BASE + VP_WORDS) ? g_vp[addr - VP_BASE] : 0;
}

static uint16_t cur_bg(void)
{
    return g_page < g_n_pages ? g_pages[g_page].bg : 0xFFFF;
}

/* 用背景恢复一块区域并送屏 (按行分块, 不受缓冲区大小限制) */
static void restore_bg(int x, int y, int w, int h)
{
    int rows = GFX_BUF_PIXELS / w;

    while (h > 0) {
        int n = h < rows ? h : rows;

        gfx_bg_region(cur_bg(), x, y, w, n, g_gfx_buf);
        gfx_push(x, y, w, n, g_gfx_buf);
        y += n;
        h -= n;
    }
}

/* ---------------- 文本类控件 ---------------- */

/* 把文本框的底色或页面背景铺进缓冲区; 返回实际能放下的高度, 0 = 不能画 */
static int text_box(const ctrl_t *c)
{
    int w = c->w, h = c->h, i;

    if (w <= 0 || h <= 0 || w > LCD_W)
        return 0;
    if (w * h > GFX_BUF_PIXELS)
        h = GFX_BUF_PIXELS / w;
    if (c->p[2] == 0xFFFF) {
        gfx_bg_region(cur_bg(), c->x, c->y, w, h, g_gfx_buf);
    } else {
        for (i = 0; i < w * h; i++)
            g_gfx_buf[i] = c->p[2];
    }
    return h;
}

static void draw_string(const ctrl_t *c, const uint8_t *s, int n)
{
    int w = c->w, h = text_box(c), font = c->p[0], tw, x0, y0, fh;

    if (!h)
        return;
    tw = gfx_text_width(font, s, n);
    fh = font < g_n_fonts ? g_fonts[font].h : 0;
    x0 = c->p[3] == 1 ? (w - tw) / 2 : c->p[3] == 2 ? w - tw : 0;
    y0 = (h - fh) / 2;
    gfx_text_draw(font, s, n, g_gfx_buf, w, h, x0, y0, c->p[1]);
    gfx_push(c->x, c->y, w, h, g_gfx_buf);
}

/* 从变量区取字符串, 0x00 或 0xFF 结束 */
static int vp_string(const ctrl_t *c, uint8_t *s)
{
    int n = 0, max = c->p[4] ? c->p[4] : 64;

    if (max > TEXT_MAX)
        max = TEXT_MAX;
    while (n < max) {
        uint16_t w = vp_word(c->vp + n / 2);
        uint8_t b = (n & 1) ? (uint8_t)w : (uint8_t)(w >> 8);

        if (b == 0 || b == 0xFF)
            break;
        s[n++] = b;
    }
    return n;
}

static void draw_text(const ctrl_t *c)
{
    uint8_t s[TEXT_MAX];
    int n = vp_string(c, s);

    draw_string(c, s, n);
}

static void draw_label(const ctrl_t *c)
{
    uint8_t s[TEXT_MAX];
    int n = c->p[4] > TEXT_MAX ? TEXT_MAX : c->p[4];

    flash_read(RES_BASE + (((uint32_t)c->p[6] << 16) | c->p[5]), s, n);
    draw_string(c, s, n);
}

/* 滚动文字: 从右边进入, 全部移出左边后重新开始; anim_frame 记录已移动的像素 */
static void scroll_step(int i)
{
    const ctrl_t *c = &pc[i];
    uint8_t s[TEXT_MAX];
    int n = vp_string(c, s), h = text_box(c), font = c->p[0], tw, fh;

    if (!h)
        return;
    tw = gfx_text_width(font, s, n);
    fh = font < g_n_fonts ? g_fonts[font].h : 0;
    if (anim_frame[i] >= c->w + tw)
        anim_frame[i] = 0;
    gfx_text_draw(font, s, n, g_gfx_buf, c->w, h, c->w - anim_frame[i], (h - fh) / 2, c->p[1]);
    gfx_push(c->x, c->y, c->w, h, g_gfx_buf);
    anim_frame[i] += c->p[5] ? c->p[5] : 2;
}

static void draw_num(const ctrl_t *c)
{
    uint8_t s[16];
    char tmp[12];
    int type = c->p[6], idig = c->p[4], dec = c->p[5], n = 0, t = 0, i;
    int32_t v;
    uint32_t u;

    if (type == 0)      v = (int16_t)vp_word(c->vp);
    else if (type == 1) v = vp_word(c->vp);
    else                v = (int32_t)(((uint32_t)vp_word(c->vp) << 16) | vp_word(c->vp + 1));

    if (v < 0 && type != 3) {
        s[n++] = '-';
        u = (uint32_t)(-v);
    } else {
        u = (uint32_t)v;
    }
    do {
        tmp[t++] = '0' + u % 10;
        u /= 10;
    } while (u);
    while (t < dec + 1)                 /* 小数点前至少一位 */
        tmp[t++] = '0';
    while ((c->p[7] & 1) && t < idig + dec)
        tmp[t++] = '0';
    for (i = t - 1; i >= 0 && n < (int)sizeof(s) - 1; i--) {
        s[n++] = tmp[i];
        if (i == dec && dec > 0)
            s[n++] = '.';
    }
    draw_string(c, s, n);
}

/* ---------------- 其他控件 ---------------- */

static void draw_bar(const ctrl_t *c)
{
    int v = (int16_t)vp_word(c->vp), min = (int16_t)c->p[0], max = (int16_t)c->p[1];
    int x = c->x, y = c->y, w = c->w, h = c->h, len, fill;

    if (c->flags & 1) {                 /* 边框 */
        gfx_fill(x, y, w, 1, c->p[4]);
        gfx_fill(x, y + h - 1, w, 1, c->p[4]);
        gfx_fill(x, y, 1, h, c->p[4]);
        gfx_fill(x + w - 1, y, 1, h, c->p[4]);
        x++; y++; w -= 2; h -= 2;
    }
    if (max <= min)
        return;
    if (v < min) v = min;
    if (v > max) v = max;
    len = (c->p[5] == 1) ? h : w;
    fill = (int)((int32_t)(v - min) * len / (max - min));
    if (c->p[5] == 1) {                 /* 自下而上 */
        gfx_fill(x, y, w, h - fill, c->p[3]);
        gfx_fill(x, y + h - fill, w, fill, c->p[2]);
    } else {                            /* 自左向右 */
        gfx_fill(x, y, fill, h, c->p[2]);
        gfx_fill(x + fill, y, w - fill, h, c->p[3]);
    }
}

static void draw_icon(const ctrl_t *c)
{
    uint16_t v = vp_word(c->vp);

    if (v < c->p[1] && c->p[0] + v < g_n_images)
        gfx_image(&g_images[c->p[0] + v], c->x, c->y);
}

/* 指示灯: p0 亮色, p1 灭色, p2 边框色 */
static void draw_led(int i)
{
    const ctrl_t *c = &pc[i];
    int d = c->w, x, y, on;
    uint16_t v = vp_word(c->vp), color;

    if (d < 6 || d * d > GFX_BUF_PIXELS)
        return;
    on = v == 2 ? anim_shown[i] : v != 0;
    color = on ? c->p[0] : c->p[1];
    gfx_bg_region(cur_bg(), c->x, c->y, d, d, g_gfx_buf);
    for (y = 0; y < d; y++) {
        for (x = 0; x < d; x++) {
            int dx = 2 * x - d + 1, dy = 2 * y - d + 1, r2 = dx * dx + dy * dy;

            if (r2 <= (d - 4) * (d - 4))
                g_gfx_buf[y * d + x] = color;
            else if (r2 <= d * d)
                g_gfx_buf[y * d + x] = c->p[2];
        }
    }
    gfx_push(c->x, c->y, d, d, g_gfx_buf);
}

/* 开关状态: p0 开颜色, p1 关颜色, p2 滑块颜色 */
static void draw_switch(const ctrl_t *c)
{
    int w = c->w, h = c->h, x, y, on = vp_word(c->vp) != 0, knob;

    if (h < 8 || w < h || w * h > GFX_BUF_PIXELS)
        return;
    knob = on ? w - h : 0;                      /* 滑块所在正方形的左边 */
    gfx_bg_region(cur_bg(), c->x, c->y, w, h, g_gfx_buf);
    for (y = 0; y < h; y++) {
        int dy = 2 * y - h + 1;

        for (x = 0; x < w; x++) {
            int cx = x < h / 2 ? h / 2 : x >= w - h / 2 ? w - h / 2 : x;
            int dx = x < h / 2 || x >= w - h / 2 ? 2 * (x - cx) + 1 : 0;
            int kx = 2 * (x - knob) - h + 1;

            if (dx * dx + dy * dy <= h * h)
                g_gfx_buf[y * w + x] = on ? c->p[0] : c->p[1];
            if (kx * kx + dy * dy <= (h - 6) * (h - 6))
                g_gfx_buf[y * w + x] = c->p[2];
        }
    }
    gfx_push(c->x, c->y, w, h, g_gfx_buf);
}

/*
 * 圆弧进度: p0 最小, p1 最大, p2 颜色, p3 底环颜色, p4 环宽,
 * p5 起始角 (12 点方向为 0, 顺时针), p6 总角度。
 * 只写圆环上的像素, 中间和四角保持原样, 所以中间可以叠一个数字控件。
 */
static void draw_arc(const ctrl_t *c)
{
    int d = c->w, x, y, th = c->p[4], sweep = c->p[6] ? c->p[6] : 360;
    int v = (int16_t)vp_word(c->vp), min = (int16_t)c->p[0], max = (int16_t)c->p[1];
    int lim, r_out = d * d, r_in = (d - 2 * th) * (d - 2 * th);

    if (d < 8 || d > LCD_W || max <= min || 2 * th >= d)
        return;
    if (v < min) v = min;
    if (v > max) v = max;
    lim = (int)((int32_t)(v - min) * sweep / (max - min));
    for (y = 0; y < d; y++) {
        int dy = 2 * y - d + 1, start = 0, n = 0;

        for (x = 0; x <= d; x++) {
            int dx = 2 * x - d + 1, r2 = dx * dx + dy * dy, a = 0, in = 0;

            if (x < d && r2 <= r_out && r2 >= r_in) {
                a = (int)(atan2f((float)dx, (float)-dy) * 57.29578f);
                a = (a - c->p[5] + 720) % 360;
                in = a <= sweep;
            }
            if (in) {
                if (n == 0)
                    start = x;
                g_gfx_buf[n++] = a < lim ? c->p[2] : c->p[3];
            } else if (n) {
                gfx_push(c->x + start, c->y + y, n, 1, g_gfx_buf);
                n = 0;
            }
        }
    }
}

static void anim_frame_draw(int i)
{
    const ctrl_t *c = &pc[i];

    if (c->p[0] + anim_frame[i] < g_n_images)
        gfx_image(&g_images[c->p[0] + anim_frame[i]], c->x, c->y);
}

static void draw_ctrl(int i)
{
    const ctrl_t *c = &pc[i];

    switch (c->type) {
    case CT_TEXT:  draw_text(c); break;
    case CT_NUM:   draw_num(c); break;
    case CT_ICON:  draw_icon(c); break;
    case CT_BAR:   draw_bar(c); break;
    case CT_LABEL: draw_label(c); break;
    case CT_LED:
        anim_shown[i] = 1;
        anim_next[i] = g_ms + BLINK_MS;
        draw_led(i);
        break;
    case CT_SWITCH: draw_switch(c); break;
    case CT_ARC:   draw_arc(c); break;
    case CT_SCROLL:
        anim_frame[i] = 0;                  /* 内容变了就从头滚 */
        anim_next[i] = g_ms;
        scroll_step(i);
        break;
    case CT_RECT:  gfx_fill(c->x, c->y, c->w, c->h, vp_word(c->vp)); break;
    case CT_IMAGE:
        if (c->p[0] < g_n_images)
            gfx_image(&g_images[c->p[0]], c->x, c->y);
        break;
    case CT_ANIM:
        if (vp_word(c->vp)) {
            anim_next[i] = g_ms;
        } else if (anim_shown[i]) {
            anim_shown[i] = 0;
            restore_bg(c->x, c->y, c->w, c->h);
        }
        break;
    }
}

static int ctrl_words(const ctrl_t *c)
{
    if (c->type == CT_TEXT || c->type == CT_SCROLL)
        return ((c->p[4] ? c->p[4] : 64) + 1) / 2;
    if (c->type == CT_NUM && c->p[6] >= 2)
        return 2;
    return 1;
}

/* ---------------- 对外接口 ---------------- */

void ui_goto(uint16_t page)
{
    int i;

    if (page >= g_n_pages)
        return;
    g_page = page;
    npc = res_page_ctrls(page, pc);

    if (g_pages[page].bg < g_n_images)
        gfx_image(&g_images[g_pages[page].bg], 0, 0);
    else
        gfx_fill(0, 0, LCD_W, LCD_H, 0);

    for (i = 0; i < npc; i++) {
        anim_frame[i] = 0;
        anim_shown[i] = 0;
        if (pc[i].type == CT_ANIM && pc[i].p[3] && pc[i].vp >= VP_BASE)
            g_vp[pc[i].vp - VP_BASE] = 1;       /* 自动播放 */
        draw_ctrl(i);
        hw_wdt_feed();
    }
}

void ui_vp_write(uint16_t addr, const uint8_t *bytes, int nwords)
{
    int i;

    for (i = 0; i < nwords; i++) {
        uint32_t a = (uint32_t)addr + i;

        if (a >= VP_BASE && a < VP_BASE + VP_WORDS)
            g_vp[a - VP_BASE] = (uint16_t)((bytes[i * 2] << 8) | bytes[i * 2 + 1]);
    }
    for (i = 0; i < npc; i++) {
        const ctrl_t *c = &pc[i];

        if (c->type == CT_IMAGE || c->vp == 0)
            continue;
        if (addr < c->vp + ctrl_words(c) && c->vp < addr + nwords)
            draw_ctrl(i);
    }
}

void ui_vp_read(uint16_t addr, uint8_t *out, int nwords)
{
    int i;

    for (i = 0; i < nwords; i++) {
        uint16_t w = vp_word(addr + i);

        out[i * 2] = w >> 8;
        out[i * 2 + 1] = (uint8_t)w;
    }
}

void ui_tick(void)
{
    int i;

    for (i = 0; i < npc; i++) {
        const ctrl_t *c = &pc[i];

        if ((int32_t)(g_ms - anim_next[i]) < 0)
            continue;
        if (c->type == CT_ANIM && vp_word(c->vp) && c->p[1]) {
            anim_frame_draw(i);
            anim_shown[i] = 1;
            anim_frame[i] = (anim_frame[i] + 1) % c->p[1];
            anim_next[i] = g_ms + (c->p[2] ? c->p[2] : 100);
        } else if (c->type == CT_LED && vp_word(c->vp) == 2) {
            anim_shown[i] = !anim_shown[i];
            draw_led(i);
            anim_next[i] = g_ms + BLINK_MS;
        } else if (c->type == CT_SCROLL && vp_word(c->vp)) {
            scroll_step(i);
            anim_next[i] = g_ms + (c->p[6] ? c->p[6] : 40);
        }
    }
}

void ui_error_screen(const char *l1, const char *l2, const char *l3)
{
    gfx_fill(0, 0, LCD_W, LCD_H, 0x0000);
    gfx_builtin_text(16, 40, l1, 2, 0xF800, 0x0000);
    gfx_builtin_text(16, 100, l2, 1, 0xFFFF, 0x0000);
    gfx_builtin_text(16, 130, l3, 1, 0xFFFF, 0x0000);
}
