#include "ui.h"
#include "gfx.h"
#include "hw.h"
#include "proto.h"
#include "third_party/qrcodegen.h"
#include <string.h>
#include <math.h>

#define TEXT_MAX        128
#define BLINK_MS        500
#define DEG             0.0174532925f
#define TABLE_MAX       240             /* 表格字符串最大字节数 */
#define CH_N            8               /* 曲线通道数 (一个变量地址一个通道) */
#define CH_LEN          320             /* 每个通道保留的点数 */
#define SP_WORDS        12              /* 描述指针占的字数 */
#define SLOTS           (2 * MAX_PAGE_CTRLS)    /* 前面是页面控件, 后面是弹窗控件 */
#define GRAPH_MAX       1024            /* 绘图指令默认最大字数 */
#define QR_VERSION_MAX  10

uint16_t g_vp[VP_WORDS];
uint16_t g_page;

static ctrl_t   pc[SLOTS];
static uint16_t psp[SLOTS];             /* 描述指针地址, 0 = 没有 */
static int      npc, nbase;             /* nbase ~ npc-1 是弹窗控件 */
static uint16_t anim_frame[SLOTS];
static uint32_t anim_next[SLOTS];
static uint8_t  anim_shown[SLOTS];

static int      pop_x0, pop_y0, pop_x1, pop_y1;   /* 弹窗范围 [x0,x1) x [y0,y1) */
static uint32_t pop_until;              /* 0 = 不自动关 */
static uint16_t pop_solid;              /* 弹窗底板颜色 */
static uint16_t s_bg = 0xFFFF;          /* 当前正在画的控件下面的背景图 */

/* 曲线记录按变量地址保存, 不在当前页时也继续记 */
typedef struct {
    uint16_t vp, head, count;
    int16_t  v[CH_LEN];
} chan_t;
static chan_t ch[CH_N];
static int    nch;

static uint16_t vp_word(uint16_t addr)
{
    return (addr >= VP_BASE && addr < VP_BASE + VP_WORDS) ? g_vp[addr - VP_BASE] : 0;
}

static uint16_t cur_bg(void)
{
    return s_bg;
}

static uint16_t page_bg(void)
{
    return g_page < g_n_pages ? g_pages[g_page].bg : 0xFFFF;
}

/* 画第 i 个控件之前: 弹窗里的控件背景是底板颜色, 页面控件背景是页面背景图 */
static void set_bg(int i)
{
    if (i >= nbase) {
        s_bg = 0xFFFF;
        g_gfx_solid = pop_solid;
    } else {
        s_bg = page_bg();
        g_gfx_solid = 0;
    }
}

static int popup_open(void)
{
    return npc > nbase;
}

static int overlaps(const ctrl_t *c, int x0, int y0, int x1, int y1)
{
    return c->x < x1 && c->x + c->w > x0 && c->y < y1 && c->y + c->h > y0;
}

