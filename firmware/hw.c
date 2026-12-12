#include "hw.h"

#define CRM_CTRL        REG(0x40021000)
#define CRM_CFG         REG(0x40021004)
#define CRM_APB2EN      REG(0x40021018)
#define CRM_APB1EN      REG(0x4002101C)
#define CRM_MISC3       REG(0x40021054)
#define IOMUX_REMAP     REG(0x40010004)

#define GPIOA_CFGHR     REG(0x40010804)
#define GPIOB_CFGLR     REG(0x40010C00)
#define GPIOB_CFGHR     REG(0x40010C04)

#define SPI2_CTRL1      REG(0x40003800)

#define TMR1_CTRL1      REG(0x40012C00)
#define TMR1_SWEVT      REG(0x40012C14)
#define TMR1_CM2        REG(0x40012C1C)
#define TMR1_CCTRL      REG(0x40012C20)
#define TMR1_DIV        REG(0x40012C28)
#define TMR1_PR         REG(0x40012C2C)
#define TMR1_C3DT       REG(0x40012C3C)
#define TMR1_BRK        REG(0x40012C44)

#define WDT_CMD         REG(0x40003000)
#define WDT_DIV         REG(0x40003004)
#define WDT_RLD         REG(0x40003008)
#define DEBUG_CTRL      REG(0xE0042004)

#define FLASH_CS        (1u << 8)       /* PA8 */
#define PWM_PERIOD      6000u           /* 120MHz / 6000 = 20kHz */

volatile uint32_t g_ms;

void SysTick_Handler(void) { g_ms++; }

void hw_delay_ms(uint32_t ms)
{
    uint32_t t = g_ms;

    while (g_ms - t < ms)
        hw_wdt_feed();
}

void hw_reset(void)
{
    REG(0xE000ED0C) = 0x05FA0004;       /* AIRCR.SYSRESETREQ */
    for (;;) { }
}

void hw_wdt_start(void)
{
    WDT_CMD = 0x5555;
    WDT_DIV = 4;                        /* /64 */
    WDT_RLD = 2500;                     /* 约 4 秒 */
    WDT_CMD = 0xAAAA;
    WDT_CMD = 0xCCCC;
    DEBUG_CTRL |= (1u << 8) | (1u << 9);    /* 调试停住内核时看门狗也暂停 */
}

/* ---------------- 初始化 ---------------- */

static void clock_init(void)
{
    /* PLL = HICK(4MHz) x 30 = 120MHz; AHB 120, APB1 60, APB2 60 */
    CRM_MISC3 |= 3u << 4;               /* 自动升压, 108MHz 以上必须 */
    CRM_CFG = (1u << 31) | (1u << 29) | (12u << 18) | (4u << 11) | (4u << 8);
    CRM_CTRL |= 1u << 24;
    while (!(CRM_CTRL & (1u << 25))) { }
    CRM_CFG |= 2u;
    while (((CRM_CFG >> 2) & 3u) != 2u) { }

    REG(0xE000E014) = CPU_HZ / 1000 - 1;    /* SysTick 1ms */
    REG(0xE000E018) = 0;
    REG(0xE000E010) = 7;
}

static void gpio_init(void)
{
    CRM_APB2EN |= (1u << 0) | (1u << 2) | (1u << 3) | (1u << 11);  /* IOMUX GPIOA GPIOB TMR1 */
    CRM_APB1EN |= (1u << 14) | (1u << 18);                          /* SPI2 USART3 */
    IOMUX_REMAP = (IOMUX_REMAP & ~(7u << 24)) | (2u << 24);        /* 只保留 SWD */

    GPIOB_SCR = LCD_CS | LCD_RST | LCD_DC | LCD_WR | LCD_RD;
    GPIOB_CFGLR = (GPIOB_CFGLR & ~0x00FFF000u) | 0x00333000u;      /* PB3 PB4 PB5 */
    GPIOA_CFGLR = 0x33333333;                                       /* PA0~PA7 */

    GPIOA_SCR = FLASH_CS;
    GPIOA_CFGHR = (GPIOA_CFGHR & ~0x00000F0Fu) | 0x00000B03u;      /* PA8 输出, PA10 复用 */

    /* PB8 PB9 推挽输出, PB10 复用(USART3 TX), PB11 上拉输入(RX),
       PB13 PB15 复用(SPI2), PB14 输入(MISO) */
    GPIOB_CFGHR = 0xB4B08B33u;
    GPIOB_SCR = 1u << 11;               /* PB11 上拉 */

    SPI2_CTRL1 = (1u << 9) | (1u << 8) | (1u << 2);                /* 主机, 软件片选, 30MHz */
    SPI2_CTRL1 |= 1u << 6;

    /* 背光 PWM: TMR1_CH3 = PA10 */
    TMR1_DIV = 0;
    TMR1_PR = PWM_PERIOD - 1;
    TMR1_C3DT = 0;
    TMR1_CM2 = (6u << 4) | (1u << 3);   /* PWM 模式1, 预装载 */
    TMR1_CCTRL |= 1u << 8;
    TMR1_BRK |= 1u << 15;               /* 主输出使能 */
    TMR1_CTRL1 |= (1u << 7) | 1u;
    TMR1_SWEVT = 1;
}

