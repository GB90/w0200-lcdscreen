/*
 * 串口协议 (USART3, 默认 115200 8N1), 兼容迪文 DGUS II 的串口帧:
 *
 *   5A A5 | 长度 | 命令 | 数据 ... | [CRC16]
 *
 * 长度 = 命令到数据 (含 CRC) 的字节数。CRC16 为 Modbus 算法, 低字节在前, 默认关闭。
 *
 *   0x82 写变量   地址(2) 数据...            应答 5A A5 03 82 4F 4B
 *   0x83 读变量   地址(2) 字数(1)            应答 5A A5 长度 83 地址(2) 字数 数据...
 *   0x80 写寄存器 地址(1) 数据...            (兼容 DGUS I, 仅 0x01 背光, 0x03 页面)
 *   0x81 读寄存器 地址(1) 字节数(1)
 *   0x90 资源升级 子命令(1) ...              (本固件扩展, 见 docs\protocol.md)
 */
#include "proto.h"
#include "hw.h"
#include "res.h"
#include "ui.h"
#include <string.h>

#define RX_SIZE         16384
#define VP_READ_MAX     0x7C

volatile uint8_t  g_rx[RX_SIZE];
volatile uint32_t g_rx_head, g_rx_tail;
volatile uint32_t g_rx_overflow;                /* 缓冲区满而丢弃的字节数 */
uint8_t           g_txlog[1024];                /* 调试用: 最近发出的字节 */
volatile uint32_t g_txlog_n;

selftest_t g_self;

/* ---------------- 配置 (存在 SPI Flash 最后一个扇区) ---------------- */

#define CFG_MAGIC       0x31474643u             /* "CFG1" */
#define CFG_F_CRC       (1u << 0)               /* 启用 CRC16 */
#define CFG_F_NOACK     (1u << 1)               /* 写命令不应答 */

typedef struct {
    uint32_t magic;
    uint32_t baud;
    uint16_t flags;
    uint8_t  bright;
    uint8_t  rotate;                            /* 0~3 = 0/90/180/270 度 */
    uint32_t crc;
} cfg_t;

static cfg_t cfg;

static void cfg_load(void)
{
    cfg_t c;

    flash_read(CFG_ADDR, &c, sizeof(c));
    if (c.magic == CFG_MAGIC && c.crc == crc32_update(0, (const uint8_t *)&c, sizeof(c) - 4) &&
        c.baud >= 1200 && c.baud <= 3000000 && c.bright <= 100 && c.rotate <= 3) {
        cfg = c;
        g_self.flags |= ST_CFG_OK;
    } else {
        cfg.magic = CFG_MAGIC;
        cfg.baud = 115200;
        cfg.flags = 0;
        cfg.bright = 100;
        cfg.rotate = 0;
    }
}

static int cfg_save(void)
{
    cfg_t c = cfg;

    c.crc = crc32_update(0, (const uint8_t *)&c, sizeof(c) - 4);
    if (flash_erase_sector(CFG_ADDR))
        return -1;
    return flash_write(CFG_ADDR, (const uint8_t *)&c, sizeof(c));
}

uint16_t proto_brightness(void) { return cfg.bright; }
int proto_rotation(void) { return cfg.rotate; }

/* ---------------- UART ---------------- */

#define U3_STS          REG(0x40004800)
#define U3_DT           REG(0x40004804)
#define U3_BAUDR        REG(0x40004808)
#define U3_CTRL1        REG(0x4000480C)

static void uart_init(uint32_t baud)
{
    U3_CTRL1 = 0;
    U3_BAUDR = (APB1_HZ + baud / 2) / baud;
    U3_CTRL1 = (1u << 13) | (1u << 5) | (1u << 3) | (1u << 2);    /* UEN RDBFIEN TEN REN */
    REG(0xE000E104) = 1u << (39 - 32);                              /* NVIC: USART3 */
}

void USART3_IRQHandler(void)
{
    uint32_t sts = U3_STS;
    uint8_t b = (uint8_t)U3_DT;             /* 读 STS 再读 DT 同时清除错误标志 */

    if (sts & (1u << 5)) {
        uint32_t h = g_rx_head;

        if (h - g_rx_tail >= RX_SIZE) {     /* 满了就丢新字节, 不覆盖未处理的数据 */
            g_rx_overflow++;
        } else {
            g_rx[h & (RX_SIZE - 1)] = b;
            g_rx_head = h + 1;
        }
    }
}

