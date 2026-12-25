/* SPDX-License-Identifier: GPL-2.0-or-later
 * USB serial adapters: CDC-ACM (USB CDC 1.2 and its PSTN subclass: a
 * Raspberry Pi Pico with the SDK's USB stdio or a USB-to-UART bridge
 * firmware, Arduino-style boards, modems), FTDI FT232 cables (also what
 * QEMU's usb-serial is) and WCH CH340/CH341 cables (HL-340 and most
 * cheap USB-to-TTL cables). Line: 115200 baud, 8 data bits, no parity,
 * one stop bit, DTR and RTS on.
 *
 * The first adapter carries the kernel log (console.c's ring): what was
 * logged before it came, then every new line, from the timer tick; a
 * panic's message goes out at once. SET W98RW_USBCON=OFF keeps the log
 * off it. Programs read and write it with the vendor API (452h-455h). */
#include "kernel.h"
#include "vmmint.h"
#include "usb.h"
#include "byteq.h"
#include "../common/vendor/serial.h"

u32 con_ring_copy(u32 *pos, char *buf, u32 n);  /* console.c */

struct ser {
    struct usb_dev *d;
    struct usb_pipe *pipe;
    u8 ftdi, iface, ep_in, ep_out;
    u8 dead;                        /* writes timed out: the far end does not read */
    u32 dead_at;
};
static struct ser *ports[2];
BYTEQ(rx, 1024);
static u32 log_pos, log_on = 1, log_started;
static int in_panic;

static void got(struct usb_pipe *p, const u8 *data, u32 n)
{
    struct ser *s = p->ctx;
    if (s != ports[0])
        return;
    if (s->ftdi) {                  /* every packet starts with two status bytes */
        if (n <= 2)
            return;
        data += 2;
        n -= 2;
    }
    for (u32 i = 0; i < n; i++) {
        if (!bq_room(&rx))
            bq_get(&rx);            /* full: the oldest byte goes */
        bq_put(&rx, data[i]);
    }
}

static int ser_write(struct ser *s, const void *buf, u32 n, u32 ms)
{
    int r = usb_bulk(s->d, s->ep_out, (void *)buf, n, ms);
    return r < 0 ? 0 : r;
}

/* An adapter with the bulk endpoints of an interface (its descriptor at
 * p), NULL if it has not both. */
static struct ser *ser_new(struct usb_dev *d, u8 iface, const u8 *p, const u8 *end)
{
    struct ser *s = heap_alloc(sizeof *s, 1);
    if (!s)
        return NULL;
    s->d = d;
    s->iface = iface;
    while ((p = usb_next_desc(p, end, DT_ENDPOINT)))
        if ((p[3] & 3) == 2)
            *(p[2] & 0x80 ? &s->ep_in : &s->ep_out) = p[2];
    if (s->ep_in && s->ep_out)
        return s;
    heap_free(s);
    return NULL;
}

/* The line is set up: data can come and go. */
static int attach(struct ser *s, const char *kind, void **priv)
{
    if (!ports[0])
        ports[0] = s;
    else if (!ports[1])
        ports[1] = s;
    s->pipe = usb_pipe_open(s->d, s->ep_in, s->d->mps_in[s->ep_in & 15] ? s->d->mps_in[s->ep_in & 15] : 64, got, s);
    usb_want_fast_tick(1);
    if (s == ports[0] && !log_started) {
        log_on = !setting_is_off(vmm_getenv("W98RW_USBCON"));
        log_started = 1;
        log_pos = 0;                /* the whole ring that is left */
    }
    kprintf("usbser: %s%s\n", kind, s == ports[0] ? ", the kernel log goes out of it" : "");
    *priv = s;
    return 1;
}

/* ------------------------------------------------------------- CDC-ACM */

