/* SPDX-License-Identifier: GPL-2.0-or-later
 * USB mice and keyboards (HID 1.11 and its boot protocol, appendix B).
 *
 * Mice: the report descriptor is read for the buttons, X, Y and the wheel
 * (report protocol); a mouse whose descriptor says something else is
 * switched to the boot protocol (three bytes, no wheel). Movements go
 * where the kernel's PS/2 mouse driver puts its packets (input.c): the
 * desktop, DirectInput and full-screen DOS windows see one mouse.
 *
 * Keyboards: boot protocol (eight bytes). Each change becomes set 1 scan
 * codes, written into the keyboard controller's output buffer with its
 * command D2h, as if the PS/2 keyboard had sent them: the BIOS's INT 9,
 * DOS programs that read port 60h and the kernel's own keyboard path
 * (VMs, DirectInput) all take them the usual way. Held keys repeat as a
 * PS/2 keyboard's do (500 ms, then about 11 a second), and the lock LEDs
 * follow the BIOS's shift flags (40h:17h). */
#include "kernel.h"
#include "usb.h"

void input_usb_mouse(s32 dx, s32 dy, s32 dz, u8 buttons);   /* input.c */

#define HID_GET_REPORT_DESC 0x22
#define SET_REPORT 0x09
#define SET_IDLE 0x0A
#define SET_PROTOCOL 0x0B

struct field { u8 id, size; u16 off; s8 sign; };   /* off in bits after the report ID; size 0: none */

struct hid {
    struct usb_dev *d;
    struct usb_pipe *pipe;
    u8 iface, kbd, ids;             /* ids: the reports start with an ID byte */
    struct field x, y, wheel, btn;  /* btn.size: number of buttons */
    u8 last[8];                     /* keyboard: the previous report */
    u8 leds, held;                  /* LEDs sent; the key that repeats (usage) */
    u32 held_at, led_at;
    u32 reports;
};

static u32 nmice, nkbd;
static struct hid *kbds[4];
u32 usbhid_mouse_reports, usbhid_kbd_reports;  /* reports taken (vendor API 450h) */

int usbhid_mice(void) { return (int)nmice; }

/* --------------------------------------------- the keyboard controller */

static u8 kq[64];
static u32 kq_r, kq_n;
static u8 no_kbc;

static void kq_put(u8 b)
{
    if (kq_n < sizeof kq)
        kq[(kq_r + kq_n++) % sizeof kq] = b;
}

/* scan codes (set 1) from the serial test agent (com.c, vendor 45Ch):
 * typed through the controller like a USB keyboard's; 0 if the queue
 * has no room for all of them */
int kbd_inject(const u8 *p, u32 n)
{
    if (no_kbc || n > sizeof kq - kq_n)
        return 0;
    for (u32 i = 0; i < n; i++)
        kq_put(p[i]);
    return 1;
}

/* one byte into the controller's output buffer when it is empty: the VM
 * that takes it ends its IRQ 1 before the next tick */
static void kq_drain(void)
{
    if (!kq_n || no_kbc)
        return;
    u8 s = inb(0x64);
    if (s == 0xFF) {
        no_kbc = 1;
        kprintf("usbhid: no keyboard controller: USB keys go nowhere\n");
        return;
    }
    if (s & 3)
        return;
    outb(0x64, 0xD2);
    u32 t = vtd_ms();
    while ((inb(0x64) & 2) && vtd_ms() - t < 5)
        ;
    outb(0x60, kq[kq_r]);
    kq_r = (kq_r + 1) % sizeof kq;
    kq_n--;
}

/* usage (07h page) -> set 1 code; 80h flag: after E0h */
static const u8 set1[0x66] = {
    [0x04] = 0x1E, 0x30, 0x2E, 0x20, 0x12, 0x21, 0x22, 0x23, 0x17, 0x24, 0x25, 0x26, 0x32, 0x31, 0x18, 0x19,
    [0x14] = 0x10, 0x13, 0x1F, 0x14, 0x16, 0x2F, 0x11, 0x2D, 0x15, 0x2C,
    [0x1E] = 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B,
    [0x28] = 0x1C, 0x01, 0x0E, 0x0F, 0x39, 0x0C, 0x0D, 0x1A, 0x1B, 0x2B, 0x2B, 0x27, 0x28, 0x29, 0x33, 0x34, 0x35, 0x3A,
    [0x3A] = 0x3B, 0x3C, 0x3D, 0x3E, 0x3F, 0x40, 0x41, 0x42, 0x43, 0x44, 0x57, 0x58,
    [0x47] = 0x46,
    [0x49] = 0xD2, 0xC7, 0xC9, 0xD3, 0xCF, 0xD1, 0xCD, 0xCB, 0xD0, 0xC8,
    [0x53] = 0x45, 0xB5, 0x37, 0x4A, 0x4E, 0x9C, 0x4F, 0x50, 0x51, 0x4B, 0x4C, 0x4D, 0x47, 0x48, 0x49, 0x52, 0x53,
    [0x64] = 0x56, 0xDD,
};
static const u8 mods[8] = { 0x1D, 0x2A, 0x38, 0xDB, 0x9D, 0x36, 0xB8, 0xDC };