static void tx_byte(uint8_t b)
{
    while (!(U3_STS & (1u << 7))) { }
    U3_DT = b;
    g_txlog[g_txlog_n++ & (sizeof(g_txlog) - 1)] = b;
}

static void tx_wait(void)
{
    while (!(U3_STS & (1u << 6))) { }
}

static uint16_t crc16(const uint8_t *d, int n)
{
    uint16_t crc = 0xFFFF;
    int i, j;

    for (i = 0; i < n; i++) {
        crc ^= d[i];
        for (j = 0; j < 8; j++)
            crc = (crc & 1) ? (crc >> 1) ^ 0xA001 : crc >> 1;
    }
    return crc;
}

/* p = 命令 + 数据 */
static void send_frame(const uint8_t *p, int n)
{
    int i;

    tx_byte(0x5A);
    tx_byte(0xA5);
    tx_byte(n + ((cfg.flags & CFG_F_CRC) ? 2 : 0));
    for (i = 0; i < n; i++)
        tx_byte(p[i]);
    if (cfg.flags & CFG_F_CRC) {
        uint16_t c = crc16(p, n);

        tx_byte(c & 0xFF);
        tx_byte(c >> 8);
    }
}

static void send_ack(uint8_t cmd)
{
    uint8_t a[3];

    if (cfg.flags & CFG_F_NOACK)
        return;
    a[0] = cmd; a[1] = 0x4F; a[2] = 0x4B;
    send_frame(a, 3);
}

/* ---------------- 系统变量 ---------------- */

static uint16_t g_pending_page = 0xFFFF;
static uint32_t g_pending_baud;
static uint8_t  g_pending_reset;
static uint8_t  g_pending_rotate;
static uint8_t  g_pending_redraw;
static uint8_t  g_pending_boot;
static int32_t  g_pending_popup = -1;           /* 页号, 0xFFFF = 关闭 */
static uint32_t g_pending_popup_ms;
static int32_t  g_pending_flags = -1;           /* CRC 开关在应答发出之后生效 */

#define ENC_SHIFT       4                       /* cfg.flags 的第 4、5 位是文字编码 */

int proto_encoding(void) { return (cfg.flags >> ENC_SHIFT) & 3; }

static uint16_t sys_word(uint16_t a)
{
    switch (a) {
    case 0x000C: return (cfg.flags & CFG_F_CRC) ? 0x0080 : 0x0000;
    case 0x000D: return 3225600u / cfg.baud;            /* 迪文的波特率设定值 */
    case 0x000F: return FW_VERSION;
    case 0x0031: return 0x5A00 | cfg.bright;            /* 当前背光 */
    case 0x0080: return (cfg.bright << 8) | cfg.bright;
    case 0x0E06: return proto_encoding();
    case 0x0014: return g_page;                         /* 当前页面 */
    case 0x0082: return (cfg.bright << 8) | cfg.bright; /* 背光 */
    case 0x0E01: return cfg.baud >> 16;
    case 0x0E02: return cfg.baud & 0xFFFF;
    case 0x0E03: return cfg.flags;
    case 0x0E04: return cfg.rotate;
    case 0x0E10: return g_self.flags;
    case 0x0E11: return g_self.jedec >> 16;
    case 0x0E12: return g_self.jedec & 0xFFFF;
    case 0x0E13: return g_self.lcd_id >> 16;
    case 0x0E14: return g_self.lcd_id & 0xFFFF;
    case 0x0E15: return g_res_version;
    case 0x0E16: return g_n_pages;
    case 0x0E17: return g_self.res_err;
    case 0x0E18: return g_ms / 1000;
    case 0x0E19: return g_rx_overflow > 0xFFFF ? 0xFFFF : g_rx_overflow;
    }
    return 0;
}

