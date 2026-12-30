/* USER32.DLL for win98rw: the keyboard.
 *
 * Keyboard input comes from the kernel's queue of key events (vendor API
 * 411h, kernel/input.c), the same one DirectInput reads: each change of a
 * key gives WM_KEYDOWN or WM_KEYUP with its own scan code, Shift, Ctrl and
 * Alt included, USER32 repeats a held key itself, TranslateMessage adds
 * WM_CHAR from USER32's layouts (kbd.c) by the virtual key and the key
 * states, wherever the message came from, and GetAsyncKeyState is the keys'
 * state as the kernel last said. Without the kernel's queue the keys come
 * from the BIOS (INT 16h) as before.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "msgint.h"

static u8 keystate[256];

static const u8 scan_vk[0x59] = {
    0, VK_ESCAPE, '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', VK_OEM_MINUS, VK_OEM_PLUS, VK_BACK, VK_TAB,
    'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', VK_OEM_4, VK_OEM_6, VK_RETURN, VK_CONTROL, 'A', 'S',
    'D', 'F', 'G', 'H', 'J', 'K', 'L', VK_OEM_1, VK_OEM_7, VK_OEM_3, VK_SHIFT, VK_OEM_5, 'Z', 'X', 'C', 'V',
    'B', 'N', 'M', VK_OEM_COMMA, VK_OEM_PERIOD, VK_OEM_2, VK_SHIFT, VK_MULTIPLY, VK_MENU, VK_SPACE, VK_CAPITAL,
    VK_F1, VK_F2, VK_F3, VK_F4, VK_F5,
    VK_F6, VK_F7, VK_F8, VK_F9, VK_F10, VK_NUMLOCK, VK_SCROLL, VK_HOME, VK_UP, VK_PRIOR, VK_SUBTRACT, VK_LEFT,
    VK_CLEAR, VK_RIGHT, VK_ADD, VK_END, VK_DOWN, VK_NEXT, VK_INSERT, VK_DELETE, 0, 0, VK_OEM_102, VK_F11, VK_F12,
};

u8 bios_flags(void)
{
    u32 a = 0x417;
    u8 v;
    __asm__ volatile("" : "+r"(a));
    __asm__ volatile("movb (%1), %0" : "=q"(v) : "r"(a) : "memory");
    return v;
}

/* A BIOS key (INT 16h AH=10h) as a DirectInput key code: the scan code to
 * report, 80h more for a grey key; 0 for none. scan_vk has its virtual key. */
static int bios_dik(u8 scan, u8 ch)
{
    static const u8 grey[] = {      /* 73h-A6h: with Ctrl (73h on) and with Alt (97h on), Ctrl+Tab, Alt+Tab, Alt+Enter */
        0xCB, 0xCD, 0xCF, 0xD1, 0xC7, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13,
        0xC9, 0x57, 0x58, 0x57, 0x58, 0x57, 0x58, 0x57, 0x58, 0xC8, 0, 0, 0, 0xD0, 0xD2, 0xD3, 0x0F, 0, 0,
        0xC7, 0xC8, 0xC9, 0, 0xCB, 0, 0xCD, 0, 0xCF, 0xD0, 0xD1, 0xD2, 0xD3, 0, 0x0F, 0x9C,
    };
    _Static_assert(sizeof grey == 0xA6 - 0x73 + 1, "one for each code");
    if (scan >= 0x54 && scan <= 0x71)
        return 0x3B + (scan - 0x54) % 10;       /* F1-F10 with Shift, Ctrl, Alt */
    if (scan >= 0x73 && scan <= 0xA6)
        return grey[scan - 0x73];
    if (scan == 0xE0)
        return 0x9C;                            /* the keypad's Enter */
    return scan < sizeof scan_vk ? scan | (ch == 0xE0 ? 0x80 : 0) : 0;
}

struct wnd *key_target(void)
{
    if (focus_w && W(focus_w->h))
        return focus_w;
    if (active_w && W(active_w->h))
        return active_w;
    return NULL;
}

void kbd_shift_state(u8 fl, int key);   /* kbd.c */
u8 kbd_char(int vk, u8 fl);
u8 kbd_key_top(int vk);
int kbd_key_of(u8 c);
int kbd_altgr(void);

/* The process that set SPI_SETSCREENSAVERRUNNING: Alt+Tab, Alt+Esc and
 * Ctrl+Esc do nothing meanwhile, in any program, and the program gets the
 * key's release only (Windows 98 SE, SCRPROBE /K). SE leaves the parameter
 * set when that process ends without clearing it; here the keys come back. */
DWORD keys_locked;
static int locked_vk, locked_back;      /* the last such key, for W98RW_UserSwitchKey */
int alt_alone;

