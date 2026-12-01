/* The system keyboard and mouse for DirectInput. Both read the kernel's
 * input queue (vendor API 410h-413h, kernel/input.c): key changes with
 * their time, and the movements of the kernel's PS/2 mouse driver. With a
 * DOS mouse driver the mouse comes from INT 33h instead, through USER32
 * (W98RW_MouseRaw). Exclusive use goes through USER32
 * (W98RW_InputExclusive), which hides the cursor for an exclusive mouse.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "di.h"

/* ---------------------------------------------------------- vendor API */

static struct { u32 off; u16 sel; } __attribute__((packed)) ventry;
static int vstate;                  /* 0 not looked, 1 have it, -1 none */

u32 kin(u32 fn, u32 *ebx, u32 *ecx, u32 *edx, void *esi)
{
    if (!vstate) {
        u32 eax = 0x168A, edi = 0;
        u16 es = 0;
        __asm__ volatile("push %%es\n\t"
                         "int $0x2f\n\t"
                         "movw %%es, %w1\n\t"
                         "pop %%es"
                         : "+a"(eax), "=r"(es), "+D"(edi)
                         : "S"("W98RW")
                         : "memory", "cc");
        vstate = (eax & 0xFF) || !es ? -1 : 1;
        ventry.sel = es;
        ventry.off = edi;
    }
    if (vstate < 0)
        return 1;
    u32 a = fn, b = ebx ? *ebx : 0, c = ecx ? *ecx : 0, d = edx ? *edx : 0, s = (u32)esi;
    __asm__ volatile("lcall *%[ep]" : "+a"(a), "+b"(b), "+c"(c), "+d"(d), "+S"(s)
                     : [ep] "m"(ventry) : "memory", "cc", "edi");
    if (ebx) *ebx = b;
    if (ecx) *ecx = c;
    if (edx) *edx = d;
    return a;
}

struct kev { u32 seq, ms; u8 type, code; s16 dx, dy, dz; };
struct kstate { u8 keys[32]; u32 seq; int sx, sy, sz; u8 buttons, flags, pad[2]; };

static int kstate(struct kstate *s)
{
    memset(s, 0, sizeof *s);
    return kin(0x412, NULL, NULL, NULL, s) == 0;
}

/* sequence numbers for input that does not come from the kernel queue
 * (INT 33h): after the kernel's, so the order across devices holds */
static DWORD own_seq;

DWORD di_seq(void)
{
    u32 b = 0, c = 0;
    if (kin(0x410, &b, &c, NULL, NULL) == 0 && (int)(c - own_seq) > 0)
        own_seq = c;
    return own_seq++;
}

/* USER32's side: exclusive use, the cursor, INT 33h */
static BOOL (WINAPI *u_exclusive)(int dev, BOOL on);
static BOOL (WINAPI *u_mouse_raw)(LONG *sum, DWORD *buttons);

void kbm_init(void)
{
    static int done;
    if (done)
        return;
    done = 1;
    HMODULE u = GetModuleHandleA("USER32.DLL");
    if (u) {
        u_exclusive = (void *)GetProcAddress(u, "W98RW_InputExclusive");
        u_mouse_raw = (void *)GetProcAddress(u, "W98RW_MouseRaw");
    }
}

static HRESULT take(struct didev *d, int dev)
{
    if (!(d->coop & DISCL_EXCLUSIVE) || !u_exclusive)
        return DI_OK;
    return u_exclusive(dev, TRUE) ? DI_OK : DIERR_OTHERAPPHASPRIO;
}

static void give(struct didev *d, int dev)
{
    if ((d->coop & DISCL_EXCLUSIVE) && u_exclusive)
        u_exclusive(dev, FALSE);
}

/* the kernel's events after d's sequence number, to fn; 1 if some were
 * lost (the kernel's ring went round since the last look) */
static int kernel_events(struct didev *d, void (*fn)(struct didev *, const struct kev *))
{
    struct kev ev[32];
    int lost = 0;
    for (int round = 0; round < 64; round++) {
        u32 b = d->kseq, c = 32, x = 0;
        if (kin(0x411, &b, &c, &x, ev) != 0)
            return lost;
        d->kseq = b;
        if (x) {
            lost = 1;
            if (d->bufsize)
                d->overflow = 1;
        }
        for (u32 i = 0; i < c; i++)
            fn(d, &ev[i]);
        if (c < 32)
            break;
    }
    return lost;
}

