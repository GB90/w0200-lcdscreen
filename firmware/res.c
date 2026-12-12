#include "res.h"
#include <string.h>

typedef struct {
    char     magic[4];          /* "LRES" */
    uint16_t format;            /* 1 */
    uint16_t version;           /* 资源版本号, 由用户在工程里指定 */
    uint32_t total_size;
    uint32_t body_crc32;        /* 4096 ~ total_size 的 CRC32 */
    uint16_t n_pages, n_ctrl, n_images, n_fonts;
    uint32_t off_pages, off_ctrl, off_images, off_fonts;
    uint16_t default_page, flags;
    uint32_t off_sp;            /* 每个控件一个 u16 描述指针地址, 0 = 没有这一段 */
    uint32_t off_u2g;           /* u32 个数 + {unicode, gbk} 按 unicode 排序, 0 = 没有 */
} res_hdr_t;

uint16_t g_n_pages, g_n_images, g_n_fonts, g_n_ctrl;
uint16_t g_default_page, g_res_version;
uint32_t g_res_size;
page_t   g_pages[MAX_PAGES];
img_t    g_images[MAX_IMAGES];
font_t   g_fonts[MAX_FONTS];

static uint32_t s_off_ctrl, s_off_sp, s_off_u2g, s_n_u2g;

int res_load(void)
{
    res_hdr_t h;
    uint32_t i;

    g_n_pages = g_n_images = g_n_fonts = g_n_ctrl = 0;

    flash_read(RES_BASE, &h, sizeof(h));
    if (memcmp(h.magic, "LRES", 4) != 0)
        return RES_NOMAGIC;
    if (h.format != 1 || h.total_size < 4096 || h.total_size > RES_MAX ||
        h.n_pages == 0 || h.n_pages > MAX_PAGES || h.n_images > MAX_IMAGES ||
        h.n_fonts > MAX_FONTS || h.n_ctrl > 4096 ||
        h.off_pages >= h.total_size || h.off_ctrl >= h.total_size ||
        h.off_images >= h.total_size || h.off_fonts >= h.total_size ||
        h.off_sp >= h.total_size || h.off_u2g >= h.total_size ||
        h.default_page >= h.n_pages)
        return RES_BADHDR;

    flash_read(RES_BASE + h.off_pages, g_pages, h.n_pages * sizeof(page_t));
    if (h.n_images)
        flash_read(RES_BASE + h.off_images, g_images, h.n_images * sizeof(img_t));
    for (i = 0; i < h.n_images; i++)
        g_images[i].off += RES_BASE;

    if (h.n_fonts)
        flash_read(RES_BASE + h.off_fonts, g_fonts, h.n_fonts * sizeof(font_t));
    for (i = 0; i < h.n_fonts; i++) {
        if (g_fonts[i].nglyph > MAX_GLYPHS)
            return RES_BADHDR;
        g_fonts[i].off += RES_BASE;
    }

    s_off_sp = h.off_sp ? RES_BASE + h.off_sp : 0;
    s_off_u2g = 0;
    if (h.off_u2g) {
        flash_read(RES_BASE + h.off_u2g, &s_n_u2g, 4);
        if (s_n_u2g <= 24000)
            s_off_u2g = RES_BASE + h.off_u2g + 4;
    }

    s_off_ctrl = RES_BASE + h.off_ctrl;
    g_n_ctrl = h.n_ctrl;
    g_n_pages = h.n_pages;
    g_n_images = h.n_images;
    g_n_fonts = h.n_fonts;
    g_default_page = h.default_page;
    g_res_version = h.version;
    g_res_size = h.total_size;
    return RES_OK;
}

int res_page_ctrls(uint16_t page, ctrl_t *out, uint16_t *sp)
{
    const page_t *p;
    int n;

    if (page >= g_n_pages)
        return 0;
    p = &g_pages[page];
    n = p->n > MAX_PAGE_CTRLS ? MAX_PAGE_CTRLS : p->n;
    if (n == 0 || p->first + n > g_n_ctrl)
        return 0;
    flash_read(s_off_ctrl + p->first * sizeof(ctrl_t), out, n * sizeof(ctrl_t));
    if (s_off_sp)
        flash_read(s_off_sp + p->first * 2u, sp, n * 2u);
    else
        memset(sp, 0, n * 2u);
    return n;
}

uint16_t res_u2g(uint16_t unicode)
{
    int lo = 0, hi = (int)s_n_u2g - 1;

    if (unicode < 0x80)
        return unicode;
    while (s_off_u2g && lo <= hi) {
        int mid = (lo + hi) >> 1;
        uint16_t e[2];

        flash_read(s_off_u2g + mid * 4u, e, 4);
        if (e[0] == unicode)
            return e[1];
        if (e[0] < unicode)
            lo = mid + 1;
        else
            hi = mid - 1;
    }
    return '?';
}
