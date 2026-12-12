#ifndef GFX_H
#define GFX_H

#include <stdint.h>
#include "res.h"

#define GFX_BUF_PIXELS  16384           /* 32KB 绘图缓冲 */
extern uint16_t g_gfx_buf[GFX_BUF_PIXELS];

void gfx_fill(int x, int y, int w, int h, uint16_t color);
void gfx_push(int x, int y, int w, int h, const uint16_t *buf);

extern uint16_t g_gfx_solid;

/* 图片: 直接从 Flash 解码送屏 / 解码一块区域到内存。
   bg 是透明图片下面的背景图; 透明图片解到内存时叠在 dst 原有内容上 */
void gfx_image(const img_t *im, int x, int y, uint16_t bg);
void gfx_image_region(const img_t *im, int sx, int sy, int w, int h, uint16_t *dst);

/* 用页面背景恢复一块区域 (bg 为 0xFFFF 时填 g_gfx_solid), 结果写入 dst */
void gfx_bg_region(uint16_t bg, int x, int y, int w, int h, uint16_t *dst);

/* 文本 (GBK / ASCII): 把字符串画进 dst (宽 bw, 高 bh) 的 (x0,y0) 处 */
int  gfx_text_width(int font, const uint8_t *s, int n);
void gfx_text_draw(int font, const uint8_t *s, int n, uint16_t *dst, int bw, int bh,
                   int x0, int y0, uint16_t fg);

/* 内置 8x16 英文字体, 只用于错误提示 */
void gfx_builtin_text(int x, int y, const char *s, int scale, uint16_t fg, uint16_t bg);

#endif
