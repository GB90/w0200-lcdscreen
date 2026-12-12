/*
 * 兼容迪文 DGUS II 串口帧的串口屏固件 (无触摸)
 * AT32F403ACCT7 + ST7789 320x240 + 16MB SPI Flash
 */
#include "hw.h"
#include "res.h"
#include "ui.h"
#include "proto.h"

#define APP_ADDR        0x08004000u

int main(void)
{
    char l3[32];

    REG(0xE000ED08) = APP_ADDR;         /* 向量表跟着应用走 (前面是 bootloader) */
    hw_init();
    hw_wdt_start();

    g_self.lcd_id = lcd_init();
    if (g_self.lcd_id != 0 && g_self.lcd_id != 0xFFFFFF && g_self.lcd_id != 0xFFFFFFu >> 8)
        g_self.flags |= ST_LCD_OK;
    g_self.jedec = flash_jedec();
    if (g_self.jedec != 0 && g_self.jedec != 0xFFFFFF)
        g_self.flags |= ST_FLASH_OK;

    proto_init();                       /* 读配置, 启动串口 */
    lcd_set_rotation(proto_rotation());

    if (!(g_self.flags & ST_FLASH_OK)) {
        g_self.res_err = 0x100;
        ui_error_screen("FLASH ERROR", "SPI FLASH NOT FOUND", "CHECK HARDWARE");
    } else {
        g_self.res_err = res_load();
        if (g_self.res_err == RES_OK) {
            g_self.flags |= ST_RES_OK;
            ui_res_loaded();
            ui_goto(g_default_page);
        } else {
            l3[0] = 'C'; l3[1] = 'O'; l3[2] = 'D'; l3[3] = 'E'; l3[4] = ' ';
            l3[5] = '0' + g_self.res_err; l3[6] = 0;
            ui_error_screen("NO RESOURCE", "UPLOAD RES.BIN VIA UART3", l3);
        }
    }
    hw_backlight(proto_brightness());

    for (;;) {
        hw_wdt_feed();
        proto_poll();
        ui_tick();
    }
}