/* 超出屏幕 (含被描述指针移出屏幕 = 隐藏) 或被弹窗挡住的控件不画 */
static int visible(int i)
{
    const ctrl_t *c = &pc[i];

    if (c->w == 0 || c->h == 0 || c->x + c->w > LCD_W || c->y + c->h > LCD_H)
        return 0;
    return !(i < nbase && popup_open() && overlaps(c, pop_x0, pop_y0, pop_x1, pop_y1));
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

/*
 * 从变量区取字符串, 按当前编码转成 GBK (字库按 GBK 排)。max 是变量区里最多占的字节数。
 * GBK / UTF-8 以 0x00 或 0xFF 结束, UNICODE (大端) 以 0x0000 或 0xFFFF 结束。
 */
static uint8_t vp_byte(uint16_t addr, int n)
{
    uint16_t w = vp_word(addr + n / 2);

    return (n & 1) ? (uint8_t)w : (uint8_t)(w >> 8);
}

static int put_code(uint8_t *out, int n, uint16_t uni)
{
    uint16_t g = res_u2g(uni);

    if (g >= 0x100)
        out[n++] = g >> 8;
    out[n++] = (uint8_t)g;
    return n;
}

static int vp_decode(uint16_t addr, int max, uint8_t *out)
{
    int enc = proto_encoding(), i = 0, n = 0;

    while (i < max) {
        uint8_t b;

        if (enc == ENC_UNICODE) {
            uint16_t w = vp_word(addr + i / 2);

            if (w == 0 || w == 0xFFFF || i + 1 >= max)
                break;
            i += 2;
            n = put_code(out, n, w);
            continue;
        }
        b = vp_byte(addr, i);
        if (b == 0 || b == 0xFF)
            break;
        if (enc != ENC_UTF8 || b < 0x80) {
            out[n++] = b;
            i++;
            continue;
        }
        {
            int len = b >= 0xF0 ? 4 : b >= 0xE0 ? 3 : 2, k;
            uint32_t u = b & (0x3F >> (len - 1));

            if (i + len > max)
                break;
            for (k = 1; k < len; k++)
                u = (u << 6) | (vp_byte(addr, i + k) & 0x3F);
            i += len;
            n = put_code(out, n, u > 0xFFFF ? '?' : (uint16_t)u);
        }
    }
    return n;
}

static int text_max(const ctrl_t *c)
{
    int max = c->p[4] ? c->p[4] : 64;

    return max > TEXT_MAX ? TEXT_MAX : max;
}

static int vp_string(const ctrl_t *c, uint8_t *s)
{
    return vp_decode(c->vp, text_max(c), s);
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
    else if (type == 4) v = vp_word(c->vp) >> 8;
    else if (type == 5) v = vp_word(c->vp) & 0xFF;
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
        gfx_image(&g_images[c->p[0] + v], c->x, c->y, cur_bg());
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

/* ---------------- 画到缓冲区的点和线 ---------------- */

typedef struct {
    int w, h, y0;               /* 缓冲区宽高, y0 = 缓冲区第一行对应控件内的行号 */
} canvas_t;

static void dot(const canvas_t *cv, int x, int y, int th, uint16_t color)
{
    int i, j;

    for (j = y - (th - 1) / 2; j <= y + th / 2; j++) {
        int by = j - cv->y0;

        if (by < 0 || by >= cv->h)
            continue;
        for (i = x - (th - 1) / 2; i <= x + th / 2; i++)
            if (i >= 0 && i < cv->w)
                g_gfx_buf[by * cv->w + i] = color;
    }
}

static void line(const canvas_t *cv, int x0, int y0, int x1, int y1, int th, uint16_t color)
{
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, sx = x0 < x1 ? 1 : -1;
    int dy = y1 > y0 ? y0 - y1 : y1 - y0, sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;

    for (;;) {
        dot(cv, x0, y0, th, color);
        if (x0 == x1 && y0 == y1)
            break;
        if (2 * err >= dy) { err += dy; x0 += sx; }
        else               { err += dx; y0 += sy; }
    }
}

/*
 * 指针仪表: p0 最小, p1 最大, p2 指针色, p3 表盘色, p4 刻度色,
 * p5 起始角 (12 点为 0, 顺时针), p6 总角度, p7 告警起始值, p8 告警色。
 */
static void draw_gauge(const ctrl_t *c)
{
    int d = c->w, x, y, i;
    int v = (int16_t)vp_word(c->vp), min = (int16_t)c->p[0], max = (int16_t)c->p[1];
    int red = (int16_t)c->p[7], sweep = c->p[6] ? c->p[6] : 270;
    float m = (d - 1) / 2.0f, a, r = d / 2.0f;
    canvas_t cv;

    if (d < 32 || d * d > GFX_BUF_PIXELS || max <= min)
        return;
    cv.w = cv.h = d;
    cv.y0 = 0;
    if (v < min) v = min;
    if (v > max) v = max;
    gfx_bg_region(cur_bg(), c->x, c->y, d, d, g_gfx_buf);
    for (y = 0; y < d; y++) {
        int dy = 2 * y - d + 1;

        for (x = 0; x < d; x++) {
            int dx = 2 * x - d + 1;

            if (dx * dx + dy * dy <= d * d)
                g_gfx_buf[y * d + x] = c->p[3];
        }
    }
    for (i = 0; i <= 20; i++) {                 /* 21 根刻度, 每 5 根一根长的 */
        int val = min + (int)((int32_t)(max - min) * i / 20);
        float len = (i % 5) ? r - 8 : r - 13;
        float sa, ca;

        a = (c->p[5] + sweep * i / 20.0f) * DEG;
        sa = sinf(a); ca = cosf(a);
        line(&cv, (int)(m + sa * (r - 3)), (int)(m - ca * (r - 3)),
             (int)(m + sa * len), (int)(m - ca * len),
             (i % 5) ? 1 : 2, val >= red ? c->p[8] : c->p[4]);
    }
    a = (c->p[5] + sweep * (float)(v - min) / (max - min)) * DEG;
    line(&cv, (int)(m + 0.5f), (int)(m + 0.5f),
         (int)(m + sinf(a) * (r - 14)), (int)(m - cosf(a) * (r - 14)), 3, c->p[2]);
    dot(&cv, (int)m, (int)m, 8, c->p[2]);
    gfx_push(c->x, c->y, d, d, g_gfx_buf);
}

static chan_t *chan_find(uint16_t vp)
{
    int i;

    for (i = 0; i < nch; i++)
        if (ch[i].vp == vp)
            return &ch[i];
    return 0;
}

/*
 * 实时曲线: p0 最小, p1 最大, p2 曲线1色, p3 曲线2色, p4 底色, p5 网格色,
 * p6 曲线条数 (变量 vp, vp+1), p7 每个点的水平像素数。最新的点在最右边。
 * 控件可能大于缓冲区, 分横条绘制。
 */
static void draw_chart(const ctrl_t *c)
{
    int w = c->w, h = c->h, top, rows, i, s, x, y;
    int min = (int16_t)c->p[0], max = (int16_t)c->p[1];
    int step = c->p[7] ? c->p[7] : 4, ns = c->p[6] > 1 ? 2 : 1;
    canvas_t cv;

    if (w < 8 || h < 8 || w > LCD_W || max <= min)
        return;
    rows = GFX_BUF_PIXELS / w;
    for (top = 0; top < h; top += rows) {
        cv.w = w;
        cv.h = h - top < rows ? h - top : rows;
        cv.y0 = top;
        for (i = 0; i < cv.w * cv.h; i++)
            g_gfx_buf[i] = c->p[4];
        for (i = 0; i <= 4; i++) {              /* 4 格横线 */
            y = (h - 1) * i / 4;
            for (x = 0; x < w; x += 4)
                dot(&cv, x, y, 1, c->p[5]);
        }
        for (s = 0; s < ns; s++) {
            const chan_t *k = chan_find(c->vp + s);
            int px = 0, py = 0, n;

            if (!k)
                continue;
            for (n = 0; n < k->count && n * step < w; n++) {
                int v = k->v[(k->head + CH_LEN - 1 - n) % CH_LEN];

                if (v < min) v = min;
                if (v > max) v = max;
                x = w - 1 - n * step;
                y = h - 2 - (int)((int32_t)(v - min) * (h - 3) / (max - min));
                if (n)
                    line(&cv, px, py, x, y, 2, c->p[2 + s]);
                else
                    dot(&cv, x, y, 2, c->p[2 + s]);
                px = x;
                py = y;
            }
        }
        gfx_push(c->x, c->y + top, w, cv.h, g_gfx_buf);
        hw_wdt_feed();
    }
}

/*
 * 表格: p0 字体, p1 文字色, p2 底色, p3 表头底色和分隔线色, p4 字符串最大字节数,
 * p5 可见行数 (含表头), p6 列数, p7~p9 第 1~3 列宽度 (最后一列占剩余)。
 * 变量: vp = 高亮的数据行 (1 起, 0 不高亮); vp+1 起是 GBK 字符串, 行用 0x0A 分隔, 列用 '|' 分隔,
 * 第一行是表头。
 */
static void draw_table(const ctrl_t *c)
{
    uint8_t s[TABLE_MAX];
    int n = 0, max = c->p[4] && c->p[4] < TABLE_MAX ? c->p[4] : TABLE_MAX;
    int rows = c->p[5] ? c->p[5] : 4, cols = c->p[6] ? c->p[6] : 1;
    int w = c->w, rh = c->h / rows, pos = 0, r, col, i, fh;
    int font = c->p[0], sel = vp_word(c->vp);

    if (rh < 8 || w > LCD_W || w * rh > GFX_BUF_PIXELS || cols > 4)
        return;
    fh = font < g_n_fonts ? g_fonts[font].h : 0;
    n = vp_decode(c->vp + 1, max, s);
    for (r = 0; r < rows; r++) {
        uint16_t bg = r == 0 ? c->p[3] : (r == sel ? 0x2B5D : c->p[2]);
        int x = 0;

        for (i = 0; i < w * rh; i++)
            g_gfx_buf[i] = bg;
        for (col = 0; col < cols; col++) {
            int cw = col == cols - 1 ? w - x : c->p[7 + col], len = 0, j, y;

            if (x >= w)
                break;
            while (pos + len < n && s[pos + len] != '|' && s[pos + len] != '\n')
                len++;
            if (col) {                          /* 先铺本格, 盖掉左边超长的文字 */
                for (y = 0; y < rh; y++) {
                    for (j = x; j < w; j++)
                        g_gfx_buf[y * w + j] = bg;
                    g_gfx_buf[y * w + x] = c->p[3];
                }
            }
            gfx_text_draw(font, s + pos, len, g_gfx_buf, w, rh, x + 6, (rh - fh) / 2, c->p[1]);
            pos += len;
            if (pos < n && s[pos] == '|')
                pos++;
            x += cw;
        }
        while (pos < n && s[pos] != '\n')      /* 多出来的列丢掉 */
            pos++;
        if (pos < n)
            pos++;
        for (i = 0; i < w; i++)
            g_gfx_buf[(rh - 1) * w + i] = c->p[3];
        gfx_push(c->x, c->y + r * rh, w, rh, g_gfx_buf);
        hw_wdt_feed();
    }
}

/* ---------------- 绘图 (迪文基本图形指令) ---------------- */

static void fill_rect(const canvas_t *cv, int x0, int y0, int x1, int y1, uint16_t color, int xorop)
{
    int x, y;

    y0 -= cv->y0;
    y1 -= cv->y0;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= cv->w) x1 = cv->w - 1;
    if (y1 >= cv->h) y1 = cv->h - 1;
    for (y = y0; y <= y1; y++)
        for (x = x0; x <= x1; x++) {
            if (xorop)
                g_gfx_buf[y * cv->w + x] ^= color;
            else
                g_gfx_buf[y * cv->w + x] = color;
        }
}

static void ellipse(const canvas_t *cv, int cx, int cy, int a, int b, uint16_t color)
{
    int n = 4 * (a > b ? a : b) + 8, i, px = cx + a, py = cy;

    if (a <= 0 || b <= 0 || a > 1000 || b > 1000 || cy + b < cv->y0 || cy - b >= cv->y0 + cv->h)
        return;
    if (n > 720)
        n = 720;
    for (i = 1; i <= n; i++) {
        float t = i * 6.2831853f / n;
        int x = cx + (int)floorf(a * cosf(t) + 0.5f), y = cy + (int)floorf(b * sinf(t) + 0.5f);

        line(cv, px, py, x, y, 1, color);
        px = x;
        py = y;
    }
}

/* 坐标限制一下, 错误的指令不会让画线循环跑很久 */
static int coord(uint16_t v, int origin)
{
    int k = (int16_t)v;

    if (k < -2000) k = -2000;
    if (k > 2000) k = 2000;
    return k - origin;
}

/*
 * 指令: 命令字, 数据包个数 n, 数据...; 可以连着写多条, 0xFF00 结束。坐标是屏幕绝对坐标。
 * 每包第一个坐标的高字节是 0xFF 时结束, 0xFE 时跳过这一包。
 */
static void graph_replay(const ctrl_t *c, const canvas_t *cv, int max)
{
    uint32_t p = c->vp, end = (uint32_t)c->vp + max;
    int ox = c->x, oy = c->y;

#define W(k)    vp_word((uint16_t)(p + (k)))
#define X(k)    coord(W(k), ox)
#define Y(k)    coord(W(k), oy)
    while (p + 2 <= end) {
        uint16_t cmd = W(0), color = 0;
        int n = W(1), i, len, first = 0, px = 0, py = 0, have = 0;

        p += 2;
        switch (cmd) {
        case 0x0001: len = 3; break;                            /* 点: x y 色 */
        case 0x0002: len = 2; color = W(0); first = 1; n++; break;  /* 折线: 色, n+1 个点 */
        case 0x0003: case 0x0004: case 0x000D: len = 5; break;  /* 框 填充框 异或框 */
        case 0x0005: len = 4; break;                            /* 圆: x y r 色 */
        case 0x0009: len = 3; color = W(0); first = 1; break;   /* 竖线: 色, x y0 y1 */
        case 0x000A: len = 4; color = W(0); first = 1; break;   /* 线段: 色, x0 y0 x1 y1 */
        case 0x0011: len = 5; break;                            /* 椭圆: x y a b 色 */
        default:     return;
        }
        p += first;
        for (i = 0; i < n; i++, p += len) {
            uint8_t hi = W(0) >> 8;

            if (p + len > end || hi == 0xFF)
                return;
            if (hi == 0xFE)
                continue;
            switch (cmd) {
            case 0x0001:
                dot(cv, X(0), Y(1), 1, W(2));
                break;
            case 0x0002:
                if (have)
                    line(cv, px, py, X(0), Y(1), 1, color);
                px = X(0);
                py = Y(1);
                have = 1;
                break;
            case 0x0003:
                line(cv, X(0), Y(1), X(2), Y(1), 1, W(4));
                line(cv, X(2), Y(1), X(2), Y(3), 1, W(4));
                line(cv, X(2), Y(3), X(0), Y(3), 1, W(4));
                line(cv, X(0), Y(3), X(0), Y(1), 1, W(4));
                break;
            case 0x0004:
                fill_rect(cv, X(0), Y(1), X(2), Y(3), W(4), 0);
                break;
            case 0x000D:
                fill_rect(cv, X(0), Y(1), X(2), Y(3), W(4), 1);
                break;
            case 0x0005:
                ellipse(cv, X(0), Y(1), (int16_t)W(2), (int16_t)W(2), W(3));
                break;
            case 0x0009:
                line(cv, X(0), Y(1), X(0), Y(2), 1, color);
                break;
            case 0x000A:
                line(cv, X(0), Y(1), X(2), Y(3), 1, color);
                break;
            case 0x0011:
                ellipse(cv, X(0), Y(1), (int16_t)W(2), (int16_t)W(3), W(4));
                break;
            }
            hw_wdt_feed();
        }
    }
#undef W
#undef X
#undef Y
}

static int graph_words(const ctrl_t *c)
{
    return c->p[0] ? c->p[0] : GRAPH_MAX;
}

/* 控件可能大于缓冲区, 分横条: 每条铺背景后把全部指令重放一遍 */
static void draw_graph(const ctrl_t *c)
{
    int w = c->w, h = c->h, top, rows;
    canvas_t cv;

    if (w < 1 || h < 1 || w > LCD_W)
        return;
    rows = GFX_BUF_PIXELS / w;
    for (top = 0; top < h; top += rows) {
        cv.w = w;
        cv.h = h - top < rows ? h - top : rows;
        cv.y0 = top;
        gfx_bg_region(cur_bg(), c->x, c->y + top, w, cv.h, g_gfx_buf);
        graph_replay(c, &cv, graph_words(c));
        gfx_push(c->x, c->y + top, w, cv.h, g_gfx_buf);
        hw_wdt_feed();
    }
}

/* 二维码: p0 深色, p1 浅色, p2 纠错级别 0~3, p3 最大字节数。内容按原始字节编码 */
static void draw_qr(const ctrl_t *c)
{
    static uint8_t qr[qrcodegen_BUFFER_LEN_FOR_VERSION(QR_VERSION_MAX)];
    static uint8_t tmp[qrcodegen_BUFFER_LEN_FOR_VERSION(QR_VERSION_MAX)];
    int max = c->p[3] ? c->p[3] : 200, n = 0, size, scale, x, y, org;

    if (max > 213)
        max = 213;
    while (n < max) {
        uint8_t b = vp_byte(c->vp, n);

        if (b == 0 || b == 0xFF)
            break;
        tmp[n++] = b;
    }
    gfx_fill(c->x, c->y, c->w, c->w, c->p[1]);
    if (!n || !qrcodegen_encodeBinary(tmp, n, qr, (enum qrcodegen_Ecc)(c->p[2] & 3), 1, QR_VERSION_MAX,
                                      qrcodegen_Mask_0, true))
        return;
    size = qrcodegen_getSize(qr);
    scale = c->w / (size + 4);                  /* 四周至少留 2 个模块的空白 */
    if (!scale)
        return;
    org = (c->w - scale * size) / 2;
    for (y = 0; y < size; y++) {
        for (x = 0; x < size; x++)
            if (qrcodegen_getModule(qr, x, y))
                gfx_fill(c->x + org + x * scale, c->y + org + y * scale, scale, scale, c->p[0]);
        hw_wdt_feed();
    }
}

/* 实心框: p0 填充色, p1 边框色, p2 边框粗细 */
static void draw_panel(const ctrl_t *c)
{
    int t = c->p[2], x = c->x, y = c->y, w = c->w, h = c->h;

    if (2 * t > w || 2 * t > h)
        t = 0;
    gfx_fill(x, y, w, t, c->p[1]);
    gfx_fill(x, y + h - t, w, t, c->p[1]);
    gfx_fill(x, y + t, t, h - 2 * t, c->p[1]);
    gfx_fill(x + w - t, y + t, t, h - 2 * t, c->p[1]);
    gfx_fill(x + t, y + t, w - 2 * t, h - 2 * t, c->p[0]);
}

static void anim_frame_draw(int i)
{
    const ctrl_t *c = &pc[i];

    if (c->p[0] + anim_frame[i] < g_n_images)
        gfx_image(&g_images[c->p[0] + anim_frame[i]], c->x, c->y, cur_bg());
}

static void draw_ctrl(int i)
{
    const ctrl_t *c = &pc[i];

    if (!visible(i))
        return;
    set_bg(i);
    switch (c->type) {
    case CT_GRAPH: draw_graph(c); break;
    case CT_QR:    draw_qr(c); break;
    case CT_PANEL: draw_panel(c); break;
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
    case CT_GAUGE: draw_gauge(c); break;
    case CT_CHART: draw_chart(c); break;
    case CT_TABLE: draw_table(c); break;
    case CT_SCROLL:
        anim_frame[i] = 0;                  /* 内容变了就从头滚 */
        anim_next[i] = g_ms;
        scroll_step(i);
        break;
    case CT_RECT:  gfx_fill(c->x, c->y, c->w, c->h, vp_word(c->vp)); break;
    case CT_IMAGE:
        if (c->p[0] < g_n_images)
            gfx_image(&g_images[c->p[0]], c->x, c->y, cur_bg());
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
        return (text_max(c) + 1) / 2;
    if (c->type == CT_NUM && (c->p[6] == 2 || c->p[6] == 3))
        return 2;
    if (c->type == CT_CHART)
        return c->p[6] > 1 ? 2 : 1;
    if (c->type == CT_TABLE)
        return 1 + ((c->p[4] && c->p[4] < TABLE_MAX ? c->p[4] : TABLE_MAX) + 1) / 2;
    if (c->type == CT_GRAPH)
        return graph_words(c);
    if (c->type == CT_QR)
        return ((c->p[3] ? c->p[3] : 200) + 1) / 2;
    return 1;
}

/* ---------------- 描述指针 (SP) ---------------- */
/*
 * 布局兼容迪文: +0 变量地址, +1 X, +2 Y;
 * 数字 (迪文 0x10): +3 颜色, +4 字号 (低字节 = 字宽点数), +5 对齐:整数位, +6 小数位:数据类型
 * 文本 (迪文 0x11, 静态文本和滚动文字相同): +3 颜色, +4~+7 文本框 Xs Ys Xe Ye, +8 最大字节数, +10 字宽:字高
 * 其他控件: +3 主颜色, +4 宽, +5 高
 * 不在屏内的坐标 = 隐藏。
 */
static int is_text(int type)
{
    return type == CT_TEXT || type == CT_LABEL || type == CT_SCROLL;
}

static int sp_valid(uint16_t sp)
{
    return sp >= VP_BASE && (uint32_t)sp + SP_WORDS <= (uint32_t)VP_BASE + VP_WORDS;
}

/* 主颜色存在哪个参数里, -1 = 没有 */
static int color_param(int type)
{
    switch (type) {
    case CT_TEXT: case CT_NUM: case CT_LABEL: case CT_SCROLL: case CT_TABLE: return 1;
    case CT_BAR: case CT_ARC: case CT_GAUGE: case CT_CHART: return 2;
    case CT_LED: case CT_SWITCH: case CT_QR: case CT_PANEL: return 0;
    }
    return -1;
}

static int font_by_height(int h, int cur)
{
    int i, best = cur, err = 1000;

    for (i = 0; i < g_n_fonts; i++) {
        int e = g_fonts[i].h > h ? g_fonts[i].h - h : h - g_fonts[i].h;

        if (e < err) {
            err = e;
            best = i;
        }
    }
    return best;
}

static int font_height(int font)
{
    return font < g_n_fonts ? g_fonts[font].h : 0;
}

static const uint8_t num_to_dgus[6] = { 0, 5, 1, 6, 2, 3 };     /* 本机类型 -> 迪文类型 */
static const uint8_t dgus_to_num[7] = { 0, 2, 4, 5, 0, 1, 3 };
static const uint8_t align_swap[4] = { 0, 2, 1, 0 };            /* 迪文: 1 右 2 中; 本机: 1 中 2 右 */

/* 资源加载后, 按控件原始属性填好描述指针区 */
static void sp_init(const ctrl_t *c, uint16_t sp)
{
    uint16_t *w;
    int k = color_param(c->type);

    if (!sp_valid(sp))
        return;
    w = &g_vp[sp - VP_BASE];
    memset(w, 0, SP_WORDS * sizeof(w[0]));
    w[0] = c->vp;
    w[1] = c->x;
    w[2] = c->y;
    w[3] = k < 0 ? 0 : c->p[k];
    if (is_text(c->type)) {
        int h = font_height(c->p[0]);

        w[4] = c->x;
        w[5] = c->y;
        w[6] = c->x + c->w - 1;
        w[7] = c->y + c->h - 1;
        w[8] = text_max(c);
        w[10] = ((h / 2) << 8) | h;
    } else if (c->type == CT_NUM) {
        w[4] = font_height(c->p[0]) / 2;
        w[5] = (align_swap[c->p[3] & 3] << 8) | (c->p[4] & 0xFF);
        w[6] = (c->p[5] << 8) | num_to_dgus[c->p[6] < 6 ? c->p[6] : 0];
    } else {
        w[4] = c->w;
        w[5] = c->h;
    }
}

static void sp_apply(ctrl_t *c, uint16_t sp)
{
    int k = color_param(c->type);
    const uint16_t *w;

    if (!sp_valid(sp))
        return;
    w = &g_vp[sp - VP_BASE];
    c->vp = c->type == CT_LABEL || c->type == CT_IMAGE || c->type == CT_PANEL ? 0 : w[0];
    c->x = w[1];
    c->y = w[2];
    if (k >= 0)
        c->p[k] = w[3];
    if (is_text(c->type)) {
        int tw = (int)w[6] - w[4] + 1, th = (int)w[7] - w[5] + 1;

        c->w = tw > 0 && tw <= 1024 ? tw : 0;
        c->h = th > 0 && th <= 1024 ? th : 0;
        if (c->type != CT_LABEL && w[8])
            c->p[4] = w[8];
        c->p[0] = font_by_height(w[10] & 0xFF, c->p[0]);
    } else if (c->type == CT_NUM) {
        c->p[0] = font_by_height((w[4] & 0xFF) * 2, c->p[0]);
        c->p[3] = align_swap[(w[5] >> 8) & 3];
        c->p[4] = w[5] & 0xFF;
        c->p[5] = (w[6] >> 8) > 9 ? 9 : w[6] >> 8;
        c->p[6] = dgus_to_num[(w[6] & 0xFF) < 7 ? (w[6] & 0xFF) : 0];
    } else if (c->type != CT_ICON && c->type != CT_ANIM && c->type != CT_IMAGE) {
        c->w = w[4] <= 1024 ? w[4] : 0;
        c->h = w[5] <= 1024 ? w[5] : 0;
    }
}

/* 主机只改了 X/Y 或只改了文本框时, 让两者保持一致 */
static void sp_sync(const ctrl_t *c, uint16_t sp, uint16_t addr, int nwords)
{
    uint16_t *w;
    int k;

    if (!is_text(c->type) || !sp_valid(sp))
        return;
    w = &g_vp[sp - VP_BASE];
    for (k = 0; k < 2; k++) {                   /* k = 0: 横向, 1: 纵向 */
        int pos = sp + 1 + k, box = sp + 4 + k;

        if (box >= addr && box < addr + nwords) {
            w[1 + k] = w[4 + k];                /* 写了文本框: 位置跟着走 */
        } else if (pos >= addr && pos < addr + nwords) {
            int d = (int)w[1 + k] - w[4 + k];   /* 写了位置: 文本框整体平移 */

            w[4 + k] += d;
            w[6 + k] += d;
        }
    }
}

/* ---------------- 页面与弹窗 ---------------- */

/* 装入一页的控件到 pc[first..], 返回个数 */
static int load_ctrls(uint16_t page, int first)
{
    int i, n = res_page_ctrls(page, pc + first, psp + first);

    for (i = first; i < first + n; i++) {
        sp_apply(&pc[i], psp[i]);
        anim_frame[i] = 0;
        anim_shown[i] = 0;
        anim_next[i] = g_ms;
        if (pc[i].type == CT_ANIM && pc[i].p[3] && pc[i].vp >= VP_BASE)
            g_vp[pc[i].vp - VP_BASE] = 1;       /* 自动播放 */
    }
    return n;
}

/* 恢复一块区域的背景, 再把压在上面的控件重画 */
static void repaint(int x0, int y0, int x1, int y1)
{
    int i;

    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > LCD_W) x1 = LCD_W;
    if (y1 > LCD_H) y1 = LCD_H;
    if (x0 >= x1 || y0 >= y1)
        return;
    s_bg = page_bg();
    g_gfx_solid = 0;
    restore_bg(x0, y0, x1 - x0, y1 - y0);
    for (i = 0; i < npc; i++) {
        if (overlaps(&pc[i], x0, y0, x1, y1)) {
            draw_ctrl(i);
            hw_wdt_feed();
        }
    }
}

void ui_popup_close(void)
{
    pop_until = 0;
    if (!popup_open())
        return;
    npc = nbase;
    repaint(pop_x0, pop_y0, pop_x1, pop_y1);
}

void ui_popup(uint16_t page, uint32_t ms)
{
    int i, n;

    ui_popup_close();
    if (page >= g_n_pages || !(n = load_ctrls(page, nbase)))
        return;
    npc = nbase + n;
    pop_x0 = pop_y0 = 0x7FFF;
    pop_x1 = pop_y1 = 0;
    pop_solid = 0;
    for (i = nbase; i < npc; i++) {             /* 弹窗范围 = 所有控件的外接矩形 */
        const ctrl_t *c = &pc[i];

        if (c->x < pop_x0) pop_x0 = c->x;
        if (c->y < pop_y0) pop_y0 = c->y;
        if (c->x + c->w > pop_x1) pop_x1 = c->x + c->w;
        if (c->y + c->h > pop_y1) pop_y1 = c->y + c->h;
        if (c->type == CT_PANEL && !pop_solid)
            pop_solid = c->p[0];
    }
    pop_until = ms ? (g_ms + ms) | 1 : 0;
    for (i = nbase; i < npc; i++) {
        draw_ctrl(i);
        hw_wdt_feed();
    }
}

/* ---------------- 对外接口 ---------------- */

void ui_res_loaded(void)
{
    uint16_t page;
    int i, s, n;

    nch = 0;
    npc = nbase = 0;
    for (page = 0; page < g_n_pages; page++) {
        n = res_page_ctrls(page, pc, psp);
        for (i = 0; i < n; i++) {
            sp_init(&pc[i], psp[i]);
            if (pc[i].type != CT_CHART)
                continue;
            for (s = 0; s < (pc[i].p[6] > 1 ? 2 : 1); s++) {
                if (chan_find(pc[i].vp + s) || nch >= CH_N)
                    continue;
                ch[nch].vp = pc[i].vp + s;
                ch[nch].head = ch[nch].count = 0;
                nch++;
            }
        }
        hw_wdt_feed();
    }
}

void ui_goto(uint16_t page)
{
    int i;

    if (page >= g_n_pages)
        return;
    g_page = page;
    pop_until = 0;
    npc = nbase = 0;
    npc = nbase = load_ctrls(page, 0);

    {
        uint16_t bg = g_pages[page].bg;
        int fit = bg < g_n_images && g_images[bg].w <= LCD_W && g_images[bg].h <= LCD_H;

        g_gfx_solid = 0;
        if (!fit || g_images[bg].w < LCD_W || g_images[bg].h < LCD_H || g_images[bg].fmt == IMG_ALPHA)
            gfx_fill(0, 0, LCD_W, LCD_H, 0);
        if (fit)
            gfx_image(&g_images[bg], 0, 0, 0xFFFF);
    }

    for (i = 0; i < npc; i++) {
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
    for (i = 0; i < nch; i++) {             /* 写到曲线变量就记一个点 */
        chan_t *k = &ch[i];

        if (k->vp >= addr && k->vp < addr + nwords) {
            k->v[k->head] = (int16_t)vp_word(k->vp);
            k->head = (k->head + 1) % CH_LEN;
            if (k->count < CH_LEN)
                k->count++;
        }
    }
    for (i = 0; i < npc; i++) {
        ctrl_t *c = &pc[i];

        if (psp[i] && psp[i] < addr + nwords && addr < psp[i] + SP_WORDS) {
            ctrl_t old = *c;

            sp_sync(c, psp[i], addr, nwords);
            sp_apply(c, psp[i]);
            if (memcmp(&old, c, sizeof(old)) != 0) {
                anim_frame[i] = 0;
                if (i >= nbase) {               /* 弹窗里的控件: 整个弹窗重画 */
                    int k;

                    for (k = nbase; k < npc; k++)
                        draw_ctrl(k);
                } else {                        /* 先擦掉原来的位置 */
                    repaint(old.x, old.y, old.x + old.w, old.y + old.h);
                    draw_ctrl(i);
                }
                continue;
            }
        }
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

    if (pop_until && (int32_t)(g_ms - pop_until) >= 0)
        ui_popup_close();
    for (i = 0; i < npc; i++) {
        const ctrl_t *c = &pc[i];

        if ((int32_t)(g_ms - anim_next[i]) < 0 || !visible(i))
            continue;
        set_bg(i);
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
    npc = nbase = 0;
    pop_until = 0;
    gfx_fill(0, 0, LCD_W, LCD_H, 0x0000);
    gfx_builtin_text(16, 40, l1, 2, 0xF800, 0x0000);
    gfx_builtin_text(16, 100, l2, 1, 0xFFFF, 0x0000);
    gfx_builtin_text(16, 130, l3, 1, 0xFFFF, 0x0000);
}
