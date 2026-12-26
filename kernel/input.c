/* SPDX-License-Identifier: GPL-2.0-or-later
 * Input queues for DirectInput: the keyboard's scan codes and the PS/2
 * mouse's movements with the time they came, read by DINPUT.DLL without
 * window messages (docs/directx/dinput.md). Vendor API 410h-41Fh
 * (INT 2Fh AX=168Ah "W98RW", kernel/dpmi.c, next to kdrv.c's 400h-40Fh).
 *
 * Keyboard: every byte the keyboard controller hands to the focused VM
 * (port 60h, read by the BIOS's INT 9 handler in V86 mode, or by the
 * kernel when several VMs run) goes through input_kbd_byte. Set 1 scan
 * codes become DirectInput key codes (DIK_*): the code itself, with 80h
 * for keys after an E0h prefix; E1h 1Dh 45h (Pause) is DIK_PAUSE (C5h).
 * The fake shifts some keyboards send around the grey keys (E0h 2Ah,
 * E0h 36h) and the keyboard's own answers (FAh, FEh ...) are dropped,
 * and so are the repeats of a held key: an event is a change.
 *
 * Mouse: when nobody uses the PS/2 auxiliary port (no DOS mouse driver
 * turned it on), function 413h starts the kernel's own driver (USER32
 * does, for the desktop's mouse, and DINPUT): the
 * kernel takes IRQ 12 (the line never reaches a VM), switches the mouse
 * to the IntelliMouse wheel protocol where it has one, and turns each
 * packet into an event. With a DOS mouse driver DINPUT reads INT 33h
 * instead (our choice: the two would fight over the port).
 *
 * One ring of the last 256 events is shared by all readers; each reader
 * keeps the sequence number it wants next, so several programs read the
 * same events. The ring is also behind the hint page (31Ch): DINPUT reads
 * it there without a call. Running sums of the mouse movement let a reader that fell
 * behind still compute the state exactly.
 *
 *   410h  version: EAX = 0, EBX = 1, ECX = the next sequence number
 *         (also in the hint page, 31Ch, which costs no call to read)
 *   411h  read: EBX = first sequence number wanted (0: from now on),
 *         ESI = buffer, ECX = room in events of 16 bytes:
 *         u32 seq, u32 ms, u8 type, u8 code, s16 dx, s16 dy, s16 dz.
 *         Types: 1 key down, 2 key up (code = DIK), 3 mouse (code =
 *         buttons, bit 0 left, 1 right, 2 middle; dx, dy in counts, y
 *         down; dz in wheel units, 120 a notch, away from the user
 *         positive). -> ECX = events copied, EBX = the next sequence
 *         number to ask for, EDX = 1 if events were lost (overwritten)
 *   412h  state: ESI = buffer of 52 bytes: u8 keys[32] (bit n = DIK n
 *         down), u32 next seq, s32 sum dx, s32 sum dy, s32 sum dz,
 *         u8 buttons, u8 flags (1 kernel mouse on, 2 it has a wheel),
 *         u16 0
 *   413h  EBX = 1: start the kernel's PS/2 mouse driver. EAX = 0, or
 *         5 when the port is in use (a DOS driver), 21 when no mouse
 *         answers and there is no USB controller (USB mice, usbhid.c,
 *         send their movements here too). EBX = 0: stop it.
 *   414h  read the game port (port 201h, common/joy.h): EBX = the axes
 *         wanted (bits 0-3: joystick 1 X, Y, joystick 2 X, Y; 0 = all).
 *         -> ECX = time of axis 0 | axis 1 << 16, EDX = axis 2 | axis 3
 *         << 16, in PIT counts, FFFFh for an axis that did not answer;
 *         EBX = the port's byte at the end (bits 4-7: buttons, 0 = down).
 *         Interrupts are off during the read (at most 2.5 ms). When none
 *         of the wanted axes answered, the next second's reads of them
 *         answer the same at once (no game port: no cost).
 *   415h  Ctrl+Alt+Del: ECX = the presses the kernel took so far (as in
 *         the hint page, 31Ch), EDX = the stuck thread's id + 1 or 0.
 *         EBX = 1, test mode only (W98RW /T): it is pressed ECX ms from
 *         now, as if the keys came (GUITEST); EAX = 1 otherwise.
 * Ctrl+Alt+Del: once a Win32 thread waits for it (318h ECX bit 2, the
 * shell's Close Program thread in USER32) or the watchdog found a thread
 * stuck in a system DLL (dpmi.c), the kernel takes the Del key that
 * comes with Ctrl and Alt down: the BIOS never sees it (it would restart
 * the machine), the count in the hint page goes up and the waiting thread
 * runs. Before that, and after the client ends, the keys go to the BIOS
 * as they always did.
 * Errors: EAX = 87 (bad argument). The mouse driver stops when the client
 * ends. */
