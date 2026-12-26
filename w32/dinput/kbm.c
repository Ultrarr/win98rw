/* The system keyboard and mouse for DirectInput. Both read the kernel's
 * input queue (kernel/input.c, common/vendor/input.h): key changes with
 * their time, and the movements of the kernel's PS/2 mouse driver. With a
 * DOS mouse driver the mouse comes from INT 33h instead, through USER32
 * (W98RW_MouseRaw). Exclusive use goes through USER32
 * (W98RW_InputExclusive), which hides the cursor for an exclusive mouse.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "di.h"
#include "../../common/vendor/drivers.h"
#include "../../common/vendor/input.h"

struct kstate { u8 keys[32]; u32 seq; LONG sum[3]; u8 buttons, flags, pad[2]; };

static int kstate(struct kstate *s)
{
    memset(s, 0, sizeof *s);
    return vendor(W98RW_INPUT_STATE, NULL, NULL, NULL, (u32)s) == 0;
}

/* sequence numbers for input that does not come from the kernel queue
 * (INT 33h): after the kernel's, so the order across devices holds */
static DWORD own_seq;

DWORD di_seq(void)
{
    u32 b = 0, c = 0;
    if (vendor(W98RW_INPUT_VERSION, &b, &c, NULL, 0) == 0 && (int)(c - own_seq) > 0)
        own_seq = c;
    return own_seq++;
}

/* USER32's side: exclusive use, the cursor, INT 33h */
static BOOL (WINAPI *u_exclusive)(int dev, BOOL on);
static BOOL (WINAPI *u_mouse_raw)(LONG *sum, DWORD *buttons);

/* where the kernel keeps the number of the queue's next event and its
 * events; NULL without the kernel */
static const volatile u32 *q_next;
static const volatile struct w98rw_input_event *q_ring;

