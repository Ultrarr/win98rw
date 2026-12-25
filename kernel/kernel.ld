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
    /* what runs until VM 1 starts (common/init.h): together with .boot
     * the first pages of the image, freed then */
    .init.text ALIGN(16) : AT(ADDR(.init.text) - KBASE) { *(.init.text*) }
    _init_end = .;
    /* the USB stack, freed too without a controller (usbgate.c) */
    .usb ALIGN(16) : AT(ADDR(.usb) - KBASE) { */usb.o(.text*) */uhci.o(.text*) */ohci.o(.text*) */usbhid.o(.text*) */usbmsd.o(.text*) */usbser.o(.text*) */usb.o(.rodata*) */uhci.o(.rodata*) */ohci.o(.rodata*) */usbhid.o(.rodata*) */usbmsd.o(.rodata*) */usbser.o(.rodata*) */usb.o(.data*) */uhci.o(.data*) */ohci.o(.data*) */usbhid.o(.data*) */usbmsd.o(.data*) */usbser.o(.data*) }
    _usb_end = .;
    .text ALIGN(16) : AT(ADDR(.text) - KBASE) { *(.text.hot*) *(.text .text.*) *(.text.unlikely*) }
    _text_end = .;
    .rodata ALIGN(16) : AT(ADDR(.rodata) - KBASE) { *(.rodata*) }
    .data ALIGN(16) : AT(ADDR(.data) - KBASE) { *(.data*) }
    _image_end = .;
    /* data that gets its memory at the first touch (LAZY, types.h): above
     * the kernel's address range for devices (mm.c), 512 KiB at most */
    .lazy 0xFF780000 (NOLOAD) : { _lazy_start = .; *(SORT_BY_NAME(.bss.lazy.*)) . = ALIGN(4096); _lazy_end = .; }
    ASSERT(_lazy_end <= 0xFF800000, "too much LAZY data")
    . = _image_end;
    .bss ALIGN(4096) (NOLOAD) : AT(ADDR(.bss) - KBASE)
    {
        _bss_start = .;
        *(.bss.init.page)
        *(.bss.init)
        . = ALIGN(4096);
        _init_bss_end = .;
        */usb.o(.bss*) */uhci.o(.bss*) */ohci.o(.bss*) */usbhid.o(.bss*) */usbmsd.o(.bss*) */usbser.o(.bss*)
        . = ALIGN(4096);
        _usb_bss_end = .;
        *(.bss.pagealigned)
        *(.bss*)
        *(COMMON)
        . = ALIGN(4096);
        _bss_end = .;
    }
    _kernel_end = .;
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
