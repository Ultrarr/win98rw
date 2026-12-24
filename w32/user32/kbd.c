/* USER32.DLL for win98rw: keyboard layouts.
 *
 * The keys come from the BIOS (msg.c), which knows the US layout only.
 * Here the Russian layout (ЙЦУКЕН, code page 1251) takes the characters
 * of the keys over when it is the active one; the virtual keys stay as
 * they are, as in Windows.
 *
 * The layouts and the switching keys are where Windows 98 keeps them:
 *   HKCU\Keyboard Layout\Preload  "1"="00000409", "2"="00000419", ...
 *   HKCU\Keyboard Layout\Toggle   "Hotkey": "1" left Alt+Shift, "2"
 *                                 Ctrl+Shift, "3" none
 * Without them: US English, and Russian too when the ANSI code page is
 * 1251. The layout is the same for all programs. A switch sends
 * WM_INPUTLANGCHANGE to the focus window and HSHELL_LANGUAGE to the shell
 * hook (the taskbar shows En/Ru).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"

#define HKL_US ((HKL)0x04090409)
#define HKL_RU ((HKL)0x04190419)
static HKL layouts[4];
static int nlayouts, cur_layout, hotkey = 1, loaded;
static int armed;                   /* the switching keys are down, nothing else typed */

/* the Russian layout: scan code 02h-35h -> without Shift, with Shift (1251) */
static const u8 ru_keys[][2] = {
    [0x02] = { '1', '!' }, [0x03] = { '2', '"' }, [0x04] = { '3', 0xB9 }, [0x05] = { '4', ';' },
    [0x06] = { '5', '%' }, [0x07] = { '6', ':' }, [0x08] = { '7', '?' }, [0x09] = { '8', '*' },
    [0x0A] = { '9', '(' }, [0x0B] = { '0', ')' }, [0x0C] = { '-', '_' }, [0x0D] = { '=', '+' },
    [0x10] = { 0xE9, 0xC9 }, [0x11] = { 0xF6, 0xD6 }, [0x12] = { 0xF3, 0xD3 }, [0x13] = { 0xEA, 0xCA },
    [0x14] = { 0xE5, 0xC5 }, [0x15] = { 0xED, 0xCD }, [0x16] = { 0xE3, 0xC3 }, [0x17] = { 0xF8, 0xD8 },
    [0x18] = { 0xF9, 0xD9 }, [0x19] = { 0xE7, 0xC7 }, [0x1A] = { 0xF5, 0xD5 }, [0x1B] = { 0xFA, 0xDA },
    [0x1E] = { 0xF4, 0xD4 }, [0x1F] = { 0xFB, 0xDB }, [0x20] = { 0xE2, 0xC2 }, [0x21] = { 0xE0, 0xC0 },
    [0x22] = { 0xEF, 0xCF }, [0x23] = { 0xF0, 0xD0 }, [0x24] = { 0xEE, 0xCE }, [0x25] = { 0xEB, 0xCB },
    [0x26] = { 0xE4, 0xC4 }, [0x27] = { 0xE6, 0xC6 }, [0x28] = { 0xFD, 0xDD }, [0x29] = { 0xB8, 0xA8 },
    [0x2B] = { '\\', '/' }, [0x2C] = { 0xFF, 0xDF }, [0x2D] = { 0xF7, 0xD7 }, [0x2E] = { 0xF1, 0xD1 },
    [0x2F] = { 0xEC, 0xCC }, [0x30] = { 0xE8, 0xC8 }, [0x31] = { 0xF2, 0xD2 }, [0x32] = { 0xFC, 0xDC },
    [0x33] = { 0xE1, 0xC1 }, [0x34] = { 0xFE, 0xDE }, [0x35] = { '.', ',' },
};
#define RU_KEYS (sizeof ru_keys / sizeof ru_keys[0])