static u8 code_of(u8 usage)
{
    if (usage < sizeof set1)
        return set1[usage];
    if (usage >= 0xE0 && usage <= 0xE7)
        return mods[usage - 0xE0];
    switch (usage) {            /* the Japanese and Brazilian keys */
    case 0x87: return 0x73;
    case 0x88: return 0x70;
    case 0x89: return 0x7D;
    case 0x8A: return 0x79;
    case 0x8B: return 0x7B;
    }
    return 0;
}

static void key(u8 usage, int down)
{
    if (usage == 0x46) {        /* Print Screen */
        static const u8 mk[4] = { 0xE0, 0x2A, 0xE0, 0x37 }, br[4] = { 0xE0, 0xB7, 0xE0, 0xAA };
        for (u32 i = 0; i < 4; i++)
            kq_put(down ? mk[i] : br[i]);
        return;
    }
    if (usage == 0x48) {        /* Pause: make and break at once, no break later */
        static const u8 mk[6] = { 0xE1, 0x1D, 0x45, 0xE1, 0x9D, 0xC5 };
        if (down)
            for (u32 i = 0; i < 6; i++)
                kq_put(mk[i]);
        return;
    }
    u8 c = code_of(usage);
    if (!c)
        return;
    if (c & 0x80)
        kq_put(0xE0);
    kq_put((u8)((c & 0x7F) | (down ? 0 : 0x80)));
}

static int in_report(const u8 *r, u8 u)
{
    for (u32 i = 2; i < 8; i++)
        if (r[i] == u)
            return 1;
    return 0;
}

static void kbd_report(struct hid *h, const u8 *r, u32 n)
{
    if (n < 8 || r[2] == 1)
        return;                     /* short, or too many keys at once (ErrorRollOver) */
    for (u32 i = 0; i < 8; i++)
        if ((h->last[0] ^ r[0]) & (1u << i))
            key((u8)(0xE0 + i), r[0] >> i & 1);
    for (u32 i = 2; i < 8; i++)
        if (h->last[i] > 3 && !in_report(r, h->last[i])) {
            key(h->last[i], 0);
            if (h->held == h->last[i])
                h->held = 0;
        }
    for (u32 i = 2; i < 8; i++)
        if (r[i] > 3 && !in_report(h->last, r[i])) {
            key(r[i], 1);
            if (r[i] != 0x48 && r[i] != 0x46) {
                h->held = r[i];
                h->held_at = vtd_ms() + 500;
            }
        }
    memcpy(h->last, r, 8);
}

/* ------------------------------------------------------------- mice */

static s32 get(const u8 *r, u32 n, const struct field *f)
{
    if (!f->size || (u32)f->off + f->size > n * 8)
        return 0;
    u32 v = 0;
    for (u32 i = 0; i < f->size && i < 32; i++) {
        u32 b = f->off + i;
        v |= (u32)(r[b >> 3] >> (b & 7) & 1) << i;
    }
    if (f->sign && f->size < 32 && (v >> (f->size - 1) & 1))
        v |= ~0u << f->size;
    return (s32)v;
}

static void mouse_report(struct hid *h, const u8 *r, u32 n)
{
    u8 id = 0;
    if (h->ids) {
        if (!n)
            return;
        id = r[0];
        r++;
        n--;
        if (id != h->x.id)
            return;
    }
    u32 b = (u32)get(r, n, &h->btn) & 7;
    s32 dx = get(r, n, &h->x), dy = get(r, n, &h->y), dz = get(r, n, &h->wheel);
    input_usb_mouse(dx, dy, dz * 120, (u8)b);
}

