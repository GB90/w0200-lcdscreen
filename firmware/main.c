/*
 * 兼容迪文 DGUS II 串口帧的串口屏固件 (无触摸)
 * AT32F403ACCT7 + ST7789 320x240 + 16MB SPI Flash
 */
#include "hw.h"
#include "res.h"
#include "ui.h"
#include "proto.h"

#define APP_ADDR        0x08004000u

/* 提示页最后一行: "NO RESOURCE  CODE n", n 是资源错误码 */
static void res_prompt(char *out, int err)
{
    static const char t[] = "NO RESOURCE  CODE ";
    int i;

    for (i = 0; t[i]; i++)
        out[i] = t[i];
    out[i++] = '0' + (err % 10);
    out[i] = 0;
}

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
        ui_error_screen("SPI Flash 异常", "未检测到 SPI Flash", "请检查硬件");
    } else {
        g_self.res_err = res_load();
        if (g_self.res_err == RES_OK) {
            g_self.flags |= ST_RES_OK;
            ui_res_loaded();
            ui_goto(g_default_page);
        } else {
            res_prompt(l3, g_self.res_err);
            ui_error_screen("未找到资源文件", "请用一键烧录软件烧录资源文件", l3);
        }
    }
    hw_backlight(proto_brightness());

    for (;;) {
        hw_wdt_feed();
        proto_poll();
        ui_tick();
    }
}