/* ============================================================ keyboard */

#define K(dik, scan, name) { &GUID_Key, DIDFT_PSHBUTTON | DIDFT_MAKEINSTANCE(dik), 0, dik, scan, name }
#define KE(dik, name) K(dik, 0xE000 | ((dik) & 0x7F), name)

static const struct diobj kbd_obj[] = {
    K(0x01, 0x01, "Esc"), K(0x02, 0x02, "1"), K(0x03, 0x03, "2"), K(0x04, 0x04, "3"), K(0x05, 0x05, "4"),
    K(0x06, 0x06, "5"), K(0x07, 0x07, "6"), K(0x08, 0x08, "7"), K(0x09, 0x09, "8"), K(0x0A, 0x0A, "9"),
    K(0x0B, 0x0B, "0"), K(0x0C, 0x0C, "-"), K(0x0D, 0x0D, "="), K(0x0E, 0x0E, "Backspace"),
    K(0x0F, 0x0F, "Tab"), K(0x10, 0x10, "Q"), K(0x11, 0x11, "W"), K(0x12, 0x12, "E"), K(0x13, 0x13, "R"),
    K(0x14, 0x14, "T"), K(0x15, 0x15, "Y"), K(0x16, 0x16, "U"), K(0x17, 0x17, "I"), K(0x18, 0x18, "O"),
    K(0x19, 0x19, "P"), K(0x1A, 0x1A, "["), K(0x1B, 0x1B, "]"), K(0x1C, 0x1C, "Enter"), K(0x1D, 0x1D, "Ctrl"),
    K(0x1E, 0x1E, "A"), K(0x1F, 0x1F, "S"), K(0x20, 0x20, "D"), K(0x21, 0x21, "F"), K(0x22, 0x22, "G"),
    K(0x23, 0x23, "H"), K(0x24, 0x24, "J"), K(0x25, 0x25, "K"), K(0x26, 0x26, "L"), K(0x27, 0x27, ";"),
    K(0x28, 0x28, "'"), K(0x29, 0x29, "`"), K(0x2A, 0x2A, "Shift"), K(0x2B, 0x2B, "\\"), K(0x2C, 0x2C, "Z"),
    K(0x2D, 0x2D, "X"), K(0x2E, 0x2E, "C"), K(0x2F, 0x2F, "V"), K(0x30, 0x30, "B"), K(0x31, 0x31, "N"),
    K(0x32, 0x32, "M"), K(0x33, 0x33, ","), K(0x34, 0x34, "."), K(0x35, 0x35, "/"),
    K(0x36, 0x36, "Right Shift"), K(0x37, 0x37, "Num *"), K(0x38, 0x38, "Alt"), K(0x39, 0x39, "Space"),
    K(0x3A, 0x3A, "Caps Lock"), K(0x3B, 0x3B, "F1"), K(0x3C, 0x3C, "F2"), K(0x3D, 0x3D, "F3"),
    K(0x3E, 0x3E, "F4"), K(0x3F, 0x3F, "F5"), K(0x40, 0x40, "F6"), K(0x41, 0x41, "F7"), K(0x42, 0x42, "F8"),
    K(0x43, 0x43, "F9"), K(0x44, 0x44, "F10"), K(0x45, 0x45, "Num Lock"), K(0x46, 0x46, "Scroll Lock"),
    K(0x47, 0x47, "Num 7"), K(0x48, 0x48, "Num 8"), K(0x49, 0x49, "Num 9"), K(0x4A, 0x4A, "Num -"),
    K(0x4B, 0x4B, "Num 4"), K(0x4C, 0x4C, "Num 5"), K(0x4D, 0x4D, "Num 6"), K(0x4E, 0x4E, "Num +"),
    K(0x4F, 0x4F, "Num 1"), K(0x50, 0x50, "Num 2"), K(0x51, 0x51, "Num 3"), K(0x52, 0x52, "Num 0"),
    K(0x53, 0x53, "Num Del"), K(0x56, 0x56, "<"), K(0x57, 0x57, "F11"), K(0x58, 0x58, "F12"),
    KE(0x9C, "Num Enter"), KE(0x9D, "Right Ctrl"), KE(0xB5, "Num /"), KE(0xB7, "Prnt Scrn"),
    KE(0xB8, "Right Alt"), K(0xC5, 0xE11D, "Pause"), KE(0xC7, "Home"), KE(0xC8, "Up"), KE(0xC9, "Page Up"),
    KE(0xCB, "Left"), KE(0xCD, "Right"), KE(0xCF, "End"), KE(0xD0, "Down"), KE(0xD1, "Page Down"),
    KE(0xD2, "Insert"), KE(0xD3, "Delete"), KE(0xDB, "Left Windows"), KE(0xDC, "Right Windows"),
    KE(0xDD, "Application"),
};
#define NKBD ((int)(sizeof kbd_obj / sizeof kbd_obj[0]))