void hw_init(void)
{
    clock_init();
    gpio_init();
}

void hw_backlight(uint32_t percent)
{
    if (percent > 100)
        percent = 100;
    TMR1_C3DT = PWM_PERIOD * percent / 100;
}

/* ---------------- LCD ---------------- */

static void lcd_cmd(uint8_t c)
{
    GPIOB_CLR = LCD_CS | LCD_DC;
    lcd_wr(c);
    GPIOB_SCR = LCD_CS | LCD_DC;
}

static void lcd_data(uint8_t d)
{
    GPIOB_SCR = LCD_DC;
    GPIOB_CLR = LCD_CS;
    lcd_wr(d);
    GPIOB_SCR = LCD_CS;
}

static uint8_t lcd_rd(void)
{
    uint8_t v;
    volatile uint32_t n = 40;

    GPIOB_CLR = LCD_RD;
    while (n--) { }
    v = (uint8_t)GPIOA_IDT;
    GPIOB_SCR = LCD_RD;
    n = 20;
    while (n--) { }
    return v;
}

/* 发命令后读 n 个字节 (第一个是空读) */
static void lcd_read(uint8_t cmd, uint8_t *buf, int n)
{
    int i;

    GPIOB_CLR = LCD_CS | LCD_DC;
    lcd_wr(cmd);
    GPIOB_SCR = LCD_DC;
    GPIOA_CFGLR = 0x44444444;
    for (i = 0; i < n; i++)
        buf[i] = lcd_rd();
    GPIOB_SCR = LCD_CS;
    GPIOA_CFGLR = 0x33333333;
}

void lcd_window(int x, int y, int w, int h)
{
    int x1 = x + w - 1, y1 = y + h - 1;

    lcd_cmd(0x2A);
    lcd_data(x >> 8);  lcd_data(x);
    lcd_data(x1 >> 8); lcd_data(x1);
    lcd_cmd(0x2B);
    lcd_data(y >> 8);  lcd_data(y);
    lcd_data(y1 >> 8); lcd_data(y1);
}

void lcd_begin_pixels(void)
{
    lcd_cmd(0x2C);
    GPIOB_SCR = LCD_DC;
    GPIOB_CLR = LCD_CS;
}

uint16_t lcd_read_pixel(int x, int y)
{
    uint8_t b[4];

    lcd_window(x, y, 1, 1);
    lcd_read(0x2E, b, 4);
    return (uint16_t)(((b[1] >> 3) << 11) | ((b[2] >> 2) << 5) | (b[3] >> 3));
}

static const uint8_t lcd_init_table[] = {
    0x3A, 1, 0x55,
    0xB2, 5, 0x0C, 0x0C, 0x00, 0x33, 0x33,
    0xB7, 1, 0x71,
    0xBB, 1, 0x25,
    0xC0, 1, 0x2C,
    0xC2, 1, 0x01,
    0xC3, 1, 0x14,
    0xC4, 1, 0x20,
    0xC6, 1, 0x0F,
    0xD0, 2, 0xA4, 0xA1,
    0xE0, 14, 0xD0, 0x08, 0x0E, 0x0A, 0x0A, 0x06, 0x38,
              0x44, 0x50, 0x29, 0x15, 0x16, 0x33, 0x36,
    0xE1, 14, 0xD0, 0x07, 0x0D, 0x09, 0x08, 0x06, 0x33,
              0x33, 0x4D, 0x28, 0x16, 0x15, 0x33, 0x35,
    0x21, 0,
    0xB0, 2, 0x00, 0xD0,
    0x26, 1, 0x00,
    0x36, 1, 0xA0,                      /* 横屏 320x240 */
};

int g_lcd_w = 320, g_lcd_h = 240;

void lcd_set_rotation(int r)
{
    static const uint8_t madctl[4] = { 0xA0, 0x00, 0x60, 0xC0 };

    g_lcd_w = (r & 1) ? 240 : 320;
    g_lcd_h = (r & 1) ? 320 : 240;
    GPIOB_CLR = LCD_CS;
    lcd_cmd(0x36);
    lcd_data(madctl[r & 3]);
    GPIOB_SCR = LCD_CS;
}

