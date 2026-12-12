/* bootloader 的向量表: 只用到 SysTick */
extern void __main(void);
extern void SysTick_Handler(void);
extern unsigned int Image$$ARM_LIB_STACKHEAP$$ZI$$Limit;

static void fault_handler(void)
{
    for (;;) { }
}

__attribute__((section("RESET"), used))
void (* const vectors[16])(void) = {
    (void (*)(void))&Image$$ARM_LIB_STACKHEAP$$ZI$$Limit,
    __main,
    fault_handler, fault_handler, fault_handler, fault_handler, fault_handler,
    0, 0, 0, 0,
    fault_handler, fault_handler, 0, fault_handler,
    SysTick_Handler,
};
