/* SPDX-License-Identifier: GPL-2.0-or-later
 * The way into the USB stack (usb.h) for the rest of the kernel.
 *
 * The stack is 30 KiB. A machine without a USB controller gets that
 * memory back when VM 1 starts (mm_init_free): usb.c, uhci.c, ohci.c,
 * usbhid.c, usbmsd.c and usbser.c are linked together for it (.usb in
 * kernel.ld). So what stays calls them only here, and only when there
 * is a controller (usb_nhc); tools/kerninit.py checks the linked kernel. */
#include "kernel.h"
#include "kfs.h"
#include "usb.h"
#include "../common/vendor/serial.h"

u32 usb_nhc;                        /* controllers that run */
u32 usb_period;

void usb_tick(void)
{
    if (usb_nhc)
        usb_tick_();
}

void usbser_panic(const char *s)
{
    if (usb_nhc)
        usbser_panic_(s);
}

/* a disk that is not there, as usbmsd.c answers for one */
int usbmsd_rw(u32 i, u64 lba, u32 n, void *buf, int write) { return usb_nhc ? usbmsd_rw_(i, lba, n, buf, write) : -1; }
int usbmsd_flush(u32 i) { return usb_nhc ? usbmsd_flush_(i) : 0; }
u32 usbmsd_quiet(u32 i) { return usb_nhc ? usbmsd_quiet_(i) : ~0u; }
u64 usbmsd_sectors(u32 i) { return usb_nhc ? usbmsd_sectors_(i) : 0; }
int usbmsd_removable(u32 i) { return usb_nhc && usbmsd_removable_(i); }
const char *usbmsd_name(u32 i) { return usb_nhc ? usbmsd_name_(i) : ""; }
int usbmsd_changed(u32 i) { return !usb_nhc || usbmsd_changed_(i); }
int usbmsd_ready(u32 i) { return usb_nhc ? usbmsd_ready_(i) : -1; }
u32 usbmsd_seen(u32 i) { return usb_nhc ? usbmsd_seen_(i) : 0; }

/* The vendor API's answers without a controller are those of a stack
 * that found no device. */
COLD void usb_vendor_call(struct regs *r)
{
    if (usb_nhc) {
        usb_vendor_call_(r);
        return;
    }
    uptr buf = dpmi_sel_base((u16)r->ds) + r->esi;
    u32 n = r->ecx;
    switch (r->eax) {
    case W98RW_USB_STATUS:
        r->ebx = r->ecx = r->edx = r->esi = r->edi = 0;
        r->eax = 0;
        return;
    case W98RW_USB_DEVICES:
        if (!mm_user_ok(buf, (n < USB_MAX_DEV ? n : USB_MAX_DEV) * 16, 1))
            break;
        r->ecx = 0;
        r->eax = 0;
        return;
    case W98RW_USBSER_STATUS:
        r->ebx = r->ecx = r->edx = 0;
        r->eax = 0;
        return;
    case W98RW_USBSER_WRITE:
        if (n > 4096 || !mm_user_ok(buf, n, 1))
            break;
        r->ecx = 0;
        r->eax = 21;
        return;
    case W98RW_USBSER_READ:
        if (!mm_user_ok(buf, n, 1))
            break;
        r->ecx = 0;
        r->eax = 0;
        return;
    case W98RW_USBSER_LOG:
        if (r->ebx > 1)
            break;
        r->eax = 0;
        return;
    }
    r->eax = 87;
}