static HKL hkl_of(const char *s)
{
    u32 v = 0;
    for (int d; (d = hexval(*s)) >= 0; s++)
        v = v << 4 | (u32)d;
    v &= 0xFFFF;
    return v == 0x0409 ? HKL_US : v == 0x0419 ? HKL_RU : NULL;
}

static void kbd_load(void)
{
    if (loaded)
        return;
    loaded = 1;
    char v[16], n[4] = "1";
    HMODULE a = reg_begin();
    for (int i = 1; a && i <= 9 && nlayouts < 4; i++) {
        n[0] = (char)('0' + i);
        if (!reg_str(HKEY_CURRENT_USER, "Keyboard Layout\\Preload", n, v, sizeof v))
            break;
        HKL h = hkl_of(v);
        int dup = 0;
        for (int k = 0; k < nlayouts; k++)
            dup |= layouts[k] == h;
        if (h && !dup)
            layouts[nlayouts++] = h;
    }
    if (!nlayouts) {
        layouts[nlayouts++] = HKL_US;
        if (GetACP() == 1251)
            layouts[nlayouts++] = HKL_RU;
    }
    if (a && reg_str(HKEY_CURRENT_USER, "Keyboard Layout\\Toggle", "Hotkey", v, sizeof v) && v[0] >= '1' && v[0] <= '3')
        hotkey = v[0] - '0';
    if (a)
        reg_end(a);
}

static void set_layout(int i)
{
    if (i == cur_layout)
        return;
    cur_layout = i;
    HKL h = layouts[i];
    HWND f = focus_w ? focus_w->h : active_w ? active_w->h : NULL;
    if (f)
        post(f, WM_INPUTLANGCHANGE, h == HKL_RU ? RUSSIAN_CHARSET : ANSI_CHARSET, (LPARAM)h);
    shell_notify(HSHELL_LANGUAGE, (HWND)h);
}

/* msg.c, at each poll: the BIOS shift flags; key: a key came */
void kbd_shift_state(u8 fl, int key)
{
    kbd_load();
    if (key) {
        armed = 0;
        return;
    }
    int shift = (fl & 3) != 0, alt = (fl & 8) != 0, ctrl = (fl & 4) != 0;
    int both = hotkey == 1 ? shift && alt && !ctrl : hotkey == 2 ? shift && ctrl && !alt : 0;
    if (both)
        armed = 1;
    else if (armed && !shift && !alt && !ctrl) {
        armed = 0;
        if (nlayouts > 1)
            set_layout((cur_layout + 1) % nlayouts);
    }
}

/* the character of a key in the active layout (ch: what the BIOS says) */
u8 kbd_char(u8 scan, u8 ch, u8 fl)
{
    kbd_load();
    if (layouts[cur_layout] != HKL_RU || (fl & 0x0C) || ch < 0x20 || ch >= 0x7F || scan >= RU_KEYS ||
        !ru_keys[scan][0])
        return ch;
    int shift = (fl & 3) != 0;
    u8 lo = ru_keys[scan][0];
    if (lo >= 0xC0 || lo == 0xB8)          /* a letter: Caps Lock counts */
        shift ^= (fl & 0x40) != 0;
    return ru_keys[scan][shift];
}

/* the key (scan code, 100h for Shift) of a character of the Russian layout, or -1 */
int kbd_scan_of(u8 c)
{
    kbd_load();
    if (layouts[cur_layout] != HKL_RU)
        return -1;
    for (u32 s = 0; s < RU_KEYS; s++)
        for (int k = 0; k < 2; k++)
            if (ru_keys[s][0] && ru_keys[s][k] == c)
                return (int)s | k << 8;
    return -1;
}

EXPORT HKL WINAPI GetKeyboardLayout(DWORD t) { kbd_load(); return layouts[cur_layout]; }

EXPORT int WINAPI GetKeyboardLayoutList(int n, HKL *list)
{
    kbd_load();
    if (!n || !list)
        return nlayouts;
    int k = imin(n, nlayouts);
    for (int i = 0; i < k; i++)
        list[i] = layouts[i];
    return k;
}