static int acm_probe(struct usb_dev *d, const u8 *ifd, const u8 *end, void **priv)
{
    if (ifd[5] != 2 || ifd[6] != 2)
        return 0;                   /* communications class, abstract control model */
    /* the data interface: the next one of class 0Ah */
    const u8 *p = ifd + ifd[0], *data = NULL;
    for (; p + 2 <= end && p[0] >= 2 && p + p[0] <= end; p += p[0])
        if (p[1] == DT_INTERFACE && p[0] >= 9 && p[5] == 0x0A && p[3] == 0) {
            data = p;
            break;
        }
    if (!data)
        return 0;
    struct ser *s = ser_new(d, ifd[2], data, end);
    if (!s)
        return 0;
    static const u8 line[7] = { 0x00, 0xC2, 0x01, 0x00, 0, 0, 8 };  /* 115200 8N1 */
    usb_control(d, RT_CLASS | RT_IFACE, 0x20, 0, s->iface, 7, (void *)line);   /* SET_LINE_CODING */
    usb_control(d, RT_CLASS | RT_IFACE, 0x22, 3, s->iface, 0, NULL);           /* SET_CONTROL_LINE_STATE: DTR, RTS */
    return attach(s, "CDC-ACM serial port", priv);
}

/* ---------------------------------------------------------------- FTDI */

static int ftdi_probe(struct usb_dev *d, const u8 *ifd, const u8 *end, void **priv)
{
    if (d->vid != 0x0403 || (d->pid != 0x6001 && d->pid != 0x6015 && d->pid != 0x6010 && d->pid != 0x6011 &&
                             d->pid != 0x6014) || ifd[2] != 0)
        return 0;
    struct ser *s = ser_new(d, ifd[2], ifd, end);
    if (!s)
        return 0;
    s->ftdi = 1;
    u16 port = 1;                   /* the first (only) port of the chip */
    usb_control(d, RT_VENDOR, 0, 0, port, 0, NULL);             /* reset */
    usb_control(d, RT_VENDOR, 3, 26, port, 0, NULL);            /* baud: 3 MHz / 26 = 115384 */
    usb_control(d, RT_VENDOR, 4, 8, port, 0, NULL);             /* 8N1 */
    usb_control(d, RT_VENDOR, 2, 0, port, 0, NULL);             /* no flow control */
    usb_control(d, RT_VENDOR, 1, 0x0303, port, 0, NULL);        /* DTR and RTS on */
    usb_control(d, RT_VENDOR, 9, 2, port, 0, NULL);             /* latency timer 2 ms */
    return attach(s, "FTDI serial port", priv);
}

/* ------------------------------------------------------- WCH CH340/CH341
 *
 * The protocol as open-source drivers use it (Linux ch341, BSD uchcom).
 * Vendor requests on the device: 5Fh reads the chip version (2 bytes),
 * A1h starts the serial engine, 9Ah writes a pair of registers (wValue
 * the two register numbers, wIndex their values), A4h sets the modem
 * lines (wValue the inverted bits: 20h DTR, 40h RTS). Registers 12h/13h
 * are the baud prescaler and divisor (115200: prescaler 3, divisor
 * 100h-34h; bit 7 of the prescaler, "send at once", from version 28h
 * on), 18h/25h the line control (C3h: receiver and transmitter on, 8
 * data bits, no parity, one stop bit). Data on the bulk pipes is plain,
 * with no header. */

static int ch34x_probe(struct usb_dev *d, const u8 *ifd, const u8 *end, void **priv)
{
    if (d->vid != 0x1A86 || (d->pid != 0x7523 && d->pid != 0x5523 && d->pid != 0x7522) || ifd[2] != 0)
        return 0;
    struct ser *s = ser_new(d, ifd[2], ifd, end);
    if (!s)
        return 0;
    u8 ver[2] = { 0, 0 };
    usb_control(d, RT_IN | RT_VENDOR, 0x5F, 0, 0, 2, ver);
    usb_control(d, RT_VENDOR, 0xA1, 0, 0, 0, NULL);                         /* serial engine on */
    u16 baud = 0xCC03 | (ver[0] > 0x27 ? 0x80 : 0);
    usb_control(d, RT_VENDOR, 0x9A, 0x1312, baud, 0, NULL);                 /* 115200 */
    usb_control(d, RT_VENDOR, 0x9A, 0x2518, 0xC3, 0, NULL);                 /* 8N1, RX and TX on */
    usb_control(d, RT_VENDOR, 0xA4, (u16)~0x60u, 0, 0, NULL);               /* DTR and RTS on */
    char kind[40];
    snprintf(kind, sizeof kind, "CH34x serial port (version %x)", ver[0]);
    return attach(s, kind, priv);
}