/* the user's key or button went to process pid: it may take the foreground */
void user_input(DWORD pid)
{
    fg_input_pid = pid;
    fg_input_ms = GetTickCount();
}

/* Ctrl+Esc: SC_TASKLIST to the shell hook window. The key is the user's
 * input to the shell, so the shell's process may take the foreground
 * (open the Start menu over a full-screen game, which then gets
 * WM_ACTIVATEAPP FALSE), as in Windows 98; without that right the foreground
 * lock kept the game active and the menu opened behind it. */
static void tasklist_key(void)
{
    user_input(W(shell_hook)->pid);
    post(shell_hook, WM_SYSCOMMAND, SC_TASKLIST, 0);
}

/* Alt+Tab (Shift+Alt+Tab back) goes to the next task window: the active
 * window first, then the other windows of the taskbar in Z order when Alt
 * went down, so that tapping Alt+Tab goes back and forth between the last
 * two and holding Alt walks the list. A minimized window is activated and
 * then gets SC_RESTORE, as on Windows 98 SE (FSPROBE: a full-screen
 * DirectDraw window that minimized itself, still topmost in Z order, comes
 * back on the second Alt+Tab). From the desktop or the taskbar the first
 * window of the list is next. There is no switcher box (yet). */
static HWND tab_list[32];
static int tab_n, tab_i, tab_seq;
static int in_tab_list(struct wnd *w) { return SHELL_TOP(w) && ISVIS(w) && !(w->style & WS_DISABLED); }
static struct wnd *active_task(void)
{
    struct wnd *a = active_w;
    while (a && a->owner)
        a = a->owner;
    return a;
}

static void alt_tab(int back)
{
    alt_alone = 0;
    struct wnd *a = active_task();
    if (!tab_seq) {
        tab_n = 0;
        if (a && in_tab_list(a))
            tab_list[tab_n++] = a->h;
        tab_i = tab_n - 1;
        for (struct wnd *s = desktop->child; s && tab_n < 32; s = s->next)
            if (s != a && in_tab_list(s))
                tab_list[tab_n++] = s->h;
        tab_seq = 1;
    }
    if (!tab_n)
        return;
    tab_i = tab_i < 0 ? (back ? tab_n - 1 : 0) : (tab_i + (back ? tab_n - 1 : 1)) % tab_n;
    struct wnd *t = W(tab_list[tab_i]);
    if (!t || (t == a && !t->iconic))
        return;
    activate(t, ACT_USER);
    if ((t = W(tab_list[tab_i])) != NULL && t->iconic)
        post(t->h, WM_SYSCOMMAND, SC_RESTORE, 0);
}

/* The kernel's keyboard state (vendor API 412h, kernel/input.c): which
 * keys are down, as DirectInput key codes (the scan code, 80h after E0h).
 * The BIOS only says that a key was typed, so a key goes up (WM_KEYUP)
 * when the kernel sees it released: games that move while an arrow is
 * held (GTA) need the time between down and up. Without the kernel's
 * queue the up follows the down at once, as before. */
static int kernel_keys(u8 keys[32])
{
    static int broken;
    u8 buf[52];
    if (broken || vendor(W98RW_INPUT_STATE, NULL, NULL, NULL, (u32)buf)) {
        broken = 1;
        return 0;
    }
    memcpy(keys, buf, 32);
    return 1;
}

/* the keys we said went down and not yet up, by DirectInput key code:
 * the message's virtual key, 0 for none */
static struct { u16 vk; u8 hot; LPARAM lp; } held[256];     /* hot: a hot key, no window got it */
static u8 mods;                     /* BIOS shift flags last seen: 1-2 Shift, 4 Ctrl, 8 Alt */
static int nheld;                   /* how many keys other than Shift, Ctrl, Alt are held */
#define IS_MOD(dik) ((dik) == 0x2A || (dik) == 0x36 || (dik) == 0x1D || (dik) == 0x38)
static int held_shift(void) { return held[0x2A].vk || held[0x36].vk; }
static int held_ctrl(void) { return held[0x1D].vk || held[0x9D].vk; }
static int held_alt(void) { return held[0x38].vk || held[0xB8].vk; }

/* a key message's lParam: the key's place, and Alt */
#define LP_ALT (1 << 29)
#define LP_EXT (1 << 24)
static LPARAM key_lp(int scan, int ext, int alt) { return 1 | (LPARAM)scan << 16 | (ext ? LP_EXT : 0) | (alt ? LP_ALT : 0); }

/* Alt pressed and released with nothing between opens the menu
 * (DefWindowProc); another key, a click or Alt+Tab makes it a shift key */
