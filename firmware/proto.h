#ifndef PROTO_H
#define PROTO_H

#include <stdint.h>

/* 自检结果位 (VP 0x0E10) */
#define ST_LCD_OK       (1u << 0)
#define ST_FLASH_OK     (1u << 1)
#define ST_RES_OK       (1u << 2)
#define ST_CFG_OK       (1u << 3)

typedef struct {
    uint32_t flags;
    uint32_t lcd_id;
    uint32_t jedec;
    uint32_t res_err;
} selftest_t;

extern selftest_t g_self;

void proto_init(void);
void proto_poll(void);
uint16_t proto_brightness(void);
int  proto_rotation(void);
int  proto_encoding(void);              /* 变量区文字的编码 */

#define ENC_GBK         0
#define ENC_UNICODE     1
#define ENC_UTF8        2

/* 应用要求进入固件升级: 复位前在 RAM 顶部留这个标记给 bootloader */
#define BOOT_FLAG_ADDR  0x20037FF0u
#define BOOT_FLAG_MAGIC 0x55504454u     /* "UPDT" */

#endif
