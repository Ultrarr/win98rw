/* SPDX-License-Identifier: GPL-2.0-or-later
 * Link script for VxDs built with tools/mkvxd.py: one image at address 0,
 * code, data and .bss together (one LE object). */
SECTIONS
{
    . = 0;
    .text : { *(.text*) *(.rodata*) *(.data*) }
    .bss : { *(.bss*) *(COMMON) }
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