int alt_released;
static void alt_watch(int vk, int down, int others)
{
    if (vk != VK_MENU)
        alt_alone = down ? 0 : alt_alone;
    else if (down)
        alt_alone = !others;
    else {
        alt_released = alt_alone;
        alt_alone = 0;
    }
}

/* Is it one of the system's (WM_SYSKEYDOWN, WM_SYSKEYUP)? alt and ctrl as
 * they are after the key. F10 is, a key with Alt but without Ctrl (Ctrl's
 * own release is not), and one for a window without the focus. Alt let go is one only when no other key
 * was pressed meanwhile (alt_alone, before alt_watch). */
static int key_sys(int vk, int down, int alt, int ctrl)
{
    if (vk == VK_F10 || !focus_w)
        return 1;
    if (vk == VK_MENU && !down)
        return alt_alone && !ctrl;
    return alt && !ctrl && (down || vk != VK_CONTROL);
}

/* The Windows key let go with no other key pressed since it went down opens
 * the Start menu, whatever Shift, Ctrl and Alt do, unless a program holds
 * the system's keys back (Windows 98 SE, HOTKPROB). */
#define IS_WIN(vk) ((vk) == VK_LWIN || (vk) == VK_RWIN)
static int win_alone;
static void win_watch(int vk, int down, int again)
{
    if (down)
        win_alone = IS_WIN(vk) && (!again || win_alone);
}

/* 1: vk's release opens the Start menu, and its message goes there too */
static int win_released(int vk)
{
    int open = IS_WIN(vk) && win_alone && !keys_locked && shell_hook && W(shell_hook);
    if (IS_WIN(vk))
        win_alone = 0;
    return open;
}

static void key_up(int dik)
{
    int vk = held[dik].vk;
    if (!vk)
        return;
    held[dik].vk = 0;
    if (win_released(vk)) {
        nheld--;
        post_key(W(shell_hook), WM_KEYUP, vk, held[dik].lp | 0xC0000000);
        tasklist_key();
        return;
    }
    int alt = held_alt(), syskey = key_sys(vk, 0, alt, held_ctrl());
    alt_watch(vk, 0, 0);
    post_key(key_target(), syskey ? WM_SYSKEYUP : WM_KEYUP, vk,
             (held[dik].lp & ~LP_ALT) | (held[dik].hot ? 0x80000000 : 0xC0000000) | (alt ? LP_ALT : 0));
    if (!IS_MOD(dik))
        nheld--;
}

/* the key is down, whoever got it */
static void key_held(int dik, int vk, LPARAM lp, int hot)
{
    if (!held[dik].vk && !IS_MOD(dik))
        nheld++;
    held[dik].vk = (u16)vk;
    held[dik].lp = lp;
    held[dik].hot = (u8)hot;
}

/* shifts: as the BIOS's flags */
static void key_down(int dik, int vk, u8 shifts, LPARAM lp)
{
    int syskey = key_sys(vk, 1, shifts & 8, shifts & 4);
    struct wnd *t = key_target();
    if (t)
        user_input(t->pid);
    if (held[dik].vk && held[dik].vk != vk)
        key_up(dik);
    if (!held[dik].vk)                  /* not a repeat */
        alt_watch(vk, 1, nheld || held_shift() || held_ctrl());
    post_key(t, syskey ? WM_SYSKEYDOWN : WM_KEYDOWN, vk, lp | (held[dik].vk ? 0x40000000 : 0));
    key_held(dik, vk, lp, 0);
}

/* A program's hot key: no window gets the press, the release goes as ever.
 * None works while the system's keys are held back. */
static int hot_key(int dik, int vk, u8 shifts, int win, LPARAM lp)
{
    if (keys_locked || !hotkey_down(vk, shifts, win))
        return 0;
    alt_watch(vk, 1, 1);
    key_held(dik, vk, lp, 1);
    return 1;
}

static int locked_key(int dik, int vk, u8 shifts, LPARAM lp)
{
    int alt = (shifts & 8) != 0, ctrl = (shifts & 4) != 0;
    if (!keys_locked || !((alt && !ctrl && (vk == VK_TAB || vk == VK_ESCAPE)) || (ctrl && vk == VK_ESCAPE)))
        return 0;
    alt_alone = 0;
    locked_vk = vk;
    locked_back = (shifts & 3) != 0;
    if (!held[dik].vk)
        key_held(dik, vk, lp, 0);
    return 1;
}

/* Is the key one of the system's own (Alt+Tab, Ctrl+Esc)? Then it is done
 * here, or kept for the program that has locked them. */
static int switch_key(int dik, int vk, u8 shifts, LPARAM lp)
{
    if (locked_key(dik, vk, shifts, lp))
        return 1;
    if (vk == VK_TAB && (shifts & 0x0C) == 8)
        alt_tab((shifts & 3) != 0);
    else if (vk == VK_ESCAPE && (shifts & 4) && shell_hook && W(shell_hook))
        tasklist_key();
    else
        return 0;
    return 1;
}

