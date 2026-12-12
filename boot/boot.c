/*
 * 串口屏 bootloader: 占内部 Flash 前 16KB, 用 Ymodem 从 USART3 升级应用 (0x08004000 起)。
 *
 * 复位后先以默认时钟运行:
 *   - 应用要求升级 (RAM 标记), 或应用校验不过, 或 300ms 内收到字符串 "BOOT" -> 进升级模式
 *   - 否则直接跳到应用, 时钟和外设仍接近复位状态
 * 应用固件偏移 0x200 处是固件头 {"APP1", 长度, CRC32}, 中断的升级会校验不过, 仍停在这里。
 */
#include "../firmware/hw.h"
#include "../firmware/proto.h"
#include "../firmware/font8x16.h"
#include <string.h>

#define APP_ADDR        0x08004000u
#define APP_MAX         (0x08040000u - APP_ADDR)
#define APP_HDR         0x200u
#define APP_MAGIC       0x31505041u             /* "APP1" */
#define PAGE            2048u                   /* 内部 Flash 扇区 */

#define U3_STS          REG(0x40004800)
#define U3_DT           REG(0x40004804)
#define U3_BAUDR        REG(0x40004808)
#define U3_CTRL1        REG(0x4000480C)

#define FMC_KEYR        REG(0x40022004)
#define FMC_STS         REG(0x4002200C)
#define FMC_CTRL        REG(0x40022010)
#define FMC_ADDR        REG(0x40022014)

enum { SOH = 1, STX = 2, EOT = 4, ACK = 6, NAK = 21, CAN = 24 };

__asm static void jump(uint32_t sp, uint32_t pc)
{
    MSR MSP, r0
    BX  r1
}

/* ---------------- 校验应用 ---------------- */

static uint32_t crc32_nibble(uint32_t crc, const uint8_t *d, uint32_t len)
{
    static const uint32_t t[16] = {
        0x00000000, 0x1DB71064, 0x3B6E20C8, 0x26D930AC, 0x76DC4190, 0x6B6B51F4, 0x4DB26158, 0x5005713C,
        0xEDB88320, 0xF00F9344, 0xD6D6A3E8, 0xCB61B38C, 0x9B64C2B0, 0x86D3D2D4, 0xA00AE278, 0xBDBDF21C };

    crc = ~crc;
    while (len--) {
        crc ^= *d++;
        crc = (crc >> 4) ^ t[crc & 15];
        crc = (crc >> 4) ^ t[crc & 15];
    }
    return ~crc;
}

static int app_valid(void)
{
    const uint8_t *app = (const uint8_t *)APP_ADDR;
    const uint32_t *h = (const uint32_t *)(APP_ADDR + APP_HDR);
    uint32_t size = h[1], crc;

    if (h[0] != APP_MAGIC || size < APP_HDR + 12 || size > APP_MAX)
        return 0;
    crc = crc32_nibble(0, app, APP_HDR + 8);
    crc = crc32_nibble(crc, app + APP_HDR + 12, size - APP_HDR - 12);
    return crc == h[2];
}

/* 上电救砖窗口: 8MHz 默认时钟下等 300ms, 看主机是否在发 "BOOT" */
static int host_wants_boot(void)
{
    static const char key[] = "BOOT";
    int ms = 0, k = 0;

    REG(0x40021018) |= (1u << 0) | (1u << 3);   /* IOMUX GPIOB */
    REG(0x4002101C) |= 1u << 18;                /* USART3 */
    U3_BAUDR = (8000000u + 57600) / 115200;
    U3_CTRL1 = (1u << 13) | (1u << 2);          /* UEN REN */
    REG(0xE000E014) = 8000 - 1;
    REG(0xE000E018) = 0;
    REG(0xE000E010) = 5;                        /* 不开中断 */
    while (ms < 300 && k < 4) {
        if (REG(0xE000E010) & (1u << 16))
            ms++;
        if (U3_STS & (1u << 5)) {
            uint8_t b = (uint8_t)U3_DT;

            k = b == key[k] ? k + 1 : (b == 'B');
        }
    }
    REG(0xE000E010) = 0;
    U3_CTRL1 = 0;
    return k == 4;
}

/* ---------------- 屏幕提示 ---------------- */

static void fill(int x, int y, int w, int h, uint16_t c)
{
    uint32_t n = (uint32_t)w * h;

    lcd_window(x, y, w, h);
    lcd_begin_pixels();
    while (n--)
        lcd_px(c);
    lcd_end();
}