static void gone(struct usb_dev *d, void *priv)
{
    (void)d;
    struct ser *s = priv;
    usb_pipe_close(s->pipe);
    usb_want_fast_tick(0);
    if (ports[0] == s) {
        ports[0] = ports[1];
        ports[1] = NULL;
        rx.n = 0;
    } else if (ports[1] == s)
        ports[1] = NULL;
    heap_free(s);
}

const struct usb_driver usb_acm_driver = { "CDC-ACM serial", acm_probe, gone };
const struct usb_driver usb_ftdi_driver = { "FTDI serial", ftdi_probe, gone };
const struct usb_driver usb_ch34x_driver = { "CH34x serial", ch34x_probe, gone };

/* --------------------------------------------------------- the kernel log */

void usbser_tick(void)
{
    struct ser *s = ports[0];
    if (!s || !log_on || in_panic)
        return;
    if (s->dead && vtd_ms() - s->dead_at < 1000)
        return;
    char buf[256];
    u32 pos = log_pos, n = con_ring_copy(&pos, buf, sizeof buf);
    if (!n)
        return;
    u32 w = (u32)ser_write(s, buf, n, 20);
    if (w < n) {
        s->dead = 1;                /* nobody reads: try again in a second */
        s->dead_at = vtd_ms();
    } else
        s->dead = 0;
    log_pos = pos - (n - w);
}

void usbser_panic_(const char *msg)
{
    struct ser *s = ports[0];
    if (!s || in_panic)
        return;
    in_panic = 1;
    char buf[256];
    u32 n;
    while ((n = con_ring_copy(&log_pos, buf, sizeof buf)) != 0)
        if (ser_write(s, buf, n, 200) < (int)n)
            break;
    (void)msg;
}

/* ---------------------------------------------------------- vendor API
 *
 *   452h  EAX = 0, EBX = serial adapters, ECX = bytes received and not
 *         read, EDX = 1 while the kernel log goes out of the first one
 *   453h  write: ESI = data, ECX = bytes (at most 4096) -> ECX = written
 *   454h  read: ESI = buffer, ECX = room -> ECX = bytes read (no wait)
 *   455h  EBX = 0: the kernel log stops going out, 1: it goes again */

void usbser_vendor_call(struct regs *r)
{
    uptr buf = dpmi_sel_base((u16)r->ds) + r->esi;
    struct ser *s = ports[0];
    switch (r->eax) {
    case W98RW_USBSER_STATUS:
        r->ebx = (u32)(ports[0] != NULL) + (ports[1] != NULL);
        r->ecx = rx.n;
        r->edx = s && log_on;
        r->eax = 0;
        return;
    case W98RW_USBSER_WRITE: {
        u32 n = r->ecx;
        if (n > 4096 || !mm_user_ok(buf, n, 1))
            break;
        if (!s) {
            r->ecx = 0;
            r->eax = 21;
            return;
        }
        static u8 tmp[4096];
        memcpy(tmp, (const void *)buf, n);
        r->ecx = (u32)ser_write(s, tmp, n, 500);
        r->eax = 0;
        return;
    }
    case W98RW_USBSER_READ: {
        u32 n = r->ecx;
        if (!mm_user_ok(buf, n, 1))
            break;
        r->ecx = bq_read(&rx, (u8 *)buf, n);
        r->eax = 0;
        return;
    }
    case W98RW_USBSER_LOG:
        if (r->ebx > 1)
            break;
        log_on = r->ebx;
        r->eax = 0;
        return;
    }
    r->eax = 87;
}