/* DDRAW.DLL holds the keys in exclusive mode and does what the user asked
 * for when the release reaches the program's window. A program that keeps
 * the release from its window cannot be left (Windows 98 SE, SCRPROBE /D).
 * With no other window Alt+Tab goes to the desktop (SCRPROBE /A); a window
 * alone that is not in exclusive mode stays. */
EXPORT void WINAPI W98RW_UserSwitchKey(int vk)
{
    if (!keys_locked || vk != locked_vk)
        return;
    keys_locked = 0;
    locked_vk = 0;
    if (vk == VK_TAB) {
        struct wnd *a = active_task();
        alt_tab(locked_back);
        if (tab_n == 1 && a && a->h == tab_list[0] && active_task() == a && W(GetShellWindow()) != desktop)
            activate(W(GetShellWindow()), ACT_USER);
        if (!held_alt())
            tab_seq = 0;
    } else if (held_ctrl() && shell_hook && W(shell_hook))
        tasklist_key();
}

/* Shift, Ctrl and Alt alone never reach the BIOS's buffer: their messages
 * come from the BIOS's shift flags */
static void mod_keys(u8 f)
{
    static const struct { u8 mask, dik, vk; } m[] = {
        { 2, 0x2A, VK_SHIFT }, { 1, 0x36, VK_SHIFT }, { 4, 0x1D, VK_CONTROL }, { 8, 0x38, VK_MENU },
    };
    u8 ch = (u8)((f ^ mods) & 0x0F);
    mods = (u8)(f & 0x0F);
    for (u32 i = 0; i < sizeof m / sizeof *m; i++) {
        if (!(ch & m[i].mask))
            continue;
        if (f & m[i].mask) {
            if (!held[m[i].dik].vk)
                key_down(m[i].dik, m[i].vk, f, key_lp(m[i].dik, 0, f & 8));
        } else
            key_up(m[i].dik);
    }
}

void kbd_poll_bios(void)
{
    u8 f0 = bios_flags();
    if (!(f0 & 8))
        tab_seq = 0;                    /* Alt is up: the next Alt+Tab starts over */
    kbd_shift_state(f0, 0);
    mod_keys(f0);
    for (int n = 0; n < 16; n++) {
        struct rm r = { 0 };
        r.eax = 0x1100;
        r.flags = 0x40;
        bios(0x16, &r);
        if (r.flags & 0x40)                     /* ZF: no key */
            break;
        memset(&r, 0, sizeof r);
        r.eax = 0x1000;
        bios(0x16, &r);
        u8 scan = (u8)(r.eax >> 8), ch = (u8)r.eax;
        int dik = bios_dik(scan, ch), rs = dik & 0x7F, vk = scan_vk[rs];
        if (!vk)
            continue;
        u8 fl = bios_flags();
        kbd_shift_state(fl, 1);
        LPARAM lp = key_lp(rs, dik & 0x80, fl & 8);
        if (switch_key(dik, vk, fl, lp) || hot_key(dik, vk, fl, 0, lp))
            continue;
        key_down(dik, vk, fl, lp);
    }
    /* up: what the kernel no longer sees down (without it, at once) */
    if (!nheld)
        return;
    u8 k[32];
    int have = kernel_keys(k);
    for (int i = 0; i < 256 && nheld; i++)
        if (held[i].vk && !IS_MOD(i) && (!have || !(k[i >> 3] & 1 << (i & 7))))
            key_up(i);
}

/* ------------------------------------- keys from the kernel's queue */

int kin_keys = -1;
const volatile u32 *kin_next;
static u8 kdown[32];                /* the keys down, by DirectInput code */
static u8 async_ks[256];            /* 80h down, 1 pressed since the last look */
#define PREVIOUS_DOWN 4             /* bit 30 for the next injected key */
#define ASYNC_HOT 2                 /* keybd_event press consumed by a hot key */
static u8 rep_dik;                  /* the key USER32 repeats, 0 none */
static DWORD rep_at;                /* when it repeats next */
#define KDOWN(d) (kdown[(d) >> 3] & (1u << ((d) & 7)))
int kin_down(u8 d) { return KDOWN(d) != 0; }

void kin_init(void)
{
    if (kin_keys >= 0)
        return;
    u32 b = 0, c = 0;
    kin_keys = vendor(W98RW_INPUT_VERSION, &b, &c, NULL, 0) == 0;
    if (!kin_keys)
        return;
    if (!mouse_kernel)
        mouse_seq = c;              /* one reader for keys and the kernel's mouse */
    kin_next = sys.input_addr();
}

