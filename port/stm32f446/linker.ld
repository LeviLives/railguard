/* Memory layout for the STM32F446RE: 512 KB of flash, 128 KB of RAM.
 *
 * The vector table must be the very first thing in flash: on reset the CPU
 * loads the stack pointer from word 0 and the reset handler from word 1.
 * Initialised variables (.data) are stored in flash and copied to RAM by
 * Reset_Handler; zero-initialised ones (.bss) only need clearing. */

ENTRY(Reset_Handler)

MEMORY
{
    FLASH (rx)  : ORIGIN = 0x08000000, LENGTH = 512K
    RAM   (rwx) : ORIGIN = 0x20000000, LENGTH = 128K
}

_estack = ORIGIN(RAM) + LENGTH(RAM); /* the stack grows down from the top of RAM */
_min_stack = 0x800;                  /* link fails if less than 2 KB is left for it */

SECTIONS
{
    .isr_vector :
    {
        KEEP(*(.isr_vector))
    } > FLASH

    .text :
    {
        . = ALIGN(4);
        *(.text*)
        *(.rodata*)
        . = ALIGN(4);
    } > FLASH

    .ARM.exidx :
    {
        *(.ARM.exidx*)
    } > FLASH

    _sidata = LOADADDR(.data);

    .data :
    {
        . = ALIGN(4);
        _sdata = .;
        *(.data*)
        . = ALIGN(4);
        _edata = .;
    } > RAM AT > FLASH

    .bss (NOLOAD) :
    {
        . = ALIGN(4);
        _sbss = .;
        *(.bss*)
        *(COMMON)
        . = ALIGN(4);
        _ebss = .;
    } > RAM

    /* newlib's _sbrk (unused here: nothing calls malloc) wants to know where free RAM starts */
    PROVIDE(end = _ebss);
    PROVIDE(_end = _ebss);

    ASSERT(_ebss + _min_stack <= _estack, "not enough RAM left for the stack")

    /DISCARD/ :
    {
        *(.ARM.attributes)
        *(.comment)
    }
}