uint32_t lcd_init(void)
{
    uint32_t i = 0;
    uint8_t b[4];

    GPIOB_SCR = LCD_RST;  hw_delay_ms(20);
    GPIOB_CLR = LCD_RST;  hw_delay_ms(20);
    GPIOB_SCR = LCD_RST;  hw_delay_ms(120);

    lcd_cmd(0x11);
    hw_delay_ms(120);
    while (i < sizeof(lcd_init_table)) {
        uint8_t cmd = lcd_init_table[i++];
        uint8_t n = lcd_init_table[i++];
        lcd_cmd(cmd);
        while (n--)
            lcd_data(lcd_init_table[i++]);
    }
    lcd_cmd(0x29);

    lcd_read(0x04, b, 4);
    return ((uint32_t)b[1] << 16) | (b[2] << 8) | b[3];
}

/* ---------------- SPI Flash ---------------- */

static uint8_t spi_xfer(uint8_t v)
{
    while (!(SPI2_STS & 2)) { }
    SPI2_DT = v;
    while (!(SPI2_STS & 1)) { }
    return (uint8_t)SPI2_DT;
}

static void fl_select(void) { GPIOA_CLR = FLASH_CS; }

static void fl_release(void)
{
    while (SPI2_STS & 0x80) { }
    GPIOA_SCR = FLASH_CS;
}

uint32_t flash_jedec(void)
{
    uint32_t id;

    fl_select();
    spi_xfer(0xAB);                     /* 退出掉电模式 */
    fl_release();
    hw_delay_ms(1);
    fl_select();
    spi_xfer(0x9F);
    id  = (uint32_t)spi_xfer(0xFF) << 16;
    id |= (uint32_t)spi_xfer(0xFF) << 8;
    id |= spi_xfer(0xFF);
    fl_release();
    return id;
}

void flash_stream_begin(uint32_t addr)
{
    fl_select();
    spi_xfer(0x03);
    spi_xfer(addr >> 16);
    spi_xfer(addr >> 8);
    spi_xfer(addr);
}

void flash_stream_end(void) { fl_release(); }

void flash_read(uint32_t addr, void *buf, uint32_t len)
{
    uint8_t *p = buf;

    flash_stream_begin(addr);
    while (len--)
        *p++ = flash_next();
    fl_release();
}

static int fl_wait_ready(uint32_t timeout_ms)
{
    uint32_t t = g_ms;
    uint8_t st;

    do {
        fl_select();
        spi_xfer(0x05);
        st = spi_xfer(0xFF);
        fl_release();
        hw_wdt_feed();
        if (!(st & 1))
            return 0;
    } while (g_ms - t < timeout_ms);
    return -1;
}

static void fl_write_enable(void)
{
    fl_select();
    spi_xfer(0x06);
    fl_release();
}

int flash_erase_sector(uint32_t addr)
{
    if (addr >= FLASH_SIZE)
        return -1;
    fl_write_enable();
    fl_select();
    spi_xfer(0x20);
    spi_xfer(addr >> 16);
    spi_xfer(addr >> 8);
    spi_xfer(addr);
    fl_release();
    return fl_wait_ready(500);
}

int flash_write(uint32_t addr, const uint8_t *d, uint32_t len)
{
    if (addr + len > FLASH_SIZE)
        return -1;
    while (len) {
        uint32_t n = 256 - (addr & 0xFF);       /* 不能跨 256 字节页 */
        uint32_t i;

        if (n > len)
            n = len;
        fl_write_enable();
        fl_select();
        spi_xfer(0x02);
        spi_xfer(addr >> 16);
        spi_xfer(addr >> 8);
        spi_xfer(addr);
        for (i = 0; i < n; i++)
            spi_xfer(d[i]);
        fl_release();
        if (fl_wait_ready(50))
            return -1;
        addr += n;
        d += n;
        len -= n;
    }
    return 0;
}

uint32_t crc32_update(uint32_t crc, const uint8_t *d, uint32_t len)
{
    static uint32_t table[256];
    uint32_t i, j;

    if (!table[1]) {
        for (i = 0; i < 256; i++) {
            uint32_t c = i;
            for (j = 0; j < 8; j++)
                c = (c & 1) ? (c >> 1) ^ 0xEDB88320u : c >> 1;
            table[i] = c;
        }
    }
    crc = ~crc;
    while (len--)
        crc = table[(crc ^ *d++) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

uint32_t flash_crc32(uint32_t addr, uint32_t len)
{
    uint32_t crc = 0;
    uint8_t buf[256];

    while (len) {
        uint32_t n = len < sizeof(buf) ? len : sizeof(buf);
        flash_read(addr, buf, n);
        crc = crc32_update(crc, buf, n);
        addr += n;
        len -= n;
        hw_wdt_feed();
    }
    return crc;
}