/* Shift, Ctrl, Alt as the BIOS's flags have them (1 right Shift, 2 left
 * Shift, 4 Ctrl, 8 Alt), from the keys down; the locks from the BIOS,
 * which still sees every key the desktop's VM gets */
static u8 kin_flags(void)
{
    return (u8)((KDOWN(0x36) ? 1 : 0) | (KDOWN(0x2A) ? 2 : 0) | (KDOWN(0x1D) || KDOWN(0x9D) ? 4 : 0) |
                (KDOWN(0x38) || KDOWN(0xB8) ? 8 : 0) | (bios_flags() & 0x70));
}

/* the virtual key of DirectInput key d (fl: kin_flags) */
static int dik_vk(u8 d, u8 fl)
{
    static const u8 pad[13] = { VK_NUMPAD7, VK_NUMPAD8, VK_NUMPAD9, VK_SUBTRACT, VK_NUMPAD4, VK_NUMPAD5,
                                VK_NUMPAD6, VK_ADD, VK_NUMPAD1, VK_NUMPAD2, VK_NUMPAD3, VK_NUMPAD0, VK_DECIMAL };
    if (d >= 0x47 && d <= 0x53 && (fl & 0x20))
        return pad[d - 0x47];       /* the keypad with Num Lock */
    if (d < sizeof scan_vk)
        return scan_vk[d];
    switch (d) {
    case 0x9C: return VK_RETURN;
    case 0x9D: return VK_CONTROL;
    case 0xB5: return VK_DIVIDE;
    case 0xB7: return VK_SNAPSHOT;
    case 0xB8: return VK_MENU;
    case 0xC5: return VK_PAUSE;
    case 0xDB: return VK_LWIN;
    case 0xDC: return VK_RWIN;
    case 0xDD: return VK_APPS;
    }
    if (d >= 0xC7 && d <= 0xD3)
        return scan_vk[d & 0x7F];   /* the grey keys: Home ... Delete */
    return 0;
}

/* Mouse messages include injected modifiers before the program has
 * read the corresponding key messages. Do not consume the press bit. */
u8 mouse_modifiers(void)
{
    return bios_flags() | ((async_ks[VK_SHIFT] & 0x80) ? 3 : 0) |
           ((async_ks[VK_CONTROL] & 0x80) ? 4 : 0);
}

static void async_set(int vk, int down)
{
    if (down)
        async_ks[vk] = 0x81 | PREVIOUS_DOWN;
    else
        async_ks[vk] &= 1;
}

/* a key went down or up (DirectInput code d) */
static void one_key(u8 d, int down)
{
    u8 bit = (u8)(1u << (d & 7));
    int was = KDOWN(d) != 0;
    kdown[d >> 3] = down ? kdown[d >> 3] | bit : kdown[d >> 3] & (u8)~bit;
    u8 fl = kin_flags();
    int vk = dik_vk(d, fl), mod = vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU;
    if (!vk)
        return;
    if (mod) {                      /* the side's key and both together */
        int side = vk == VK_SHIFT ? (d == 0x36 ? VK_RSHIFT : VK_LSHIFT) :
                   vk == VK_CONTROL ? (d & 0x80 ? VK_RCONTROL : VK_LCONTROL) : (d & 0x80 ? VK_RMENU : VK_LMENU);
        async_set(side, down);
        async_set(vk, down || (vk == VK_SHIFT ? (fl & 3) : vk == VK_CONTROL ? (fl & 4) : (fl & 8)));
    } else
        async_set(vk, down);
    if (!(fl & 8))
        tab_seq = 0;                /* Alt is up: the next Alt+Tab starts over */
    if (!down) {
        if (rep_dik == d)
            rep_dik = 0;
        key_up(d);
        if (mod)
            kbd_shift_state(fl, 0);     /* a layout switch (Alt+Shift) */
        return;
    }
    if (was)
        return;
    int ext = ((d & 0x80) && d != 0xC5) || d == 0x45;    /* Num Lock has the bit, Pause does not */
    u8 rs = d & 0x7F;
    LPARAM lp = key_lp(rs, ext, fl & 8);
    kbd_shift_state(fl, !mod);
    win_watch(vk, 1, 0);
    if (mod) {
        key_down(d, vk, fl, lp);
        return;
    }
    if (switch_key(d, vk, fl, lp))
        return;
    if (hot_key(d, vk, fl, !IS_WIN(vk) && (KDOWN(0xDB) || KDOWN(0xDC)), lp)) {
        rep_dik = 0;                    /* nor does the key before it repeat */
        return;
    }
    key_down(d, vk, fl, lp);
    if (vk != VK_CAPITAL && vk != VK_NUMLOCK && vk != VK_SCROLL && vk != VK_PAUSE) {
        rep_dik = d;
        rep_at = GetTickCount() + key_delay_ms();
    }
}