EXPORT HKL WINAPI ActivateKeyboardLayout(HKL h, UINT f)
{
    kbd_load();
    HKL old = layouts[cur_layout];
    if (h == (HKL)HKL_NEXT) {
        set_layout((cur_layout + 1) % nlayouts);
        return old;
    }
    if (h == (HKL)HKL_PREV) {
        set_layout((cur_layout + nlayouts - 1) % nlayouts);
        return old;
    }
    for (int i = 0; i < nlayouts; i++)
        if (layouts[i] == h || (WORD)(DWORD)layouts[i] == (WORD)(DWORD)h) {
            set_layout(i);
            return old;
        }
    SetLastError(ERROR_INVALID_PARAMETER);
    return NULL;
}

EXPORT HKL WINAPI LoadKeyboardLayoutA(LPCSTR name, UINT f)
{
    kbd_load();
    HKL h = name ? hkl_of(name) : NULL;
    if (!h) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    int i = 0;
    while (i < nlayouts && layouts[i] != h)
        i++;
    if (i == nlayouts) {
        if (nlayouts == 4)
            return NULL;
        layouts[nlayouts++] = h;
    }
    if (f & KLF_ACTIVATE)
        set_layout(i);
    return h;
}

EXPORT BOOL WINAPI UnloadKeyboardLayout(HKL h) { return h != NULL; }

EXPORT BOOL WINAPI GetKeyboardLayoutNameA(LPSTR out)
{
    if (!out)
        return FALSE;
    snprintf_(out, KL_NAMELENGTH, "%08X", (u32)(DWORD)GetKeyboardLayout(0) & 0xFFFF);
    return TRUE;
}

/* ------------------------------- the calls that name a layout: there is one */
EXPORT UINT WINAPI MapVirtualKeyExA(UINT c, UINT t, HKL l) { (void)l; return MapVirtualKeyA(c, t); }
EXPORT SHORT WINAPI VkKeyScanExA(CHAR c, HKL l) { (void)l; return VkKeyScanA(c); }
EXPORT int WINAPI ToAsciiEx(UINT vk, UINT sc, const BYTE *ks, LPWORD out, UINT f, HKL l)
{
    (void)l;
    return ToAscii(vk, sc, ks, out, f);
}
EXPORT UINT WINAPI GetKBCodePage(void) { return GetOEMCP(); }

/* the scan code and shift state of an OEM character (-1: not on the keyboard) */
EXPORT DWORD WINAPI OemKeyScan(WORD oem)
{
    char o = (char)oem, a;
    OemToCharBuffA(&o, &a, 1);
    SHORT v = VkKeyScanA(a);
    if (v == -1)
        return 0xFFFFFFFF;
    UINT sc = MapVirtualKeyA(v & 0xFF, 0);
    if (!sc)
        return 0xFFFFFFFF;
    return sc | (DWORD)(v & 0xFF00) << 8;
}

/* ------------------------------------------------- input from programs */

EXPORT UINT WINAPI SendInput(UINT n, LPINPUT in, int size)
{
    if (!in || size != (int)sizeof(INPUT)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    for (UINT i = 0; i < n; i++) {
        if (in[i].type == INPUT_KEYBOARD) {
            const KEYBDINPUT *k = &in[i].ki;
            BYTE vk = (BYTE)k->wVk, sc = (BYTE)k->wScan;
            if (!vk && sc)
                vk = (BYTE)MapVirtualKeyA(sc, 1);
            else if (!sc)
                sc = (BYTE)MapVirtualKeyA(vk, 0);
            keybd_event(vk, sc, k->dwFlags, k->dwExtraInfo);
        } else if (in[i].type == INPUT_MOUSE) {
            const MOUSEINPUT *m = &in[i].mi;
            mouse_event(m->dwFlags, (DWORD)m->dx, (DWORD)m->dy, m->mouseData, m->dwExtraInfo);
        }
        /* INPUT_HARDWARE: nothing to give it to */
    }
    return n;
}
