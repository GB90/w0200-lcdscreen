/* 最小启动代码: 向量表 + 复位后进入 C 库的 __main (初始化变量后调用 main) */
extern void __main(void);
extern void SysTick_Handler(void);
extern void USART3_IRQHandler(void);
extern unsigned int Image$$ARM_LIB_STACKHEAP$$ZI$$Limit;

/* 任何异常都停住, 由看门狗在约 4 秒后复位 */
static void fault_handler(void)
{
    for (;;) { }
}

/*
 * 向量表后面固定偏移 0x200 处是固件头, bootloader 用它校验固件是否完整。
 * size 和 crc 由 ..\tools\app_header.py 在编译后填写。
 */
typedef struct {
    void (*v[128])(void);
    unsigned magic, size, crc;
} app_vectors_t;

__attribute__((section("RESET"), used))
const app_vectors_t vectors = { {
    (void (*)(void))&Image$$ARM_LIB_STACKHEAP$$ZI$$Limit,
    __main,
    fault_handler,      /* NMI */
    fault_handler,      /* HardFault */
    fault_handler,      /* MemManage */
    fault_handler,      /* BusFault */
    fault_handler,      /* UsageFault */
    0, 0, 0, 0,
    fault_handler,      /* SVC */
    fault_handler,      /* DebugMon */
    0,
    fault_handler,      /* PendSV */
    SysTick_Handler,    /* SysTick */
    /* IRQ 0 ~ 38 */
    fault_handler, fault_handler, fault_handler, fault_handler, fault_handler,
    fault_handler, fault_handler, fault_handler, fault_handler, fault_handler,
    fault_handler, fault_handler, fault_handler, fault_handler, fault_handler,
    fault_handler, fault_handler, fault_handler, fault_handler, fault_handler,
    fault_handler, fault_handler, fault_handler, fault_handler, fault_handler,
    fault_handler, fault_handler, fault_handler, fault_handler, fault_handler,
    fault_handler, fault_handler, fault_handler, fault_handler, fault_handler,
    fault_handler, fault_handler, fault_handler, fault_handler,
    USART3_IRQHandler,  /* IRQ 39 */
}, 0x31505041u /* "APP1" */, 0, 0 };