#include "kernel.h"
#include "../common/joy.h"
#include "usb.h"
#include "bootinfo.h"
#include "byteq.h"
#include "../common/vendor/drivers.h"
#include "../common/vendor/input.h"

#define RING W98RW_INPUT_RING
#define kin_ev w98rw_input_event

/* a page of its own: programs may read it (31Ch) */
static struct kin_ev ring[RING] __attribute__((aligned(4096), section(".bss.pagealigned")));
_Static_assert(sizeof ring == 4096, "the page holds nothing else");
const void *input_ring(void) { return ring; }
static volatile u32 next_seq = 1;
static u8 keys[32];
static u8 pfx_e0, pfx_e1;
static s32 sum_x, sum_y, sum_z;
static u8 buttons;
static int mouse_on, wheel;
static u8 pkt[4], npkt, pktlen = 3;
static u32 pkt_ms;
static u8 saved_cb;
static u32 cad_test_at;             /* 415h: a test press due then (0: none) */
int input_cad_armed;                /* a thread waits for Ctrl+Alt+Del (dpmi.c) */

static void push(u8 type, u8 code, s32 dx, s32 dy, s32 dz)
{
    struct kin_ev *e = &ring[next_seq % RING];
    e->seq = next_seq;
    e->ms = vtd_ms();
    e->type = type;
    e->code = code;
    e->dx = (s16)dx;
    e->dy = (s16)dy;
    e->dz = (s16)dz;
    next_seq++;
    sched_hint.input = next_seq;    /* readers look here before they call 411h */
    wake_input_waiters();           /* USB mice come without an interrupt */
    dpmi_input();                   /* one of them need not wait for its turn */
}

static void key(u8 code, int down)
{
    u8 bit = (u8)(1u << (code & 7)), *k = &keys[code >> 3];
    if (!!(*k & bit) == down)
        return;                     /* a typematic repeat */
    *k = down ? *k | bit : *k & (u8)~bit;
    push(down ? W98RW_KEY_DOWN : W98RW_KEY_UP, code, 0, 0, 0);
}

#define DOWN(c) (keys[(c) >> 3] & (1u << ((c) & 7)))

/* Ctrl+Alt+Del came: 1 if the kernel takes it (see 415h) */
static int cad(void)
{
    if (!input_cad_armed && !sched_hint.stuck)
        return 0;
    sched_hint.cad++;               /* the waiting thread sees it (ct_ready) */
    wake_input_waiters();
    return 1;
}

/* a byte from the keyboard (not the mouse) as the focused VM gets it:
 * 1 when it is Ctrl+Alt+Del and the kernel took it, so the caller hands
 * the VM a harmless byte instead (the Del key's release) */
int input_kbd_byte(u8 b)
{
    if (b == 0xE0) {
        pfx_e0 = 1;
        return 0;
    }
    if (b == 0xE1) {
        pfx_e1 = 2;
        return 0;
    }
    if (pfx_e1) {                   /* E1 1D 45 (make), E1 9D C5 (break) */
        if (--pfx_e1 == 0 && (b & 0x7F) == 0x45)
            key(0xC5, !(b & 0x80));
        return 0;
    }
    if (b == 0x00 || b == 0xFF || b == 0xFA || b == 0xFE || b == 0xEE) {
        pfx_e0 = 0;                 /* overrun, ACK, resend, echo */
        return 0;
    }
    u8 code = b & 0x7F;
    int down = !(b & 0x80);
    if (pfx_e0) {
        pfx_e0 = 0;
        if (code == 0x2A || code == 0x36)
            return 0;               /* the fake shifts around grey keys */
        code = code == 0x46 ? 0xC5 : (u8)(code | 0x80);    /* Ctrl+Pause */
    }
    if (down && (code & 0x7F) == 0x53 && !DOWN(code) && (DOWN(0x1D) || DOWN(0x9D)) &&
        (DOWN(0x38) || DOWN(0xB8)) && cad())
        return 1;                   /* not down for DirectInput either */
    key(code, down);
    return 0;
}

/* a byte the kernel took for itself (vm.c's hot keys): no key event, and
 * an E0h before it prefixes nothing else */
void input_kbd_skip(void)
{
    pfx_e0 = 0;
}