/* AltGr: the right Alt key of a layout that has characters on it presses the
 * left Ctrl key first and lets it go first */
void kin_key(u8 d, int down)
{
    static int with_ctrl;
    if (d == 0xB8 && down && !KDOWN(d) && !KDOWN(0x1D) && kbd_altgr()) {
        with_ctrl = 1;
        one_key(0x1D, 1);
    } else if (d == 0xB8 && !down && with_ctrl) {
        with_ctrl = 0;
        one_key(0x1D, 0);
    }
    one_key(d, down);
}

/* the held key repeats as the keyboard's own repeat would (the kernel
 * passes on changes only): SPI_GETKEYBOARDDELAY, then SPI_GETKEYBOARDSPEED */
void kin_repeat(void)
{
    if (!rep_dik || !held[rep_dik].vk || (int)(GetTickCount() - rep_at) < 0)
        return;
    rep_at = GetTickCount() + key_repeat_ms();
    key_down(rep_dik, held[rep_dik].vk, kin_flags(), held[rep_dik].lp);
}

/* The BIOS of the desktop's VM still reads every key into its buffer;
 * nobody takes them from there now, so it is emptied (head = tail) */
void bios_kbd_flush(void)
{
    u32 a = 0x41A;
    __asm__ volatile("" : "+r"(a));
    __asm__ volatile("movw 2(%0), %%ax\n\tmovw %%ax, (%0)" :: "r"(a) : "eax", "memory");
}

/* Alt held and a number on the keypad: that character when Alt goes up. The
 * places count, not the keys, and the grey keys are none of them. A number
 * is one of the OEM code page, with a zero in front of the ANSI one; any
 * other key starts it again. */
static u8 number;
static int number_ansi, number_len;
static void number_key(const MSG *m)
{
    static const char digits[] = "789-456+1230";
    u8 scan = (u8)(m->lParam >> 16);
    char d = scan >= 0x47 && scan <= 0x52 && !(m->lParam & LP_EXT) ? digits[scan - 0x47] : 0;
    if (m->message != WM_SYSKEYDOWN || !(m->lParam & LP_ALT) || d < '0') {
        number = 0;
        number_len = 0;
        return;
    }
    if (!number_len++)
        number_ansi = d == '0';
    number = (u8)(number * 10 + d - '0');
}

static u8 number_end(void)
{
    char c = (char)number;
    if (!number_ansi)
        OemToCharBuffA(&c, &c, 1);
    number = 0;
    number_len = 0;
    return (u8)c;
}

static u8 state_flags(const BYTE *ks)
{
    return (u8)((ks[VK_SHIFT] & 0x80 ? 3 : 0) | (ks[VK_CONTROL] & 0x80 ? 4 : 0) | (ks[VK_MENU] & 0x80 ? 8 : 0) |
                (ks[VK_CAPITAL] & 1 ? 0x40 : 0));
}

EXPORT BOOL WINAPI TranslateMessage(const MSG *m)
{
    if (m->message != WM_KEYDOWN && m->message != WM_SYSKEYDOWN && m->message != WM_KEYUP && m->message != WM_SYSKEYUP)
        return FALSE;
    u8 ch = 0;
    UINT to = WM_CHAR;
    if (m->message == WM_KEYUP || m->message == WM_SYSKEYUP) {
        if (m->wParam == VK_MENU)
            ch = number_end();
    } else if (!(m->lParam & 0x80000000)) {
        BYTE ks[256];
        GetKeyboardState(ks);
        number_key(m);
        ch = m->wParam < 256 ? kbd_char((int)m->wParam, state_flags(ks)) : 0;
        to = m->message == WM_SYSKEYDOWN ? WM_SYSCHAR : WM_CHAR;
        if (number_len)
            ch = 0;
    }
    if (ch)
        post_first(m->hwnd, to, ch, m->lParam);
    return TRUE;
}

/* The locks are the BIOS's flags, which every program and DOS see */
static u8 lock_flag(int vk) { return vk == VK_CAPITAL ? 0x40 : vk == VK_NUMLOCK ? 0x20 : vk == VK_SCROLL ? 0x10 : 0; }
static void set_lock(int vk, int on)
{
    u32 a = 0x417;
    __asm__ volatile("" : "+r"(a));
    if (on)
        __asm__ volatile("orb %1, (%0)" :: "r"(a), "q"(lock_flag(vk)) : "memory", "cc");
    else
        __asm__ volatile("andb %1, (%0)" :: "r"(a), "q"((u8)~lock_flag(vk)) : "memory", "cc");
}