void kbm_init(void)
{
    static int done;
    if (done)
        return;
    done = 1;
    HMODULE k = GetModuleHandleA("KERNEL32.DLL");
    const volatile u32 *(WINAPI *next)(void) = (void *)GetProcAddress(k, "W98RW_InputSeqAddr");
    const volatile void *(WINAPI *ring)(void) = (void *)GetProcAddress(k, "W98RW_InputRing");
    if (next && ring && (q_ring = ring()) != NULL)
        q_next = next();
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
static int kernel_events(struct didev *d, void (*fn)(struct didev *, const struct w98rw_input_event *))
{
    int lost = 0;
    while (d->kseq != *q_next) {
        struct w98rw_input_event e = q_ring[d->kseq % W98RW_INPUT_RING];
        u32 next = *q_next;             /* after the copy: input.h */
        if (next - d->kseq > W98RW_INPUT_RING) {
            lost = 1;
            if (d->bufsize)
                d->overflow = 1;
            d->kseq = next - W98RW_INPUT_RING;
            continue;
        }
        d->kseq++;
        fn(d, &e);
    }
    return lost;
}

/* d goes on from the state s of the kernel's keys and mouse */
static void queue_from(struct didev *d, const struct kstate *s)
{
    d->kseq = s->seq;
    d->next = q_next;
}

/* ============================================================ keyboard */

#define KS(dik, scan, name) { &GUID_Key, DIDFT_PSHBUTTON | DIDFT_MAKEINSTANCE(dik), 0, dik, scan, name }
#define K(dik, name) KS(dik, dik, name)
#define KE(dik, name) KS(dik, 0xE000 | ((dik) & 0x7F), name)

static const struct diobj kbd_obj[] = {
    K(0x01, "Esc"), K(0x02, "1"), K(0x03, "2"), K(0x04, "3"), K(0x05, "4"),
    K(0x06, "5"), K(0x07, "6"), K(0x08, "7"), K(0x09, "8"), K(0x0A, "9"),
    K(0x0B, "0"), K(0x0C, "-"), K(0x0D, "="), K(0x0E, "Backspace"),
    K(0x0F, "Tab"), K(0x10, "Q"), K(0x11, "W"), K(0x12, "E"), K(0x13, "R"),
    K(0x14, "T"), K(0x15, "Y"), K(0x16, "U"), K(0x17, "I"), K(0x18, "O"),
    K(0x19, "P"), K(0x1A, "["), K(0x1B, "]"), K(0x1C, "Enter"), K(0x1D, "Ctrl"),
    K(0x1E, "A"), K(0x1F, "S"), K(0x20, "D"), K(0x21, "F"), K(0x22, "G"),
    K(0x23, "H"), K(0x24, "J"), K(0x25, "K"), K(0x26, "L"), K(0x27, ";"),
    K(0x28, "'"), K(0x29, "`"), K(0x2A, "Shift"), K(0x2B, "\\"), K(0x2C, "Z"),
    K(0x2D, "X"), K(0x2E, "C"), K(0x2F, "V"), K(0x30, "B"), K(0x31, "N"),
    K(0x32, "M"), K(0x33, ","), K(0x34, "."), K(0x35, "/"),
    K(0x36, "Right Shift"), K(0x37, "Num *"), K(0x38, "Alt"), K(0x39, "Space"),
    K(0x3A, "Caps Lock"), K(0x3B, "F1"), K(0x3C, "F2"), K(0x3D, "F3"),
    K(0x3E, "F4"), K(0x3F, "F5"), K(0x40, "F6"), K(0x41, "F7"), K(0x42, "F8"),
    K(0x43, "F9"), K(0x44, "F10"), K(0x45, "Num Lock"), K(0x46, "Scroll Lock"),
    K(0x47, "Num 7"), K(0x48, "Num 8"), K(0x49, "Num 9"), K(0x4A, "Num -"),
    K(0x4B, "Num 4"), K(0x4C, "Num 5"), K(0x4D, "Num 6"), K(0x4E, "Num +"),
    K(0x4F, "Num 1"), K(0x50, "Num 2"), K(0x51, "Num 3"), K(0x52, "Num 0"),
    K(0x53, "Num Del"), K(0x56, "<"), K(0x57, "F11"), K(0x58, "F12"),
    KE(0x9C, "Num Enter"), KE(0x9D, "Right Ctrl"), KE(0xB5, "Num /"), KE(0xB7, "Prnt Scrn"),
    KE(0xB8, "Right Alt"), KS(0xC5, 0xE11D, "Pause"), KE(0xC7, "Home"), KE(0xC8, "Up"), KE(0xC9, "Page Up"),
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

/* key i in the kernel's key map, as di_input takes it */
static LONG key_down(const struct kstate *s, int i)
{
    WORD c = kbd_obj[i].ofs;
    return (s->keys[c >> 3] >> (c & 7) & 1) ? 0x80 : 0;
}

static int kbd_attached(const struct dikind *k) { return 1; }

static HRESULT kbd_acquire(struct didev *d)
{
    HRESULT r = take(d, 0);
    if (FAILED(r))
        return r;
    kbd_index();
    struct kstate s;
    if (q_next && kstate(&s)) {
        queue_from(d, &s);
        for (int i = 0; i < NKBD; i++)
            d->o[i].val = key_down(&s, i);
    }
    return DI_OK;
}

static void kbd_unacquire(struct didev *d) { give(d, 0); }

static void kbd_event(struct didev *d, const struct w98rw_input_event *e)
{
    if (e->type != W98RW_KEY_DOWN && e->type != W98RW_KEY_UP)
        return;
    int i = kbd_idx_of[e->code];
    if (i >= 0)
        di_input(d, i, e->type == W98RW_KEY_DOWN ? 0x80 : 0, e->ms, e->seq);
}

/* after lost events the state comes from the kernel's key map */
static void kbd_poll(struct didev *d)
{
    struct kstate s;
    if (!d->next || !kernel_events(d, kbd_event) || !kstate(&s))
        return;
    d->kseq = s.seq;                /* what came meanwhile is in the map */
    DWORD ms = GetTickCount(), seq = di_seq();
    for (int i = 0; i < NKBD; i++)
        di_input(d, i, key_down(&s, i), ms, seq);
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

/* where the mouse comes from: 2 a DOS driver (INT 33h through USER32),
 * else 1 the kernel's PS/2 driver, 0 none; decided once per process */
static int mouse_source(void)
{
    static int msrc = -1;
    if (msrc >= 0)
        return msrc;
    LONG sum[3];
    DWORD b;
    kbm_init();
    if (u_mouse_raw && u_mouse_raw(sum, &b))
        msrc = 2;
    else {
        u32 on = 1;
        msrc = vendor(W98RW_INPUT_PS2_MOUSE, &on, NULL, NULL, 0) == 0 ? 1 : 0;
    }
    return msrc;
}

static int mouse_attached(const struct dikind *k) { return mouse_source() != 0; }

static void mouse_buttons(struct didev *d, DWORD b, DWORD ms, DWORD seq)
{
    if (b == d->mbtn)
        return;
    d->mbtn = b;
    for (int i = 0; i < 3; i++)
        di_input(d, 3 + i, (b >> i & 1) ? 0x80 : 0, ms, seq);
}

/* the mouse is now at these running sums with these buttons */
static void mouse_to(struct didev *d, const LONG sum[3], DWORD b, DWORD ms, DWORD seq)
{
    for (int i = 0; i < 3; i++)
        di_input(d, i, sum[i] - d->msum[i], ms, seq);
    memcpy(d->msum, sum, sizeof d->msum);
    mouse_buttons(d, b, ms, seq);
}

static HRESULT mouse_acquire(struct didev *d)
{
    HRESULT r = take(d, 1);
    if (FAILED(r))
        return r;
    DWORD b = 0;
    if (mouse_source() == 1) {
        struct kstate s;
        if (q_next && kstate(&s)) {
            queue_from(d, &s);
            memcpy(d->msum, s.sum, sizeof d->msum);
            b = s.buttons;
        }
    } else if (mouse_source() == 2) {
        u_mouse_raw(d->msum, &b);
    }
    for (int i = 0; i < 3; i++)
        d->o[3 + i].val = (b >> i & 1) ? 0x80 : 0;
    d->mbtn = b;
    return DI_OK;
}

static void mouse_unacquire(struct didev *d) { give(d, 1); }

static void mouse_ev(struct didev *d, const struct w98rw_input_event *e)
{
    if (e->type != W98RW_MOUSE)
        return;
    const LONG by[3] = { e->dx, e->dy, e->dz };
    for (int i = 0; i < 3; i++)
        if (by[i]) {
            d->msum[i] += by[i];
            di_input(d, i, by[i], e->ms, e->seq);
        }
    mouse_buttons(d, e->code, e->ms, e->seq);
}

static void mouse_poll(struct didev *d)
{
    struct kstate s;
    DWORD b = d->mbtn;
    switch (mouse_source()) {
    case 1:
        if (!d->next || !kernel_events(d, mouse_ev) || !kstate(&s))
            return;
        d->kseq = s.seq;            /* the movement of the lost events */
        b = s.buttons;
        break;
    case 2:
        if (!u_mouse_raw(s.sum, &b) || (!memcmp(s.sum, d->msum, sizeof d->msum) && b == d->mbtn))
            return;
        break;
    default:
        return;
    }
    DWORD ms = GetTickCount();
    mouse_to(d, s.sum, b, ms, di_seq());
}

const struct dikind kind_mouse = {
    &GUID_SysMouse,
    DIDEVTYPE_MOUSE | (DIDEVTYPEMOUSE_TRADITIONAL << 8),
    DI8DEVTYPE_MOUSE | (DI8DEVTYPEMOUSE_TRADITIONAL << 8),
    "Mouse", 1, 2, 3, 3, 0, 6, mouse_obj,
    mouse_attached, mouse_acquire, mouse_unacquire, mouse_poll, 0, 0,
};
