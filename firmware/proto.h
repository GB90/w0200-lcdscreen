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

#endif