static void text(int x, int y, const char *s, int scale, uint16_t fg)
{
    for (; *s; s++, x += 8 * scale) {
        int c = (uint8_t)*s - 0x20, r, col;

        lcd_window(x, y, 8 * scale, 16 * scale);
        lcd_begin_pixels();
        for (r = 0; r < 16 * scale; r++)
            for (col = 0; col < 8 * scale; col++)
                lcd_px((font8x16[c][r / scale] & (0x80 >> (col / scale))) ? fg : 0);
        lcd_end();
    }
}

static void status(const char *s, uint16_t color)
{
    fill(0, 150, LCD_W, 20, 0);
    text(16, 152, s, 1, color);
}

static void progress(uint32_t done, uint32_t total)
{
    int w = total ? (int)((uint64_t)done * 288 / total) : 0;

    fill(16, 184, w, 16, 0x07E0);
    fill(16 + w, 184, 288 - w, 16, 0x2104);
}

/* ---------------- 内部 Flash ---------------- */

static int fmc_wait(void)
{
    while (FMC_STS & 1u)
        hw_wdt_feed();
    if (FMC_STS & ((1u << 2) | (1u << 4))) {
        FMC_STS = (1u << 2) | (1u << 4) | (1u << 5);
        return -1;
    }
    return 0;
}

/* 擦掉一个扇区并写入, len <= PAGE */
static int write_page(uint32_t addr, const uint8_t *d, uint32_t len)
{
    uint32_t i;
    int err;

    if (FMC_CTRL & (1u << 7)) {
        FMC_KEYR = 0x45670123;
        FMC_KEYR = 0xCDEF89AB;
    }
    fmc_wait();
    FMC_CTRL |= 1u << 1;                        /* 扇区擦除 */
    FMC_ADDR = addr;
    FMC_CTRL |= 1u << 6;
    err = fmc_wait();
    FMC_CTRL &= ~(1u << 1);
    if (!err) {
        FMC_CTRL |= 1u << 0;                    /* 半字编程 */
        for (i = 0; i < len && !err; i += 2) {
            *(volatile uint16_t *)(addr + i) = (uint16_t)(d[i] | (d[i + 1] << 8));
            err = fmc_wait();
        }
        FMC_CTRL &= ~(1u << 0);
    }
    FMC_CTRL |= 1u << 7;
    return err || memcmp((const void *)addr, d, len) ? -1 : 0;
}

/* ---------------- Ymodem ---------------- */

static void tx(uint8_t b)
{
    while (!(U3_STS & (1u << 7))) { }
    U3_DT = b;
}

static int rx(uint32_t timeout_ms)
{
    uint32_t t = g_ms;

    do {
        hw_wdt_feed();
        if (U3_STS & (1u << 5))
            return (uint8_t)U3_DT;
    } while (g_ms - t < timeout_ms);
    return -1;
}

static void purge(void)
{
    while (rx(100) >= 0) { }
}

static uint8_t  pkt[1024];
static uint8_t  page[PAGE + 1];
static uint32_t fill_n, written, total;

/* 读一个包: 返回数据长度; 0 = EOT; -1 = 超时/错误; -2 = 对方取消 */
static int recv_packet(uint8_t *seq, uint32_t timeout_ms)
{
    int c = rx(timeout_ms), len, i, s, ns, hi, lo;
    uint16_t crc = 0;

    if (c == EOT)
        return 0;
    if (c == CAN)
        return rx(500) == CAN ? -2 : -1;
    if (c != SOH && c != STX)
        return -1;
    len = c == SOH ? 128 : 1024;
    s = rx(500);
    ns = rx(500);
    if (s < 0 || ns < 0)
        return -1;
    for (i = 0; i < len; i++) {
        if ((c = rx(500)) < 0)
            return -1;
        pkt[i] = (uint8_t)c;
    }
    hi = rx(500);
    lo = rx(500);
    if (hi < 0 || lo < 0 || (s ^ ns) != 0xFF)
        return -1;
    /* 收完再算 CRC, 收的时候不能耽搁 (接收没有 FIFO) */
    for (i = 0; i < len; i++) {
        int k;

        crc ^= (uint16_t)(pkt[i] << 8);
        for (k = 0; k < 8; k++)
            crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
    }
    if (crc != (uint16_t)((hi << 8) | lo))
        return -1;
    *seq = (uint8_t)s;
    return len;
}