static signed char kbd_idx_of[256];         /* DIK -> object, or -1 */

static void kbd_index(void)
{
    static int done;
    if (done)
        return;
    done = 1;
    for (int i = 0; i < 256; i++)
        kbd_idx_of[i] = -1;
    for (int i = 0; i < NKBD; i++)
        kbd_idx_of[kbd_obj[i].ofs] = (signed char)i;
}

static int kbd_attached(const struct dikind *k) { (void)k; return 1; }

static HRESULT kbd_acquire(struct didev *d)
{
    HRESULT r = take(d, 0);
    if (FAILED(r))
        return r;
    kbd_index();
    struct kstate s;
    if (kstate(&s)) {
        d->kseq = s.seq;
        for (int i = 0; i < NKBD; i++) {
            u8 c = (u8)kbd_obj[i].ofs;
            d->val[i] = (s.keys[c >> 3] >> (c & 7) & 1) ? 0x80 : 0;
        }
    }
    return DI_OK;
}

static void kbd_unacquire(struct didev *d) { give(d, 0); }

static void kbd_event(struct didev *d, const struct kev *e)
{
    if (e->type != 1 && e->type != 2)
        return;
    int i = kbd_idx_of[e->code];
    if (i >= 0)
        di_input(d, i, e->type == 1 ? 0x80 : 0, e->ms, e->seq);
}

/* after lost events the state comes from the kernel's key map */
static void kbd_poll(struct didev *d)
{
    struct kstate s;
    if (!kernel_events(d, kbd_event) || !kstate(&s))
        return;
    d->kseq = s.seq;                /* what came meanwhile is in the map */
    DWORD ms = GetTickCount(), seq = di_seq();
    for (int i = 0; i < NKBD; i++) {
        u8 c = (u8)kbd_obj[i].ofs;
        di_input(d, i, (s.keys[c >> 3] >> (c & 7) & 1) ? 0x80 : 0, ms, seq);
    }
}

const struct dikind kind_keyboard = {
    &GUID_SysKeyboard,
    DIDEVTYPE_KEYBOARD | (DIDEVTYPEKEYBOARD_PCENH << 8),
    DI8DEVTYPE_KEYBOARD | (DI8DEVTYPEKEYBOARD_PCENH << 8),
    "Keyboard", 1, 6, 0, NKBD, 0, NKBD, kbd_obj,
    kbd_attached, kbd_acquire, kbd_unacquire, kbd_poll, 0, 0,
};

/* =============================================================== mouse */

static const struct diobj mouse_obj[] = {
    { &GUID_XAxis, DIDFT_RELAXIS | DIDFT_MAKEINSTANCE(0), DIDOI_ASPECTPOSITION, DIMOFS_X, 0, "X-axis" },
    { &GUID_YAxis, DIDFT_RELAXIS | DIDFT_MAKEINSTANCE(1), DIDOI_ASPECTPOSITION, DIMOFS_Y, 0, "Y-axis" },
    { &GUID_ZAxis, DIDFT_RELAXIS | DIDFT_MAKEINSTANCE(2), DIDOI_ASPECTPOSITION, DIMOFS_Z, 0, "Wheel" },
    { &GUID_Button, DIDFT_PSHBUTTON | DIDFT_MAKEINSTANCE(3), 0, DIMOFS_BUTTON0, 0, "Button 0" },
    { &GUID_Button, DIDFT_PSHBUTTON | DIDFT_MAKEINSTANCE(4), 0, DIMOFS_BUTTON1, 0, "Button 1" },
    { &GUID_Button, DIDFT_PSHBUTTON | DIDFT_MAKEINSTANCE(5), 0, DIMOFS_BUTTON2, 0, "Button 2" },
};

