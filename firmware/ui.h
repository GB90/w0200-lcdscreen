#ifndef UI_H
#define UI_H

#include <stdint.h>

#define VP_BASE         0x1000          /* 用户变量区: VP 0x1000 ~ 0xFFFF, 与迪文一致 */
#define VP_WORDS        0xF000

extern uint16_t g_vp[VP_WORDS];
extern uint16_t g_page;

void ui_res_loaded(void);               /* 资源 (重新) 加载后调用: 清空曲线记录 */
void ui_goto(uint16_t page);
void ui_vp_write(uint16_t addr, const uint8_t *bytes, int nwords);     /* 高字节在前 */
void ui_vp_read(uint16_t addr, uint8_t *out, int nwords);
void ui_tick(void);
void ui_redraw(void);                   /* 整页重画 */
void ui_popup(uint16_t page, uint32_t ms);      /* 把某页的控件叠加显示, ms = 0 不自动关 */
void ui_popup_close(void);
void ui_error_screen(const char *l1, const char *l2, const char *l3);

#endif
