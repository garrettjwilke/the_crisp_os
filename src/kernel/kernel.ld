/*
 * the crisp kernel — linker script
 *
 * Linked at 0x00001000 (above the 68000 vector table and boot_info_t at 0x0400).
 */
OUTPUT_ARCH(m68k)
ENTRY(_start)

SECTIONS
{
    . = 0x00001000;
    _kernel_start = .;

    .text : {
        KEEP(*(.text.entry))
        *(.text .text.*)
    }

    .rodata : ALIGN(4) {
        *(.rodata .rodata.*)
    }

    .data : ALIGN(4) {
        *(.data .data.*)
    }

    .bss : ALIGN(4) {
        _bss_start = .;
        *(.bss .bss.*)
        *(COMMON)
        . = ALIGN(4);
        _bss_end = .;
    }

    /* 16 KB supervisor kernel stack */
    . = ALIGN(16);
    _stack_bottom = .;
    . += 0x4000;
    _stack_top = .;

    _kernel_end = .;

    /DISCARD/ : {
        *(.comment)
        *(.note.*)
        *(.eh_frame*)
    }
}