/* IRQ 0: a test press of Ctrl+Alt+Del (415h) that is due */
void input_timer(void)
{
    if (cad_test_at && (int)(vtd_ms_seen() - cad_test_at) >= 0) {
        cad_test_at = 0;
        kprintf("input: Ctrl+Alt+Del (test)%s\n", cad() ? "" : " - nobody takes it");
    }
}

/* ---------------------------------------------------------- PS/2 mouse */

static int wait_write(void)
{
    u32 t = vtd_ms();
    while (inb(0x64) & 2)
        if (vtd_ms() - t > 50)
            return 0;
    return 1;
}

/* the next byte from the controller: from the mouse (aux) or not; a key
 * that comes meanwhile is kept as an event (the BIOS does not see it) */
static int read_byte(int aux, u32 ms)
{
    u32 t = vtd_ms();
    for (;;) {
        u8 s = inb(0x64);
        if (s & 1) {
            u8 b = inb(0x60);
            if (!!(s & 0x20) == aux)
                return b;
            if (!(s & 0x20))
                input_kbd_byte(b);
        }
        if (vtd_ms() - t > ms)
            return -1;
    }
}

static int ctl_cmd(u8 c)
{
    if (!wait_write())
        return 0;
    outb(0x64, c);
    return 1;
}

static int aux_cmd(u8 c)
{
    if (!ctl_cmd(0xD4) || !wait_write())
        return 0;
    outb(0x60, c);
    return read_byte(1, 100) == 0xFA;
}

static int set_cb(u8 cb)
{
    if (!ctl_cmd(0x60) || !wait_write())
        return 0;
    outb(0x60, cb);
    return 1;
}

/* Some BIOSes leave the auxiliary clock and IRQ enabled even though
 * the mouse is idle. E9h returns status, resolution and sample rate.
 * Leave a reporting or remote-mode mouse alone, as well as one that
 * did not give us a complete reply. */
static int mouse_idle(void)
{
    if (!aux_cmd(0xE9))
        return 0;
    int status = read_byte(1, 100);
    int resolution = read_byte(1, 100);
    int rate = read_byte(1, 100);
    return status >= 0 && !(status & 0x60) && resolution >= 0 && rate >= 0;
}

static int mouse_start(void)
{
    if (mouse_on)
        return 0;
    if (vpicd_line_busy(12) || (kdrv_lines() & 0x1000))
        return 5;
    u32 f = irq_off();
    int rc = 21;
    while (inb(0x64) & 1)           /* what was waiting goes where it belongs */
        if (read_byte(!!(inb(0x64) & 0x20), 1) < 0)
            break;
    int cb = ctl_cmd(0x20) ? read_byte(0, 50) : -1;
    if (cb < 0)
        goto out;
    saved_cb = (u8)cb;
    if (!ctl_cmd(0xA8) || !set_cb((u8)(cb & ~0x22)))    /* aux clock on, its IRQ still off */
        goto out;
    if ((cb & 0x22) == 0x02 && !mouse_idle()) {
        set_cb(saved_cb);
        rc = 5;
        goto out;
    }
    if (!aux_cmd(0xF6)) {           /* defaults: 100 Hz, 4 counts/mm, stream mode */
        set_cb(saved_cb);
        goto out;
    }
    /* IntelliMouse: sample rates 200, 100, 80, then the ID says 3 */
    wheel = 0;
    if (aux_cmd(0xF3) && aux_cmd(200) && aux_cmd(0xF3) && aux_cmd(100) && aux_cmd(0xF3) && aux_cmd(80) &&
        aux_cmd(0xF2))
        wheel = read_byte(1, 50) == 3;
    pktlen = wheel ? 4 : 3;
    aux_cmd(0xF3);
    aux_cmd(100);                   /* Windows 98 sets 200: twice the interrupts for 2.5 ms */
    npkt = 0;
    if (!aux_cmd(0xF4) || !set_cb((u8)((cb & ~0x20) | 0x02))) {
        set_cb(saved_cb);
        goto out;
    }
    mouse_on = 1;
    vpicd_kernel_line(12, 1);
    rc = 0;
out:
    irq_restore(f);
    kprintf("input: PS/2 mouse %s%s\n", rc == 0 ? "on" : rc == 5 ? "in use" : "does not answer",
            rc == 0 && wheel ? ", with a wheel" : "");
    return rc;
}

static void mouse_stop(void)
{
    if (!mouse_on)
        return;
    u32 f = irq_off();
    mouse_on = 0;
    aux_cmd(0xF5);
    set_cb(saved_cb);
    vpicd_kernel_line(12, 0);
    irq_restore(f);
    kprintf("input: PS/2 mouse off\n");
}

