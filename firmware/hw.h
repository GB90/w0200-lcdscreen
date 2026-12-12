/*
 * 硬件层: 时钟、GPIO、LCD(ST7789 8位并口)、SPI Flash、看门狗、背光
 *
 * LCD:  D0~D7=PA0~PA7  CS=PB3  RST=PB4  DC=PB5  WR=PB8  RD=PB9  背光=PA10(TMR1_CH3)
 * Flash: CS=PA8  SCK=PB13  MISO=PB14  MOSI=PB15  (SPI2)
 * 串口:  USART3  TX=PB10  RX=PB11
 */
#ifndef HW_H
#define HW_H

#include <stdint.h>

#define REG(a)          (*(volatile uint32_t *)(a))

#define FW_VERSION      0x0100          /* 1.00 */

#define CPU_HZ          120000000u
#define APB1_HZ         60000000u
/* 屏幕宽高随旋转方向变化 (lcd_set_rotation) */
extern int g_lcd_w, g_lcd_h;
#define LCD_W           g_lcd_w
#define LCD_H           g_lcd_h

/* SPI Flash 布局 */
#define FLASH_SIZE      0x01000000u     /* 16MB */
#define RES_BASE        0x00C00000u     /* 资源区: 12MB 起 */
#define RES_MAX         0x003FF000u     /* 资源区最大 4MB-4KB */
#define CFG_ADDR        0x00FFF000u     /* 最后一个 4KB 扇区放配置 */

/* ---- GPIO 寄存器 ---- */
#define GPIOA_SCR       REG(0x40010810)
#define GPIOA_CLR       REG(0x40010814)
#define GPIOA_IDT       REG(0x40010808)
#define GPIOA_CFGLR     REG(0x40010800)
#define GPIOB_SCR       REG(0x40010C10)
#define GPIOB_CLR       REG(0x40010C14)

#define LCD_CS          (1u << 3)       /* PB */
#define LCD_RST         (1u << 4)
#define LCD_DC          (1u << 5)
#define LCD_WR          (1u << 8)
#define LCD_RD          (1u << 9)

extern volatile uint32_t g_ms;

void     hw_init(void);
void     hw_delay_ms(uint32_t ms);
void     hw_reset(void);
void     hw_wdt_start(void);
static inline void hw_wdt_feed(void) { REG(0x40003000) = 0xAAAA; }
void     hw_backlight(uint32_t percent);        /* 0~100 */

/* ---- LCD ---- */
uint32_t lcd_init(void);                        /* 返回 RDDID 读到的 ID */
void     lcd_set_rotation(int r);               /* 0~3 = 0/90/180/270 度, 之后要整屏重画 */
void     lcd_window(int x, int y, int w, int h);
void     lcd_begin_pixels(void);                /* 发 0x2C, 之后连续 lcd_px */
uint16_t lcd_read_pixel(int x, int y);

static inline void lcd_wr(uint8_t v)
{
    GPIOA_SCR = ((uint32_t)(uint8_t)~v << 16) | v;
    GPIOB_CLR = LCD_WR;
    GPIOB_SCR = LCD_WR;
}
static inline void lcd_px(uint16_t c) { lcd_wr(c >> 8); lcd_wr((uint8_t)c); }
static inline void lcd_end(void)      { GPIOB_SCR = LCD_CS; }

/* ---- SPI Flash ---- */
uint32_t flash_jedec(void);
void     flash_read(uint32_t addr, void *buf, uint32_t len);
void     flash_stream_begin(uint32_t addr);
void     flash_stream_end(void);
int      flash_erase_sector(uint32_t addr);                     /* 0 = 成功 */
int      flash_write(uint32_t addr, const uint8_t *d, uint32_t len);
uint32_t crc32_update(uint32_t crc, const uint8_t *d, uint32_t len);
uint32_t flash_crc32(uint32_t addr, uint32_t len);

#define SPI2_STS        REG(0x40003808)
#define SPI2_DT         REG(0x4000380C)
static inline uint8_t flash_next(void)
{
    while (!(SPI2_STS & 2)) { }
    SPI2_DT = 0xFF;
    while (!(SPI2_STS & 1)) { }
    return (uint8_t)SPI2_DT;
}

#endif
