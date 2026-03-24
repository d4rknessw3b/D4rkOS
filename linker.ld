/* Linker script for D4rkOS 32-bit kernel
 * Kernel is loaded by setup.asm to physical address 0x10000
 */
ENTRY(_start)

SECTIONS
{
    . = 0x10000;    /* Kernel loads here */

    .text :
    {
        *(.text)
    }

    .rodata : ALIGN(4)
    {
        *(.rodata)
        *(.rodata.*)
    }

    .data : ALIGN(4)
    {
        *(.data)
    }

    .bss : ALIGN(4)
    {
        *(COMMON)
        *(.bss)
    }
}
