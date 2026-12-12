/*
 * 资源包 (SPI Flash 12MB 处, 格式见 docs\resource_format.md)
 * 所有多字节数据小端; 偏移量相对于资源区起点 RES_BASE。
 */
#ifndef RES_H
#define RES_H

#include <stdint.h>
#include "hw.h"

#define MAX_PAGES       256
#define MAX_IMAGES      1024
#define MAX_FONTS       4
#define MAX_GLYPHS      24000           /* 够放整个 GBK */
#define MAX_PAGE_CTRLS  64

/* 图片编码 */
#define IMG_RAW         0       /* RGB565 小端, 逐行 */
#define IMG_RLE         1       /* 行索引 + 行程编码, 见 resource_format.md */
#define IMG_ALPHA       2       /* 每像素 3 字节: RGB565 小端 + 透明度 */
#define IMG_JPEG        3       /* 基线 JPEG 原文件 */

#define PAGE_POPUP      1       /* page_t.flags: 这一页只用作弹窗 */

typedef struct {
    uint32_t off;               /* 加载后变成 Flash 绝对地址 */
    uint16_t w, h;
    uint8_t  fmt;
    uint8_t  pad[3];
} img_t;

typedef struct {
    uint16_t bg;                /* 背景图编号, 0xFFFF = 纯黑 */
    uint16_t first, n;          /* 控件起止 */
    uint16_t flags;
} page_t;

typedef struct {
    uint8_t  type;
    uint8_t  flags;
    uint16_t vp;
    uint16_t x, y, w, h;
    uint16_t p[10];
} ctrl_t;

typedef struct {
    uint32_t off;               /* 加载后变成 Flash 绝对地址 */
    uint16_t nglyph;
    uint8_t  h;                 /* 字高 (像素) */
    uint8_t  pad;
} font_t;

/* 控件类型 */
#define CT_TEXT         1
#define CT_NUM          2
#define CT_ICON         3
#define CT_BAR          4
#define CT_ANIM         5
#define CT_RECT         6
#define CT_IMAGE        7
#define CT_LABEL        8       /* 静态文本, 字符串在资源包里 */
#define CT_LED          9       /* 指示灯: 0 灭 1 亮 2 闪 */
#define CT_SWITCH       10      /* 开关状态: 0 关 非0 开 */
#define CT_ARC          11      /* 圆弧进度 */
#define CT_SCROLL       12      /* 横向滚动文字 */
#define CT_GAUGE        13      /* 指针仪表 */
#define CT_CHART        14      /* 实时曲线, 每写一次变量加一个点 */
#define CT_TABLE        15      /* 表格 / 列表, 首字是高亮行号, 之后是字符串 */
#define CT_GRAPH        16      /* 绘图: 变量区里是迪文基本图形指令 */
#define CT_QR           17      /* 二维码 */
#define CT_PANEL        18      /* 实心框, 用作弹窗底板 */

/* 加载结果 */
#define RES_OK          0
#define RES_NOFLASH     1
#define RES_NOMAGIC     2
#define RES_BADHDR      3

extern uint16_t g_n_pages, g_n_images, g_n_fonts;
extern uint16_t g_default_page, g_res_version;
extern uint32_t g_res_size;
extern page_t   g_pages[MAX_PAGES];
extern img_t    g_images[MAX_IMAGES];
extern font_t   g_fonts[MAX_FONTS];

int  res_load(void);
/* 返回控件个数; sp[] 是各控件的描述指针地址, 0 = 没有 */
int  res_page_ctrls(uint16_t page, ctrl_t *out, uint16_t *sp);
uint16_t res_u2g(uint16_t unicode);                     /* Unicode -> GBK, 字库里没有返回 '?' */

#endif