static void sys_write(uint16_t a, const uint8_t *d, int n)
{
    switch (a) {
    case 0x0004:                                        /* 复位 */
        if (n >= 4 && d[0] == 0x55 && d[1] == 0xAA && d[2] == 0x5A && d[3] == 0xA5)
            g_pending_reset = 1;
        break;
    case 0x000C:                                        /* 迪文串口设置: 5A 模式 波特率值 */
        if (n >= 4 && d[0] == 0x5A) {
            uint32_t v = (d[2] << 8) | d[3];

            if (v >= 2 && v <= 2688)
                g_pending_baud = 3225600u / v;
            g_pending_flags = (cfg.flags & ~CFG_F_CRC) | ((d[1] & 0x80) ? CFG_F_CRC : 0);
        }
        break;
    case 0x0080:                                        /* 迪文背光设置, 这里只用开启亮度 */
    case 0x0082:                                        /* 背光 0x00~0x64 */
        if (n >= 1 && d[0] <= 100) {
            cfg.bright = d[0];
            hw_backlight(cfg.bright);
        }
        break;
    case 0x0084:                                        /* 页面切换 5A 01 页号 */
        if (n >= 4 && d[0] == 0x5A && d[1] == 0x01)
            g_pending_page = (d[2] << 8) | d[3];
        break;
    case 0x0E00:                                        /* 保存配置 5A A5 */
        if (n >= 2 && d[0] == 0x5A && d[1] == 0xA5)
            cfg_save();
        break;
    case 0x0E01:                                        /* 波特率 (32 位) */
        if (n >= 4) {
            uint32_t b = ((uint32_t)d[0] << 24) | (d[1] << 16) | (d[2] << 8) | d[3];

            if (b >= 1200 && b <= 3000000)
                g_pending_baud = b;
        }
        break;
    case 0x0E03:
        if (n >= 2)
            cfg.flags = (d[0] << 8) | d[1];
        break;
    case 0x0E05:                                        /* 弹窗: 页号 [时间, 单位 100ms] */
        if (n >= 2) {
            g_pending_popup = (d[0] << 8) | d[1];
            g_pending_popup_ms = n >= 4 ? (uint32_t)((d[2] << 8) | d[3]) * 100u : 0;
        }
        break;
    case 0x0E06:                                        /* 文字编码 0 GBK 1 UNICODE 2 UTF-8 */
        if (n >= 2 && d[1] <= 2 && d[1] != proto_encoding()) {
            cfg.flags = (cfg.flags & ~(3u << ENC_SHIFT)) | (d[1] << ENC_SHIFT);
            g_pending_redraw = 1;
        }
        break;
    case 0x0E07:                                        /* 进入固件升级 5A A5 */
        if (n >= 2 && d[0] == 0x5A && d[1] == 0xA5)
            g_pending_boot = 1;
        break;
    case 0x0E04:                                        /* 屏幕方向 0~3 */
        if (n >= 2 && d[0] == 0 && d[1] <= 3 && d[1] != cfg.rotate) {
            cfg.rotate = d[1];
            g_pending_rotate = 1;
        }
        break;
    }
}

/* ---------------- 资源升级 (0x90) ---------------- */

static uint8_t  up_active;
static uint32_t up_erased;

static uint32_t be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | (p[1] << 16) | (p[2] << 8) | p[3];
}