static void report(struct usb_pipe *p, const u8 *data, u32 n)
{
    struct hid *h = p->ctx;
    h->reports++;
    if (h->kbd)
        usbhid_kbd_reports++;
    else
        usbhid_mouse_reports++;
    if (h->kbd)
        kbd_report(h, data, n);
    else
        mouse_report(h, data, n);
}

/* The few parts of a report descriptor a mouse needs. Fields: X (usage
 * 30h of the generic desktop page), Y (31h), the wheel (38h), buttons
 * (button page, from button 1). 1 if X and Y were found. */
static int parse(struct hid *h, const u8 *p, u32 len)
{
    u32 page = 0, rsize = 0, rcount = 0, id = 0, nus = 0, umin = 0, umax = 0;
    s32 lmin = 0;
    u32 us[16];
    u16 offs[8] = { 0 };
    u8 offid[8] = { 0 }, nid = 1;
    const u8 *end = p + len;
    while (p < end) {
        u8 b = *p++;
        if (b == 0xFE) {            /* long item */
            if (p + 2 > end)
                break;
            p += 2 + p[0];
            continue;
        }
        u32 sz = (b & 3) == 3 ? 4 : b & 3, v = 0;
        if (p + sz > end)
            break;
        for (u32 i = 0; i < sz; i++)
            v |= (u32)p[i] << (8 * i);
        s32 sv = sz == 1 ? (s8)v : sz == 2 ? (s16)v : (s32)v;
        p += sz;
        u32 type = b >> 2 & 3, tag = b >> 4;
        if (type == 1) {            /* global */
            if (tag == 0) page = v;
            else if (tag == 1) lmin = sv;
            else if (tag == 7) rsize = v;
            else if (tag == 9) rcount = v;
            else if (tag == 8) {
                id = v;
                h->ids = 1;
            }
        } else if (type == 2) {     /* local */
            if (tag == 0 && nus < 16) us[nus++] = sz == 4 ? v : page << 16 | v;
            else if (tag == 1) umin = sz == 4 ? v : page << 16 | v;
            else if (tag == 2) umax = sz == 4 ? v : page << 16 | v;
        } else if (type == 0) {     /* main */
            if (tag == 8) {         /* input */
                u32 k = 0;
                while (k < nid && offid[k] != id)
                    k++;
                if (k == nid && nid < 8) {
                    offid[nid] = (u8)id;
                    offs[nid++] = 0;
                }
                if (k == 8)
                    k = 0;
                u32 off = offs[k];
                if (!(v & 1)) {     /* not constant */
                    for (u32 i = 0; i < rcount && rsize; i++) {
                        u32 u = nus ? us[i < nus ? i : nus - 1] : umin + i;
                        if (!nus && umax && u > umax)
                            break;
                        struct field f = { (u8)id, (u8)rsize, (u16)(off + i * rsize), (s8)(lmin < 0) };
                        int rel = (v & 4) != 0;     /* a mouse moves by deltas; joysticks and tablets do not */
                        if (u == 0x10030 && rel && !h->x.size) h->x = f;
                        else if (u == 0x10031 && rel && !h->y.size) h->y = f;
                        else if (u == 0x10038 && !h->wheel.size) h->wheel = f;
                        else if (u == 0x90001 && !h->btn.size && rsize == 1) {
                            h->btn = f;
                            h->btn.size = (u8)(rcount - i > 3 ? 3 : rcount - i);
                            h->btn.sign = 0;
                        }
                    }
                }
                offs[k] = (u16)(off + rsize * rcount);
            }
            nus = umin = umax = 0;  /* local items end at a main item */
        }
    }
    if (!h->x.size || !h->y.size || h->x.id != h->y.id || h->x.size > 16 || h->y.size > 16)
        return 0;
    if (h->btn.size && h->btn.id != h->x.id)
        h->btn.size = 0;
    if (h->wheel.size && (h->wheel.id != h->x.id || h->wheel.size > 16))
        h->wheel.size = 0;
    return 1;
}

static void boot_mouse(struct hid *h)
{
    memset(&h->x, 0, sizeof h->x * 4);
    h->ids = 0;
    h->btn = (struct field){ 0, 3, 0, 0 };
    h->x = (struct field){ 0, 8, 8, 1 };
    h->y = (struct field){ 0, 8, 16, 1 };
}

/* ------------------------------------------------------- the driver */

