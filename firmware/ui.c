#include "ui.h"
#include "gfx.h"
#include "hw.h"
#include <string.h>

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

static void draw_string(const ctrl_t *c, const uint8_t *s, int n)
{
    int w = c->w, h = c->h, font = c->p[0], tw, x0, y0, fh;

    if (w <= 0 || h <= 0 || w > LCD_W)
        return;
    if (w * h > GFX_BUF_PIXELS)
        h = GFX_BUF_PIXELS / w;
    if (c->p[2] == 0xFFFF) {
        gfx_bg_region(cur_bg(), c->x, c->y, w, h, g_gfx_buf);
    } else {
        int i, total = w * h;

        for (i = 0; i < total; i++)
            g_gfx_buf[i] = c->p[2];
    }
    tw = gfx_text_width(font, s, n);
    fh = font < g_n_fonts ? g_fonts[font].h : 0;
    x0 = c->p[3] == 1 ? (w - tw) / 2 : c->p[3] == 2 ? w - tw : 0;
    y0 = (h - fh) / 2;
    gfx_text_draw(font, s, n, g_gfx_buf, w, h, x0, y0, c->p[1]);
    gfx_push(c->x, c->y, w, h, g_gfx_buf);
}

static void draw_text(const ctrl_t *c)
{
    uint8_t s[128];
    int n = 0, max = c->p[4] ? c->p[4] : 64;

    if (max > (int)sizeof(s))
        max = sizeof(s);
    while (n < max) {
        uint16_t w = vp_word(c->vp + n / 2);
        uint8_t b = (n & 1) ? (uint8_t)w : (uint8_t)(w >> 8);

        if (b == 0 || b == 0xFF)
            break;
        s[n++] = b;
    }
    draw_string(c, s, n);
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
    if (c->type == CT_TEXT)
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

        if (c->type != CT_ANIM || !vp_word(c->vp) || c->p[1] == 0)
            continue;
        if ((int32_t)(g_ms - anim_next[i]) >= 0) {
            anim_frame_draw(i);
            anim_shown[i] = 1;
            anim_frame[i] = (anim_frame[i] + 1) % c->p[1];
            anim_next[i] = g_ms + (c->p[2] ? c->p[2] : 100);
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