static void upgrade(const uint8_t *f, int len)
{
    uint8_t r[220];
    int n = 0;
    uint8_t st = 0;

    r[n++] = 0x90;
    r[n++] = f[1];
    n++;                                                /* 状态位置 */

    switch (f[1]) {
    case 0x01:                                          /* 开始: 作废旧资源 */
        up_active = flash_erase_sector(RES_BASE) ? 0 : 1;
        up_erased = 0x1000;
        st = up_active ? 0 : 1;
        break;
    case 0x02:                                          /* 写入: 偏移(4) + 数据 */
        if (!up_active || len < 7) { st = 2; break; }
        {
            uint32_t off = be32(f + 2), cnt = len - 6;

            if (off + cnt > RES_MAX) { st = 3; break; }
            while (off + cnt > up_erased && up_erased < RES_MAX) {
                if (flash_erase_sector(RES_BASE + up_erased)) { st = 4; break; }
                up_erased += 0x1000;
            }
            if (!st && flash_write(RES_BASE + off, f + 6, cnt))
                st = 4;
        }
        break;
    case 0x03:                                          /* 校验: 偏移(4) 长度(4) -> CRC32 */
        if (len < 10) { st = 2; break; }
        {
            uint32_t off = be32(f + 2), cnt = be32(f + 6), c;

            if (off + cnt > RES_MAX) { st = 3; break; }
            c = flash_crc32(RES_BASE + off, cnt);
            r[n++] = c >> 24; r[n++] = c >> 16; r[n++] = c >> 8; r[n++] = (uint8_t)c;
        }
        break;
    case 0x04:                                          /* 提交: 校验整包后重新加载 */
        {
            uint8_t h[16];
            uint32_t total, crc;

            flash_read(RES_BASE, h, sizeof(h));
            total = h[8] | (h[9] << 8) | (h[10] << 16) | ((uint32_t)h[11] << 24);
            crc = h[12] | (h[13] << 8) | (h[14] << 16) | ((uint32_t)h[15] << 24);
            if (memcmp(h, "LRES", 4) != 0 || total < 0x1000 || total > RES_MAX ||
                flash_crc32(RES_BASE + 0x1000, total - 0x1000) != crc) {
                flash_erase_sector(RES_BASE);           /* 不合格就保持无效状态 */
                st = 5;
                break;
            }
            up_active = 0;
            g_self.res_err = res_load();
            if (g_self.res_err) { st = 6; break; }
            g_self.flags |= ST_RES_OK;
            ui_res_loaded();
            g_pending_page = g_default_page;
        }
        break;
    case 0x05:                                          /* 读回: 偏移(4) 长度(1) */
        if (len < 7) { st = 2; break; }
        {
            uint32_t off = be32(f + 2), cnt = f[6];

            if (cnt > 200 || off + cnt > RES_MAX) { st = 3; break; }
            flash_read(RES_BASE + off, r + n, cnt);
            n += cnt;
        }
        break;
    case 0x06:                                          /* 信息 */
        r[n++] = g_res_version >> 8; r[n++] = (uint8_t)g_res_version;
        r[n++] = g_res_size >> 24; r[n++] = g_res_size >> 16; r[n++] = g_res_size >> 8;
        r[n++] = (uint8_t)g_res_size;
        r[n++] = FW_VERSION >> 8; r[n++] = FW_VERSION & 0xFF;
        r[n++] = (g_self.flags & ST_RES_OK) ? 1 : 0;
        break;
    case 0x07:                                          /* 读屏: x(2) y(2) 个数(1) -> RGB565 */
        if (len < 7) { st = 2; break; }
        {
            int x = (f[2] << 8) | f[3], y = (f[4] << 8) | f[5], cnt = f[6], i;

            if (cnt > 100 || x + cnt > LCD_W || y >= LCD_H) { st = 3; break; }
            for (i = 0; i < cnt; i++) {
                uint16_t px = lcd_read_pixel(x + i, y);

                r[n++] = px >> 8;
                r[n++] = (uint8_t)px;
                hw_wdt_feed();
            }
        }
        break;
    default:
        st = 7;
    }
    r[2] = st;
    send_frame(r, n);
}

/* ---------------- 命令处理 ---------------- */

