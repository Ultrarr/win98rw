/* SPDX-License-Identifier: GPL-2.0-or-later
 * The kernel's USB 1.1 stack (docs/USB.md): host controllers (uhci.c,
 * ohci.c), the core with hubs (usb.c), and the class drivers: HID mice and
 * keyboards (usbhid.c), mass storage (usbmsd.c), serial adapters
 * (usbser.c). Written from the USB 1.1/2.0 specifications, the UHCI design
 * guide, the OHCI specification and the class specifications. */
#ifndef USB_H
#define USB_H
#include "types.h"
struct regs;

#define USB_MAX_HC 6
#define USB_MAX_DEV 16              /* devices on all buses, hubs included */
#define USB_MAX_IF 4                /* bound interfaces per device */
#define USB_MAX_PIPE 16             /* polled IN endpoints (interrupt, serial bulk IN) */

/* results of transfers: bytes moved (>= 0) or one of these */
#define USB_ERR (-1)                /* CRC, time-out, babble, buffer error: the device went? */
#define USB_STALL (-2)              /* the endpoint said STALL */
#define USB_TIMEOUT (-3)            /* the device kept saying NAK before any of a bulk transfer went */

/* the address a host controller is given for kernel memory */
static inline u32 phys_of(const void *p) { return V2P(p); }

/* standard requests (USB 2.0 9.4) */
#define RT_IN 0x80
#define RT_CLASS 0x20
#define RT_VENDOR 0x40
#define RT_IFACE 0x01
#define RT_EP 0x02
#define RT_OTHER 0x03
#define REQ_GET_STATUS 0
#define REQ_CLEAR_FEATURE 1
#define REQ_SET_FEATURE 3
#define REQ_SET_ADDRESS 5
#define REQ_GET_DESCRIPTOR 6
#define REQ_SET_CONFIGURATION 9
#define DT_DEVICE 1
#define DT_CONFIG 2
#define DT_STRING 3
#define DT_INTERFACE 4
#define DT_ENDPOINT 5
#define DT_HUB 0x29

struct usb_hc;
struct usb_dev;
struct usb_pipe;

/* a host controller driver */
struct usb_hc_ops {
    const char *name;
    u32 (*port_status)(struct usb_hc *hc, u32 port);   /* PS_* bits */
    int (*port_reset)(struct usb_hc *hc, u32 port);    /* -1, or 0 full speed, 1 low speed */
    void (*port_disable)(struct usb_hc *hc, u32 port);
    /* a control (setup != NULL) or bulk transfer, waited for; the device's
     * data toggles are kept in d->toggle */
    int (*xfer)(struct usb_hc *hc, struct usb_dev *d, u32 ep, const u8 *setup, u8 *buf, u32 len, u32 ms);
    int (*pipe_open)(struct usb_hc *hc, struct usb_pipe *p);
    void (*pipe_close)(struct usb_hc *hc, struct usb_pipe *p);
    int (*pipe_poll)(struct usb_hc *hc, struct usb_pipe *p, u8 data[64]);  /* bytes that came, or PIPE_* */
    void (*pipe_arm)(struct usb_hc *hc, struct usb_pipe *p);               /* ask the device again */
};
#define PIPE_WAIT (-1)              /* nothing yet */
#define PIPE_FAILED (-2)
#define PS_CONNECT 1
#define PS_ENABLE 2
#define PS_LOW 4
#define PS_CHANGE 8                 /* the connection changed since the last look (cleared by it) */

struct usb_hc {
    const struct usb_hc_ops *ops;
    void *priv;
    u32 nports;
    u32 open_pipes;                 /* polled IN endpoints on this controller */
    u8 bus, dev, fn, type;          /* PCI address; type: 0 UHCI, 1 OHCI */
    u8 port_dev[16];                /* root port -> device index + 1 */
};

struct usb_dev {
    u8 used, gone;
    u8 addr, low;                   /* bus address; low speed */
    u8 hc, parent, port, depth;     /* controller; hub device index + 1 (0: root port), its port */
    u8 maxp0, nif;
    u16 vid, pid;
    u8 cls, sub, proto, iface0;
    u8 mps_in[16], mps_out[16];     /* max packet size of each endpoint */
    u32 toggle;                     /* data toggle of endpoint n (bit n OUT, bit 16 + n IN) */
    u8 *cfg;                        /* the configuration descriptor (heap) */
    u32 cfglen;
    struct {
        const struct usb_driver *drv;
        void *priv;
        u8 num;                     /* interface number */
    } ifs[USB_MAX_IF];
};