/* What a mouse did, a PS/2 one's packet or a USB one's report (usbhid.c). */
void input_mouse(s32 dx, s32 dy, s32 dz, u8 nb)
{
    if (!dx && !dy && !dz && nb == buttons)
        return;
    sum_x += dx;
    sum_y += dy;
    sum_z += dz;
    buttons = nb;
    push(W98RW_MOUSE, nb, dx, dy, dz);
    vmouse_ps2(dx, dy, dz, nb);     /* a DOS window that has the whole screen */
}

static void packet(void)
{
    u8 b0 = pkt[0];
    s32 dx = (s32)pkt[1] - ((b0 << 4) & 0x100);
    s32 dy = -((s32)pkt[2] - ((b0 << 3) & 0x100));
    s32 dz = pktlen == 4 ? -(s32)(signed char)pkt[3] * 120 : 0;
    if (b0 & 0xC0)
        dx = dy = 0;                /* overflow: the counts are not usable */
    input_mouse(dx, dy, dz, b0 & 7);
}

int input_mouse_on(void) { return mouse_on; }

/* the number that the next event will get (411h) */
u32 input_next(void) { return next_seq; }

/* IRQ 12 with the kernel's driver on: 1 (the IRQ is ours) */
int input_irq12(void)
{
    if (!mouse_on)
        return 0;
    for (int n = 0; n < 8; n++) {
        u8 s = inb(0x64);
        if ((s & 0x21) != 0x21)
            break;
        u8 b = inb(0x60);
        u32 now = vtd_ms();
        if (npkt && now - pkt_ms > 40)
            npkt = 0;               /* a lost byte: start again */
        if (!npkt && !(b & 0x08))
            continue;               /* not a first byte */
        pkt_ms = now;
        pkt[npkt++] = b;
        if (npkt == pktlen) {
            npkt = 0;
            packet();
        }
    }
    return 1;
}

/* ----------------------------------------------------------- game port */

static u32 joy_dead_ms;
static u8 joy_dead;                 /* axes that did not answer at joy_dead_ms */

static void joy_read(struct regs *r)
{
    unsigned mask = r->ebx & 0xF ? r->ebx & 0xF : 0xF;
    u16 t[4];
    u8 port;
    if (joy_dead && !(mask & ~joy_dead) && vtd_ms() - joy_dead_ms < 1000) {
        t[0] = t[1] = t[2] = t[3] = JOY_NOAXIS;
        port = inb(0x201);
    } else {
        struct joy_edge e[JOY_MAXEDGES];
        int n = 0;
        u32 f = irq_off();
        /* the PIT itself: interrupts are off, and vtd_counts stands
         * still meanwhile when the PC speaker plays samples */
        u32 pit = 0, dt = 0;
        vtd_elapsed(&pit);
        u16 last = 0;
        outb(0x201, 0xFF);
        for (;;) {
            u8 v = inb(0x201) & 0xF;
            dt += vtd_elapsed(&pit);
            u16 t16 = (u16)(dt < 0xFFFE ? dt : 0xFFFE);
            if (!n || v != e[n - 1].bits) {
                if (n == JOY_MAXEDGES)
                    n--;            /* a noisy port: keep the latest */
                e[n].t = t16;
                e[n].before = n ? last : 0;
                e[n].bits = v;
                n++;
            }
            last = t16;
            if (!(v & mask) || dt > JOY_TIMEOUT)
                break;
        }
        port = inb(0x201);
        irq_restore(f);
        joy_decode(e, n, t);
        u8 dead = 0;
        for (int i = 0; i < 4; i++)
            if (t[i] == JOY_NOAXIS || t[i] > JOY_TIMEOUT) {
                t[i] = JOY_NOAXIS;
                dead |= (u8)(1u << i);
            }
        joy_dead = (mask & ~dead) ? 0 : dead;
        joy_dead_ms = vtd_ms();
    }
    r->ecx = t[0] | (u32)t[1] << 16;
    r->edx = t[2] | (u32)t[3] << 16;
    r->ebx = port;
    r->eax = 0;
}

/* ---------------------------------------------------------- vendor API */

static int umem(u32 p, u32 n) { return p && mm_user_ok(p, n, 1); }