/* The mouse buttons as GetKeyState tells them: a program's own
 * SetKeyboardState counts until the real ones change. */
static int btn_set, btn_real;
static int btn_now(void) { return mouse_btn == btn_real ? btn_set : mouse_btn; }
static SHORT key_is(int down) { return down ? (SHORT)0xFF80 : 0; }

/* the left or right key of Shift, Ctrl and Alt is down: Windows 98 SE does
 * not tell them apart (GetKeyState says 0), here they answer */
static int side_down(int vk)
{
    static const u8 dik[] = { 0x2A, 0x36, 0x1D, 0x9D, 0x38, 0xB8 };
    return vk >= VK_LSHIFT && vk <= VK_RMENU && kin_down(dik[vk - VK_LSHIFT]);
}

/* the keys as the messages read so far say; the low bit turns with every
 * press, for the locks it is their state */
EXPORT SHORT WINAPI GetKeyState(int vk)
{
    switch (vk) {
    case VK_LBUTTON: return key_is(btn_now() & 1);
    case VK_RBUTTON: return key_is(btn_now() & 2);
    case VK_MBUTTON: return key_is(btn_now() & 4);
    }
    if (vk < 0 || vk > 255)
        return 0;
    int turned = lock_flag(vk) ? (bios_flags() & lock_flag(vk)) != 0 : keystate[vk] & 1;
    return (SHORT)(key_is((keystate[vk] & 0x80) || side_down(vk)) | turned);
}
/* The key now, whether or not the program reads its messages (games that
 * only poll): from the kernel's events, looked at here; the low bit says
 * it went down since the last look, as in Windows 98 */
EXPORT SHORT WINAPI GetAsyncKeyState(int vk)
{
    input_poll();
    if (kin_keys <= 0 || vk == VK_LBUTTON || vk == VK_RBUTTON || vk == VK_MBUTTON || vk < 0 || vk > 255)
        return (GetKeyState(vk) & 0x80) ? (SHORT)0x8000 : 0;
    u8 s = async_ks[vk];
    async_ks[vk] &= (u8)~1;
    return (SHORT)((s & 0x80 ? 0x8000 : 0) | (s & 1));
}
/* Is Shift down, for the desktop as it starts: by the BIOS's flags too, for
 * a key that went down before USER32 began to listen */
EXPORT BOOL WINAPI W98RW_ShiftHeld(void) { return GetAsyncKeyState(VK_SHIFT) < 0 || (bios_flags() & 3); }

EXPORT BOOL WINAPI GetKeyboardState(BYTE *k)
{
    for (int i = 0; i < 256; i++)
        k[i] = (BYTE)(GetKeyState(i) & 0x81);
    return TRUE;
}
EXPORT BOOL WINAPI SetKeyboardState(BYTE *k)
{
    memcpy(keystate, k, 256);
    /* The previous-state bit follows SetKeyboardState on SE without
     * making GetAsyncKeyState report an actual press. */
    for (int i = 0; i < 256; i++)
        async_ks[i] = (async_ks[i] & ~PREVIOUS_DOWN) | (k[i] & 0x80 ? PREVIOUS_DOWN : 0);
    set_lock(VK_CAPITAL, k[VK_CAPITAL] & 1);
    set_lock(VK_NUMLOCK, k[VK_NUMLOCK] & 1);
    set_lock(VK_SCROLL, k[VK_SCROLL] & 1);
    btn_real = mouse_btn;
    btn_set = (k[VK_LBUTTON] & 0x80 ? 1 : 0) | (k[VK_RBUTTON] & 0x80 ? 2 : 0) | (k[VK_MBUTTON] & 0x80 ? 4 : 0);
    return TRUE;
}
EXPORT int WINAPI GetKeyboardType(int t) { return t == 0 ? 4 : t == 2 ? 12 : 0; }
/* the keys that are not where scan_vk has them: with Num Lock, and the
 * Windows keys, whose places are after E0h */