/* a polled IN endpoint: the controller asks it every frame (1 ms) and the
 * callback gets what came, from usb_tick (the timer interrupt) */
struct usb_pipe {
    u8 used, ep, maxp, dev;         /* endpoint number | 80h; device index */
    u16 errors;
    void (*cb)(struct usb_pipe *p, const u8 *data, u32 n);
    void *ctx;
    u32 hcpriv;                     /* the controller driver's */
};

/* a class driver: probe gets one interface descriptor and the
 * descriptors after it (to the end of the configuration); 1 if it took it */
struct usb_driver {
    const char *name;
    int (*probe)(struct usb_dev *d, const u8 *ifd, const u8 *end, void **priv);
    void (*gone)(struct usb_dev *d, void *priv);
};

extern struct usb_dev usb_devs[USB_MAX_DEV];
extern struct usb_hc usb_hcs[USB_MAX_HC];
extern u32 usb_nhc;
extern u32 usb_log;                 /* W98RW_USBLOG=1: every transfer's result */

/* usb.c */
void usb_init(void);                /* kfs_init: before the disks are mounted */
void usb_delay(u32 ms);
int usb_control(struct usb_dev *d, u8 rt, u8 req, u16 val, u16 idx, u16 len, void *buf);
int usb_bulk(struct usb_dev *d, u8 ep, void *buf, u32 len, u32 ms);
int usb_clear_halt(struct usb_dev *d, u8 ep);
struct usb_pipe *usb_pipe_open(struct usb_dev *d, u8 ep, u8 maxp,
                               void (*cb)(struct usb_pipe *, const u8 *, u32), void *ctx);
void usb_pipe_close(struct usb_pipe *p);
const u8 *usb_next_desc(const u8 *p, const u8 *end, u8 type);   /* the next descriptor of a type, before the next interface */
void usb_want_fast_tick(int on);    /* the timer at 8 ms while input devices are there */
extern u32 usb_period;              /* PIT counts the stack wants (vtd.c), 0: none */
void *usb_dma_page(u32 *phys);       /* a zeroed page below 4 GiB for a controller */
#define USB_BOUNCE 16384
u8 *usb_bounce(u32 *phys);          /* the 16 KiB all transfers' data goes through (one at a time) */

/* a controller that runs is added to usb_hcs */
void usb_hc_add(const struct usb_hc_ops *ops, void *priv, u32 nports, u32 bus, u32 dev, u32 fn, u32 type);

/* uhci.c, ohci.c: 1 if the controller is set up and added to usb_hcs */
int uhci_attach(u32 bus, u32 dev, u32 fn);
int ohci_attach(u32 bus, u32 dev, u32 fn);

/* class drivers */
extern const struct usb_driver usb_hub_driver, usb_hid_driver, usb_msd_driver, usb_acm_driver, usb_ftdi_driver,
    usb_ch34x_driver;
void usbhid_tick(void);             /* key repeat, keys into the keyboard controller, LEDs */
int usbhid_mice(void);              /* USB mice attached */
extern u32 usbhid_mouse_reports, usbhid_kbd_reports;
void usbser_tick(void);             /* the kernel log out of the serial adapter */
void usbser_vendor_call(struct regs *r);

/* usbgate.c: what the rest of the kernel calls at any time. Without a
 * controller the stack itself is not in memory any more */
void usb_tick(void);                /* IRQ 0 (vm.c) */
void usb_vendor_call(struct regs *r);   /* vendor API 450h-45Fh */
void usbser_panic(const char *s);   /* panic(): the message, waited for */

/* the stack's own functions behind those and kfs.h's usbmsd_*; only
 * usbgate.c calls them */
void usb_tick_(void);
void usb_vendor_call_(struct regs *r);
void usbser_panic_(const char *s);
int usbmsd_rw_(u32 i, u64 lba, u32 n, void *buf, int write);
int usbmsd_flush_(u32 i);
u32 usbmsd_quiet_(u32 i);
u64 usbmsd_sectors_(u32 i);
int usbmsd_removable_(u32 i);
const char *usbmsd_name_(u32 i);
int usbmsd_changed_(u32 i);
int usbmsd_ready_(u32 i);
u32 usbmsd_seen_(u32 i);
#endif