void input_vendor_call(struct regs *r)
{
    uptr buf = dpmi_sel_base((u16)r->ds) + r->esi;
    switch (r->eax) {
    case W98RW_INPUT_VERSION:
        sched_hint.input = next_seq;
        r->ebx = 1;
        r->ecx = next_seq;
        r->eax = 0;
        return;
    case W98RW_INPUT_READ: {
        u32 room = r->ecx;
        if (room > 4096 || (room && !umem((u32)buf, room * sizeof(struct kin_ev))))
            break;
        u32 f = irq_off();
        u32 from = r->ebx, end = next_seq, lost = 0, n = 0;
        if (!from || (int)(from - end) > 0)
            from = end;
        if (end - from > RING) {
            from = end - RING;
            lost = 1;
        }
        for (; from != end && n < room; from++, n++)
            memcpy((void *)(buf + n * sizeof(struct kin_ev)), &ring[from % RING], sizeof(struct kin_ev));
        irq_restore(f);
        r->ecx = n;
        r->ebx = from;
        r->edx = lost;
        r->eax = 0;
        return;
    }
    case W98RW_INPUT_STATE: {
        if (!umem((u32)buf, 52))
            break;
        u32 f = irq_off();
        u8 *d = (u8 *)buf;
        memcpy(d, keys, 32);
        memcpy(d + 32, (const void *)&next_seq, 4);
        memcpy(d + 36, &sum_x, 4);
        memcpy(d + 40, &sum_y, 4);
        memcpy(d + 44, &sum_z, 4);
        d[48] = buttons;
        d[49] = (u8)((mouse_on ? 1 : 0) | (mouse_on && wheel ? 2 : 0));
        d[50] = d[51] = 0;
        irq_restore(f);
        r->eax = 0;
        return;
    }
    case W98RW_INPUT_PS2_MOUSE:
        if (r->ebx > 1)
            break;
        if (r->ebx) {
            r->eax = (u32)mouse_start();
            if (r->eax == 21 && usb_nhc)
                r->eax = 0;         /* no PS/2 mouse: USB mice (usbhid.c) still come */
        } else {
            mouse_stop();
            r->eax = 0;
        }
        return;
    case W98RW_INPUT_GAMEPORT:
        joy_read(r);
        return;
    case W98RW_INPUT_CTRL_ALT_DEL:
        if (r->ebx == 1) {
            if (!boot.testmode || !r->ecx) {
                r->eax = 1;
                return;
            }
            cad_test_at = vtd_ms_seen() + r->ecx;
        } else if (r->ebx)
            break;
        r->ecx = sched_hint.cad;
        r->edx = sched_hint.stuck;
        r->eax = 0;
        return;
    }
    r->eax = 87;
}

/* A DOS program takes the machine (dpmi.c): the kernel's mouse driver
 * stops (the program's own driver gets the port) and starts again when
 * the desktop returns. */
static int mouse_was_on;

void input_suspend(void)
{
    mouse_was_on = mouse_on;
    mouse_stop();
}

void input_resume(void)
{
    if (mouse_was_on)
        mouse_start();
    mouse_was_on = 0;
}

void input_client_gone(void)
{
    input_cad_armed = 0;            /* Ctrl+Alt+Del is the BIOS's again */
    cad_test_at = 0;
    mouse_stop();
}

/* ---------------------------- keys typed through the keyboard controller
 * by a USB keyboard (usbhid.c) and the serial test agent (com.c) */

BYTEQ(kq, 64);
static u8 no_kbc;

u32 kbd_queued(void) { return kq.n; }

void kbd_queue(u8 b)
{
    if (bq_room(&kq))
        bq_put(&kq, b);
}

/* scan codes (set 1) from the serial test agent (com.c, vendor 45Ch):
 * typed through the controller like a USB keyboard's; 0 if the queue
 * has no room for all of them */
int kbd_inject(const u8 *p, u32 n)
{
    if (no_kbc || n > bq_room(&kq))
        return 0;
    for (u32 i = 0; i < n; i++)
        kbd_queue(p[i]);
    return 1;
}

/* one byte into the controller's output buffer when it is empty: the VM
 * that takes it ends its IRQ 1 before the next tick */
void kbd_inject_tick(void)
{
    if (!kq.n || no_kbc)
        return;
    u8 s = inb(0x64);
    if (s == 0xFF) {
        no_kbc = 1;
        kprintf("input: no keyboard controller: USB keys go nowhere\n");
        return;
    }
    if (s & 3)
        return;
    outb(0x64, 0xD2);
    u32 t = vtd_ms();
    while ((inb(0x64) & 2) && vtd_ms() - t < 5)
        ;
    outb(0x60, bq_get(&kq));
}
