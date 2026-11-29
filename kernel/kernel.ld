/* SPDX-License-Identifier: GPL-2.0-or-later
 * Loaded at 1 MiB physical, runs at 0xC0100000 (like the Windows 9x
 * shared arena where VMM and the VxDs live). */
ENTRY(_start)
KBASE = 0xC0000000;
SECTIONS
{
    . = 0x100000;
    .boot : { *(.boot) }
    . += KBASE;
    .text ALIGN(16) : AT(ADDR(.text) - KBASE) { *(.text*) }
    .rodata ALIGN(16) : AT(ADDR(.rodata) - KBASE) { *(.rodata*) }
    .data ALIGN(16) : AT(ADDR(.data) - KBASE) { *(.data*) }
    _image_end = .;
    .bss ALIGN(4096) (NOLOAD) : AT(ADDR(.bss) - KBASE)
    {
        _bss_start = .;
        *(.bss.pagealigned)
        *(.bss*)
        *(COMMON)
        . = ALIGN(4096);
        _bss_end = .;
    }
    _kernel_end = .;
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