static int probe(struct usb_dev *d, const u8 *ifd, const u8 *end, void **priv)
{
    if (ifd[5] != 3)
        return 0;
    u32 proto = ifd[7], boot = ifd[6] == 1;
    const u8 *hd = usb_next_desc(ifd, end, 0x21), *ep = usb_next_desc(ifd, end, DT_ENDPOINT);
    if (!ep || !(ep[2] & 0x80))
        return 0;
    struct hid *h = heap_alloc(sizeof *h, 1);
    if (!h)
        return 0;
    h->d = d;
    h->iface = ifd[2];
    if (boot && proto == 1) {
        h->kbd = 1;
        usb_control(d, RT_CLASS | RT_IFACE, SET_PROTOCOL, 0, h->iface, 0, NULL);
        usb_control(d, RT_CLASS | RT_IFACE, SET_IDLE, 0, h->iface, 0, NULL);
        h->leds = 0xFF;
    } else {
        /* a mouse: what its report descriptor says, else the boot protocol */
        u32 rlen = hd && hd[0] >= 9 ? (u32)(hd[7] | hd[8] << 8) : 0;
        int ok = 0;
        if (rlen && rlen <= 1024) {
            u8 *rd = heap_alloc(rlen, 0);
            if (rd && usb_control(d, RT_IN | RT_IFACE, REQ_GET_DESCRIPTOR, HID_GET_REPORT_DESC << 8, h->iface,
                                  (u16)rlen, rd) > 0)
                ok = parse(h, rd, rlen);
            if (rd)
                heap_free(rd);
        }
        if (ok) {
            if (boot)
                usb_control(d, RT_CLASS | RT_IFACE, SET_PROTOCOL, 1, h->iface, 0, NULL);
        } else if (boot && proto == 2) {
            boot_mouse(h);
            usb_control(d, RT_CLASS | RT_IFACE, SET_PROTOCOL, 0, h->iface, 0, NULL);
        } else {
            heap_free(h);
            return 0;
        }
        usb_control(d, RT_CLASS | RT_IFACE, SET_IDLE, 0, h->iface, 0, NULL);
    }
    h->pipe = usb_pipe_open(d, ep[2], ep[4], report, h);
    if (!h->pipe) {
        heap_free(h);
        return 0;
    }
    if (h->kbd) {
        nkbd++;
        for (u32 i = 0; i < 4; i++)
            if (!kbds[i]) {
                kbds[i] = h;
                break;
            }
        kprintf("usbhid: keyboard\n");
    } else {
        nmice++;
        kprintf("usbhid: mouse, %u buttons%s, X %u bits at %u%s\n", h->btn.size, h->wheel.size ? ", wheel" : "",
                h->x.size, h->x.off, h->ids ? ", report IDs" : "");
    }
    usb_want_fast_tick(1);
    *priv = h;
    return 1;
}

static void gone(struct usb_dev *d, void *priv)
{
    (void)d;
    struct hid *h = priv;
    usb_pipe_close(h->pipe);
    if (h->kbd) {
        for (u32 i = 2; i < 8; i++)     /* the keys it held go up */
            if (h->last[i] > 3)
                key(h->last[i], 0);
        for (u32 i = 0; i < 8; i++)
            if (h->last[0] & (1u << i))
                key((u8)(0xE0 + i), 0);
        for (u32 i = 0; i < 4; i++)
            if (kbds[i] == h)
                kbds[i] = NULL;
        nkbd--;
    } else {
        input_usb_mouse(0, 0, 0, 0);
        nmice--;
    }
    usb_want_fast_tick(0);
    heap_free(h);
}

const struct usb_driver usb_hid_driver = { "HID", probe, gone };

/* the timer, without USB controllers too: injected keys go on */
void kbd_inject_tick(void)
{
    kq_drain();
}

void usbhid_tick(void)
{
    if (!nkbd && !kq_n)
        return;
    u32 now = vtd_ms();
    for (u32 i = 0; i < 4; i++) {
        struct hid *h = kbds[i];
        if (!h)
            continue;
        if (h->held && (s32)(now - h->held_at) >= 0 && kq_n < 8) {
            key(h->held, 1);
            h->held_at = now + 92;  /* 10.9 a second, the PS/2 default */
        }
        if (now - h->led_at >= 100) {
            h->led_at = now;
            u8 f = *vm_inst(vm_focus, 0x417), l = (u8)((f >> 5 & 1) | (f >> 5 & 2) | (f >> 2 & 4));
            if (l != h->leds) {
                h->leds = l;
                usb_control(h->d, RT_CLASS | RT_IFACE, SET_REPORT, 0x0200, h->iface, 1, &l);
            }
        }
    }
    kq_drain();
}
