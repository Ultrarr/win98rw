/* SPDX-License-Identifier: GPL-2.0-or-later
 * W98RW vendor API function numbers in EAX. */
#ifndef W98RW_VENDOR_SERIAL_H
#define W98RW_VENDOR_SERIAL_H

/* USB controllers, devices and serial adapters (kernel/usb.c, kernel/usbser.c). */
#define W98RW_USB_STATUS               0x450
#define W98RW_USB_DEVICES              0x451
#define W98RW_USBSER_STATUS            0x452
#define W98RW_USBSER_WRITE             0x453
#define W98RW_USBSER_READ              0x454
#define W98RW_USBSER_LOG               0x455

/* Kernel log and COM port (kernel/klog.c, kernel/com.c). */
#define W98RW_KLOG_FLUSH               0x456
/* EBX = text, ECX = its length (at most 255): one line of the kernel log */
#define W98RW_KLOG_WRITE               0x457
#define W98RW_COM_STATUS               0x458
#define W98RW_COM_WRITE                0x459
#define W98RW_COM_READ                 0x45A
#define W98RW_COM_CONTROL              0x45B
#define W98RW_COM_KEYS                 0x45C
#define W98RW_COM_MOUSE                0x45D
/* Exclusive end of this dispatch range. */
#define W98RW_COM_LIMIT                0x45E

#endif
