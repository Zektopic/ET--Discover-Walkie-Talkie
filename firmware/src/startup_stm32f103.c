/* Vector table and start-up for the STM32F103. */
#include <stdint.h>

extern uint32_t _sdata, _edata, _sidata, _sbss, _ebss, _estack;
int main(void);
void SysTick_Handler(void);
void DMA1_Channel1_IRQHandler(void);

void Reset_Handler(void)
{
    uint32_t *s = &_sidata;
    for (uint32_t *d = &_sdata; d < &_edata; ) *d++ = *s++;
    for (uint32_t *d = &_sbss; d < &_ebss; ) *d++ = 0;
    main();
    for (;;) {}
}

/* Anything unexpected ends here, and the watchdog restarts the radio. */
void Default_Handler(void) { for (;;) {} }

typedef void (*handler_t)(void);
__attribute__((section(".vectors"), used))
const handler_t vectors[16 + 43] = {
    [0] = (handler_t)&_estack,
    [1] = Reset_Handler,
    [2 ... 6] = Default_Handler,
    [11 ... 12] = Default_Handler,
    [14] = Default_Handler,
    [15] = SysTick_Handler,
    [16 ... 26] = Default_Handler,
    [27] = DMA1_Channel1_IRQHandler,
    [28 ... 58] = Default_Handler,
};
