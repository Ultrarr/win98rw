/* a DOS .COM program: one segment from 100h, the entry first */
OUTPUT_FORMAT(elf32-i386)
ENTRY(_start)
tail = 0x80;
SECTIONS
{
    . = 0x100;
    .text : { *(.start) *(.text*) }
    .data : { *(.rodata*) *(.data*) *(.bss*) *(COMMON) }
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
ASSERT(. < 0xF000, "CDSWAPD.COM: no room for the stack")