static const u8 more_places[][2] = {
    { VK_NUMPAD0, 0x52 }, { VK_NUMPAD1, 0x4F }, { VK_NUMPAD2, 0x50 }, { VK_NUMPAD3, 0x51 }, { VK_NUMPAD4, 0x4B },
    { VK_NUMPAD5, 0x4C }, { VK_NUMPAD6, 0x4D }, { VK_NUMPAD7, 0x47 }, { VK_NUMPAD8, 0x48 }, { VK_NUMPAD9, 0x49 },
    { VK_DECIMAL, 0x53 }, { VK_LWIN, 0x5B }, { VK_RWIN, 0x5C }, { VK_APPS, 0x5D }, { 0x5E, 0x5E }, { 0x5F, 0x5F },
};
EXPORT UINT WINAPI MapVirtualKeyA(UINT code, UINT type)
{
    const u32 more = sizeof more_places / sizeof *more_places;
    if (type == 0 && code) {                    /* vk -> scan */
        for (UINT s = 1; s < sizeof scan_vk; s++)
            if (scan_vk[s] == code)
                return s;
        for (u32 i = 0; i < more; i++)
            if (more_places[i][0] == code)
                return more_places[i][1];
    }
    if (type == 1) {                            /* scan -> vk */
        if (!code)
            return 0xFF;
        if (code < sizeof scan_vk && scan_vk[code])
            return scan_vk[code];
        for (u32 i = 0; i < more; i++)
            if (more_places[i][1] == code)
                return more_places[i][0];
    }
    if (type == 2 && code < 256)                /* vk -> character */
        return kbd_key_top((int)code);
    return 0;                                   /* 3 is Windows 2000's */
}
EXPORT SHORT WINAPI VkKeyScanA(CHAR c) { return (SHORT)kbd_key_of((u8)c); }
EXPORT int WINAPI ToAscii(UINT vk, UINT scan, const BYTE *ks, LPWORD out, UINT f)
{
    static const BYTE none[256];
    u8 ch = vk < 256 && !(scan & 0x8000) ? kbd_char((int)vk, state_flags(ks ? ks : none)) : 0;
    if (!ch)
        return 0;
    *out = ch;
    return 1;
}
EXPORT int WINAPI GetKeyNameTextA(LONG lp, LPSTR s, int n)
{
    UINT vk = MapVirtualKeyA((lp >> 16) & 0xFF, 1);
    char b[8];
    if ((vk >= '0' && vk <= '9') || (vk >= 'A' && vk <= 'Z')) { b[0] = (char)vk; b[1] = 0; }
    else snprintf_(b, sizeof b, "#%u", vk);
    strncpy_(s, b, (unsigned)n);
    return (int)strlen(s);
}
/* A key from a program: the message has the key and the place it was given,
 * whether or not they belong together (Windows 98 SE, TYPETEST) */
EXPORT void WINAPI keybd_event(BYTE vk, BYTE scan, DWORD f, ULONG_PTR x)
{
    if (input_blocker)
        return;
    int up = (f & KEYEVENTF_KEYUP) != 0, was = async_ks[vk] & 0x80;
    int previous = async_ks[vk] & PREVIOUS_DOWN;
    /* GetAsyncKeyState sees a hot key go down, but the window did
     * not get that press: bit 30 of its release is clear on SE. */
    if (up && (async_ks[vk] & ASYNC_HOT))
        previous = 0;
    async_set(vk, !up);
    int alt = async_ks[VK_MENU] & 0x80, ctrl = async_ks[VK_CONTROL] & 0x80;
    int win = !IS_WIN(vk) && ((async_ks[VK_LWIN] | async_ks[VK_RWIN]) & 0x80);
    int syskey = key_sys(vk, !up, alt, ctrl), mod = vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU;
    if (!up)
        win_watch(vk, 1, was);
    else if (win_released(vk)) {
        post_key(W(shell_hook), WM_KEYUP, vk, key_lp(scan, f & KEYEVENTF_EXTENDEDKEY, alt) | 0xC0000000);
        tasklist_key();
        return;
    }
    if (!up && !mod && !keys_locked &&
        hotkey_down(vk, (u8)((async_ks[VK_SHIFT] & 0x80 ? 3 : 0) | (ctrl ? 4 : 0) | (alt ? 8 : 0)), win)) {
        async_ks[vk] |= ASYNC_HOT;
        alt_watch(vk, 1, 1);
        return;
    }
    if (!up && !was && lock_flag(vk))
        set_lock(vk, !(bios_flags() & lock_flag(vk)));
    if (up || !was)
        alt_watch(vk, !up, nheld || ctrl);
    post_key(key_target(), syskey ? (up ? WM_SYSKEYUP : WM_SYSKEYDOWN) : up ? WM_KEYUP : WM_KEYDOWN, vk,
             key_lp(scan, f & KEYEVENTF_EXTENDEDKEY, alt) | (previous ? 0x40000000 : 0) | (up ? 0x80000000 : 0));
}

/* the message m was read: what GetKeyState says from now on */
void key_read(const MSG *m)
{
    u8 *k = &keystate[m->wParam & 255];
    if (m->message == WM_KEYDOWN || m->message == WM_SYSKEYDOWN) {
        if (!(*k & 0x80))
            *k ^= 1;
        *k |= 0x80;
    } else if (m->message == WM_KEYUP || m->message == WM_SYSKEYUP)
        *k &= 0x7F;
}