/* 缓冲区攒够一页 (或最后一页) 时写入。第一页要先认出固件头才动 Flash */
static int flush(void)
{
    if (!fill_n)
        return 0;
    if (!written) {
        uint32_t magic;

        memcpy(&magic, page + APP_HDR, 4);
        if (fill_n < APP_HDR + 12 || magic != APP_MAGIC) {
            status("NOT A FIRMWARE FOR THIS BOARD", 0xF800);
            return -1;
        }
    }
    page[fill_n] = 0xFF;                        /* 长度为奇数时补齐半字 */
    if (write_page(APP_ADDR + written, page, fill_n)) {
        status("FLASH WRITE ERROR", 0xF800);
        return -1;
    }
    written += fill_n;
    fill_n = 0;
    progress(written, total);
    return 0;
}

static int store(const uint8_t *d, uint32_t n)
{
    while (n && written + fill_n < total) {
        uint32_t k = PAGE - fill_n;

        if (k > n)
            k = n;
        if (k > total - written - fill_n)
            k = total - written - fill_n;
        memcpy(page + fill_n, d, k);
        fill_n += k;
        d += k;
        n -= k;
        if (fill_n == PAGE && flush())
            return -1;
    }
    return 0;
}

/* 一次完整的接收; 返回 0 = 写完且整个固件校验通过 */
static int session(void)
{
    uint8_t seq, expect = 0;
    int started = 0, eot = 0, errors = 0, n;

    fill_n = written = total = 0;
    for (;;) {
        if (!started)
            tx('C');
        n = recv_packet(&seq, 1000);
        if (n == -2) {
            status("CANCELLED", 0xFFE0);
            return -1;
        }
        if (n < 0) {
            if (!started)
                continue;
            purge();
            if (++errors > 10) {
                status("TIMEOUT", 0xF800);
                return -1;
            }
            tx(NAK);
            continue;
        }
        errors = 0;
        if (!started) {                         /* 0 号包: 文件名\0长度 */
            const char *p;

            if (!n || seq != 0 || !pkt[0])
                continue;
            for (p = (const char *)pkt; p < (const char *)pkt + 1000 && *p; p++) { }
            for (p++; *p >= '0' && *p <= '9' && total <= APP_MAX; p++)
                total = total * 10 + (*p - '0');
            if (total < APP_HDR + 12 || total > APP_MAX) {
                tx(CAN);
                tx(CAN);
                status("BAD FILE SIZE", 0xF800);
                return -1;
            }
            status("RECEIVING ...", 0xFFFF);
            progress(0, total);
            started = 1;
            expect = 1;
            tx(ACK);
            tx('C');
            continue;
        }
        if (n == 0) {                           /* EOT: 第一次 NAK, 第二次 ACK */
            if (!eot) {
                eot = 1;
                tx(NAK);
                continue;
            }
            tx(ACK);
            break;
        }
        if (seq == expect) {
            if (store(pkt, n)) {
                tx(CAN);
                tx(CAN);
                return -1;
            }
            expect++;
            tx(ACK);
        } else if (seq == (uint8_t)(expect - 1)) {
            tx(ACK);                            /* 重发的包 */
        } else {
            tx(CAN);
            tx(CAN);
            status("SEQUENCE ERROR", 0xF800);
            return -1;
        }
    }
    n = flush();
    tx('C');                                    /* 收掉结束批次的空 0 号包 */
    if (recv_packet(&seq, 2000) > 0)
        tx(ACK);
    if (n || written != total || !app_valid()) {
        status("VERIFY FAILED", 0xF800);
        return -1;
    }
    return 0;
}

int main(void)
{
    volatile uint32_t *flag = (volatile uint32_t *)BOOT_FLAG_ADDR;
    int asked = *flag == BOOT_FLAG_MAGIC, valid;

    *flag = 0;
    valid = app_valid();
    if (!asked && valid && !host_wants_boot()) {
        REG(0xE000ED08) = APP_ADDR;
        jump(*(const uint32_t *)APP_ADDR, *(const uint32_t *)(APP_ADDR + 4));
    }

    hw_init();
    hw_wdt_start();
    lcd_init();
    fill(0, 0, LCD_W, LCD_H, 0);
    text(16, 20, "BOOTLOADER", 3, 0x07FF);
    text(16, 90, "SEND FIRMWARE BY YMODEM", 1, 0xFFFF);
    text(16, 112, "UART3 115200 8N1", 1, 0xFFFF);
    status(valid ? "WAITING ..." : "NO VALID FIRMWARE", valid ? 0xFFFF : 0xFFE0);
    hw_backlight(100);

    U3_CTRL1 = 0;
    U3_BAUDR = (APB1_HZ + 57600) / 115200;
    U3_CTRL1 = (1u << 13) | (1u << 3) | (1u << 2);

    for (;;) {
        if (!session()) {
            status("DONE, RESTARTING", 0x07E0);
            hw_delay_ms(500);
            hw_reset();
        }
        purge();
    }
}