/* f = 命令 + 数据, len 为它们的字节数 */
static void proc_frame(const uint8_t *f, int len)
{
    uint16_t addr;
    int nw, i;
    uint8_t r[8 + VP_READ_MAX * 2];

    switch (f[0]) {
    case 0x82:
        if (len < 4)
            return;
        addr = (f[1] << 8) | f[2];
        if (addr >= VP_BASE)
            ui_vp_write(addr, f + 3, (len - 3) / 2);
        else
            sys_write(addr, f + 3, len - 3);
        send_ack(0x82);
        break;

    case 0x83:
        if (len < 4)
            return;
        addr = (f[1] << 8) | f[2];
        nw = f[3];
        if (nw == 0 || nw > VP_READ_MAX)
            nw = nw ? VP_READ_MAX : 1;
        r[0] = 0x83; r[1] = f[1]; r[2] = f[2]; r[3] = nw;
        if (addr >= VP_BASE) {
            ui_vp_read(addr, r + 4, nw);
        } else {
            for (i = 0; i < nw; i++) {
                uint16_t w = sys_word(addr + i);

                r[4 + i * 2] = w >> 8;
                r[5 + i * 2] = (uint8_t)w;
            }
        }
        send_frame(r, 4 + nw * 2);
        break;

    case 0x80:                                          /* DGUS I 寄存器 */
        if (len < 3)
            return;
        if (f[1] == 0x01) {
            cfg.bright = f[2] > 100 ? 100 : f[2];
            hw_backlight(cfg.bright);
        } else if (f[1] == 0x03 && len >= 4) {
            g_pending_page = (f[2] << 8) | f[3];
        }
        send_ack(0x80);
        break;

    case 0x81:
        if (len < 3)
            return;
        r[0] = 0x81; r[1] = f[1]; r[2] = f[2];
        memset(r + 3, 0, 8);
        if (f[1] == 0x01) {
            r[3] = cfg.bright;
        } else if (f[1] == 0x03) {
            r[3] = g_page >> 8;
            r[4] = (uint8_t)g_page;
        }
        send_frame(r, 3 + (f[2] > 8 ? 8 : f[2]));
        break;

    case 0x90:
        if (len >= 2)
            upgrade(f, len);
        break;
    }
}

static void after_ack(void)
{
    if (g_pending_rotate) {
        g_pending_rotate = 0;
        lcd_set_rotation(cfg.rotate);
        if (g_self.flags & ST_RES_OK) {
            if (g_pending_page == 0xFFFF)
                g_pending_page = g_page;
        } else {
            ui_error_screen("NO RESOURCE", "UPLOAD RES.BIN VIA UART3", "");
        }
    }
    if (g_pending_redraw) {
        g_pending_redraw = 0;
        if ((g_self.flags & ST_RES_OK) && g_pending_page == 0xFFFF)
            g_pending_page = g_page;
    }
    if (g_pending_page != 0xFFFF) {
        uint16_t p = g_pending_page;

        g_pending_page = 0xFFFF;
        ui_goto(p);
    }
    if (g_pending_popup >= 0) {
        if (g_pending_popup == 0xFFFF)
            ui_popup_close();
        else if (g_self.flags & ST_RES_OK)
            ui_popup((uint16_t)g_pending_popup, g_pending_popup_ms);
        g_pending_popup = -1;
    }
    if (g_pending_flags >= 0) {
        cfg.flags = (uint16_t)g_pending_flags;
        g_pending_flags = -1;
    }
    if (g_pending_baud) {
        uint32_t b = g_pending_baud;

        g_pending_baud = 0;
        tx_wait();
        cfg.baud = b;
        uart_init(b);
    }
    if (g_pending_boot) {
        tx_wait();
        REG(BOOT_FLAG_ADDR) = BOOT_FLAG_MAGIC;
        hw_reset();
    }
    if (g_pending_reset) {
        tx_wait();
        hw_reset();
    }
}

/* ---------------- 接收状态机 ---------------- */

static uint8_t  fr[256];
static int      st, need, got;
static uint32_t last_ms;

void proto_init(void)
{
    cfg_load();
    hw_backlight(0);
    uart_init(cfg.baud);
}

void proto_poll(void)
{
    if (st && g_ms - last_ms > 100)                     /* 半包超时, 重新找帧头 */
        st = 0;

    while (g_rx_tail != g_rx_head) {
        uint8_t b = g_rx[g_rx_tail & (RX_SIZE - 1)];

        g_rx_tail++;
        last_ms = g_ms;
        switch (st) {
        case 0:
            st = (b == 0x5A) ? 1 : 0;
            break;
        case 1:
            st = (b == 0xA5) ? 2 : (b == 0x5A ? 1 : 0);
            break;
        case 2:
            if (b == 0) { st = 0; break; }
            need = b;
            got = 0;
            st = 3;
            break;
        case 3:
            fr[got++] = b;
            if (got == need) {
                int len = need;

                st = 0;
                if (cfg.flags & CFG_F_CRC) {
                    len -= 2;
                    if (len < 1 || crc16(fr, len) != (uint16_t)(fr[len] | (fr[len + 1] << 8)))
                        break;
                }
                proc_frame(fr, len);
                after_ack();
                hw_wdt_feed();
            }
            break;
        }
    }
}
