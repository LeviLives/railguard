/* What runs between power-on and main(): the vector table and Reset_Handler.
 * Written in C; the only assembly-level knowledge needed is the layout the
 * Cortex-M4 expects at the start of flash. */
#include <stdint.h>

#include "stm32f4xx.h"

extern uint32_t _sidata, _sdata, _edata, _sbss, _ebss, _estack; /* from linker.ld */

int  main(void);
void Reset_Handler(void);
void Default_Handler(void);
void SysTick_Handler(void);
void USART2_IRQHandler(void);

uint32_t SystemCoreClock = 16000000u; /* internal 16 MHz oscillator, the reset default */

void Reset_Handler(void)
{
    /* Copy initialised variables from flash to RAM. */
    uint32_t *src = &_sidata;
    for (uint32_t *dst = &_sdata; dst < &_edata;) {
        *dst++ = *src++;
    }
    /* C guarantees the rest start as zero. */
    for (uint32_t *dst = &_sbss; dst < &_ebss;) {
        *dst++ = 0;
    }
    main();
    for (;;) {
    }
}

/* Any interrupt or CPU fault we did not plan for lands here and stops.
 * The independent watchdog then resets the chip, and SYST:BOOT? reports
 * WATCHDOG after the restart. */
void Default_Handler(void)
{
    __disable_irq();
    for (;;) {
    }
}

typedef void (*vector_t)(void);

#define CORE_VECTORS 16
#define NUM_IRQS     97 /* STM32F446: interrupt numbers 0..96 */

__attribute__((section(".isr_vector"), used))
static const vector_t vector_table[CORE_VECTORS + NUM_IRQS] = {
    [0]  = (vector_t)&_estack, /* initial stack pointer, not a function */
    [1]  = Reset_Handler,
    [2]  = Default_Handler,    /* NMI */
    [3]  = Default_Handler,    /* HardFault */
    [4]  = Default_Handler,    /* MemManage */
    [5]  = Default_Handler,    /* BusFault */
    [6]  = Default_Handler,    /* UsageFault */
    /* 7..10 reserved, left as 0 */
    [11] = Default_Handler,    /* SVCall */
    [12] = Default_Handler,    /* DebugMonitor */
    /* 13 reserved */
    [14] = Default_Handler,    /* PendSV */
    [15] = SysTick_Handler,
    /* Device interrupts: everything defaults, then the one we use. (GCC range initialisers.) */
    [CORE_VECTORS ... CORE_VECTORS + USART2_IRQn - 1]              = Default_Handler,
    [CORE_VECTORS + USART2_IRQn]                                   = USART2_IRQHandler,
    [CORE_VECTORS + USART2_IRQn + 1 ... CORE_VECTORS + NUM_IRQS - 1] = Default_Handler,
};