/* where the mouse comes from: a DOS driver (INT 33h through USER32),
 * else the kernel's PS/2 driver; decided once per process */
static int msrc = -1;

static int mouse_source(void)
{
    if (msrc >= 0)
        return msrc;
    LONG sum[3];
    DWORD b;
    kbm_init();
    if (u_mouse_raw && u_mouse_raw(sum, &b))
        msrc = 2;
    else {
        u32 on = 1;
        msrc = kin(0x413, &on, NULL, NULL, NULL) == 0 ? 1 : 0;
    }
    return msrc;
}

static int mouse_attached(const struct dikind *k) { (void)k; return mouse_source() != 0; }

static void buttons_to(struct didev *d, DWORD b, DWORD ms, DWORD seq)
{
    for (int i = 0; i < 3; i++)
        di_input(d, 3 + i, (b >> i & 1) ? 0x80 : 0, ms, seq);
    d->mbtn = b;
}

static HRESULT mouse_acquire(struct didev *d)
{
    HRESULT r = take(d, 1);
    if (FAILED(r))
        return r;
    d->msrc = mouse_source();
    DWORD b = 0;
    if (d->msrc == 1) {
        struct kstate s;
        if (kstate(&s)) {
            d->kseq = s.seq;
            d->msum[0] = s.sx; d->msum[1] = s.sy; d->msum[2] = s.sz;
            b = s.buttons;
        }
    } else if (d->msrc == 2) {
        u_mouse_raw(d->msum, &b);
    }
    for (int i = 0; i < 3; i++)
        d->val[3 + i] = (b >> i & 1) ? 0x80 : 0;
    d->mbtn = b;
    return DI_OK;
}

static void mouse_unacquire(struct didev *d) { give(d, 1); }

static void mouse_ev(struct didev *d, const struct kev *e)
{
    if (e->type != 3)
        return;
    di_input(d, 0, e->dx, e->ms, e->seq);
    di_input(d, 1, e->dy, e->ms, e->seq);
    di_input(d, 2, e->dz, e->ms, e->seq);
    d->msum[0] += e->dx; d->msum[1] += e->dy; d->msum[2] += e->dz;
    if (e->code != d->mbtn)
        buttons_to(d, e->code, e->ms, e->seq);
}

static void mouse_poll(struct didev *d)
{
    if (d->msrc == 1) {
        struct kstate s;
        if (!kernel_events(d, mouse_ev) || !kstate(&s))
            return;
        d->kseq = s.seq;
        DWORD ms = GetTickCount(), seq = di_seq();     /* the movement of the lost events */
        di_input(d, 0, s.sx - d->msum[0], ms, seq);
        di_input(d, 1, s.sy - d->msum[1], ms, seq);
        di_input(d, 2, s.sz - d->msum[2], ms, seq);
        d->msum[0] = s.sx; d->msum[1] = s.sy; d->msum[2] = s.sz;
        if (s.buttons != d->mbtn)
            buttons_to(d, s.buttons, ms, seq);
        return;
    }
    if (d->msrc != 2)
        return;
    LONG s[3];
    DWORD b = d->mbtn;
    if (!u_mouse_raw(s, &b))
        return;
    LONG dx = s[0] - d->msum[0], dy = s[1] - d->msum[1], dz = s[2] - d->msum[2];
    if (!dx && !dy && !dz && b == d->mbtn)
        return;
    DWORD ms = GetTickCount(), seq = di_seq();
    di_input(d, 0, dx, ms, seq);
    di_input(d, 1, dy, ms, seq);
    di_input(d, 2, dz, ms, seq);
    memcpy(d->msum, s, sizeof s);
    if (b != d->mbtn)
        buttons_to(d, b, ms, seq);
}

const struct dikind kind_mouse = {
    &GUID_SysMouse,
    DIDEVTYPE_MOUSE | (DIDEVTYPEMOUSE_TRADITIONAL << 8),
    DI8DEVTYPE_MOUSE | (DI8DEVTYPEMOUSE_TRADITIONAL << 8),
    "Mouse", 1, 2, 3, 3, 0, 6, mouse_obj,
    mouse_attached, mouse_acquire, mouse_unacquire, mouse_poll, 0, 0,
};
