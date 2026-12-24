/* USER32.DLL for win98rw: keyboard layouts.
 *
 * What the keys type: the US layout and the Russian one (ЙЦУКЕН, code page
 * 1251). The virtual keys are the same in both, as in Windows.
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

/* What a key types with Shift, Ctrl and Alt in every combination that types
 * anything; 0 for nothing (measured on Windows 98 SE, TYPETEST). The letters
 * are not here: each types itself in the US layout and ru_letters in the
 * Russian one, and its control character with Ctrl. */
enum { PLAIN, SHIFT, CTRL, CTRL_SHIFT, ALTGR, ALTGR_SHIFT, NCOLS };
struct keychars { u8 vk, c[NCOLS]; };
#define FIRST_KEYS(two, three, four, six, seven) \
    { '0', { '0', ')' } }, { '1', { '1', '!' } }, { '2', two }, { '3', three }, { '4', four }, { '5', { '5', '%' } }, \
    { '6', six }, { '7', seven }, { '8', { '8', '*' } }, { '9', { '9', '(' } }
#define LAST_KEYS \
    { VK_BACK, { '\b', '\b', 0x7F } }, { VK_TAB, { '\t', '\t' } }, { VK_RETURN, { '\r', '\r', '\n' } }, { VK_ESCAPE, { 0x1B } }, \
    { VK_SPACE, { ' ', ' ', ' ' } }, { VK_CANCEL, { 3 } }
#define PAD_KEYS \
    { VK_MULTIPLY, { '*', '*' } }, { VK_ADD, { '+', '+' } }, { VK_SUBTRACT, { '-', '-' } }, { VK_DIVIDE, { '/', '/' } }
#define C(...) { __VA_ARGS__ }
static const struct keychars us_keys[] = {
    FIRST_KEYS(C('2', '@'), C('3', '#'), C('4', '$'), C('6', '^', 0, 0x1E), C('7', '&')),
    { VK_OEM_1, { ';', ':' } }, { VK_OEM_PLUS, { '=', '+' } }, { VK_OEM_COMMA, { ',', '<' } }, { VK_OEM_MINUS, { '-', '_', 0, 0x1F } },
    { VK_OEM_PERIOD, { '.', '>' } }, { VK_DECIMAL, { '.', '.' } }, { VK_OEM_2, { '/', '?' } }, { VK_OEM_3, { '`', '~' } },
    { VK_OEM_4, { '[', '{', 0x1B } }, { VK_OEM_5, { '\\', '|', 0x1C } }, { VK_OEM_6, { ']', '}', 0x1D } }, { VK_OEM_7, { '\'', '"' } },
    { VK_OEM_102, { '\\', '|', 0x1C } }, LAST_KEYS, PAD_KEYS,
};
static const struct keychars ru_keys[] = {
    FIRST_KEYS(C('2', '"', 0, 0, '@', '@'), C('3', 0xB9), C('4', ';', 0, 0, '$', '$'), C('6', ':', 0, 0x1E, '^', '^'), C('7', '?', 0, 0, '&', '&')),
    { VK_OEM_1, { 0xE6, 0xC6, 0x1D, 0, ';', ':' } }, { VK_OEM_PLUS, { '=', '+' } }, { VK_OEM_COMMA, { 0xE1, 0xC1, 0, 0, ',', '<' } },
    { VK_OEM_MINUS, { '-', '_', 0x1F } }, { VK_OEM_PERIOD, { 0xFE, 0xDE, 0, 0, '.', '>' } }, { VK_DECIMAL, { ',', '\b' } },
    { VK_OEM_2, { '.', ',', 0, 0, '/', '?' } }, { VK_OEM_3, { 0xB8, 0xA8, 0, 0, '~', '~' } }, { VK_OEM_4, { 0xF5, 0xD5, 0, 0, '[', '{' } },
    { VK_OEM_5, { '\\', '/', 0x1C, 0, '\\', '|' } }, { VK_OEM_6, { 0xFA, 0xDA, 0x1B, 0, ']', '}' } }, { VK_OEM_7, { 0xFD, 0xDD, 0, 0, '\'', '"' } },
    { VK_OEM_102, { '\\', '|', 0x1C, 0, '<', '>' } }, LAST_KEYS, PAD_KEYS,
};
static const u8 ru_letters[26] = {      /* A to Z, code page 1251 */
    0xF4, 0xE8, 0xF1, 0xE2, 0xF3, 0xE0, 0xEF, 0xF0, 0xF8, 0xEE, 0xEB, 0xE4, 0xFC,
    0xF2, 0xF9, 0xE7, 0xE9, 0xEA, 0xFB, 0xE5, 0xE3, 0xEC, 0xF6, 0xF7, 0xED, 0xFF,
};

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

/* keys.c, at each poll: the BIOS shift flags; key: a key came */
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

static int russian(void)
{
    kbd_load();
    return layouts[cur_layout] == HKL_RU;
}
static const struct keychars *keys_of(int ru, int *n)
{
    *n = ru ? (int)(sizeof ru_keys / sizeof *ru_keys) : (int)(sizeof us_keys / sizeof *us_keys);
    return ru ? ru_keys : us_keys;
}
static const struct keychars *key_chars(int ru, int vk)
{
    int n;
    const struct keychars *k = keys_of(ru, &n);
    while (n && k->vk != vk)
        k++, n--;
    return n ? k : NULL;
}

/* Does Caps Lock turn the key's Shift round? The Russian layout's backslash
 * is one of the keys where it does, and Caps Lock takes its Ctrl away. */
static int caps_turns(int ru, const struct keychars *k)
{
    return ru && (k->c[PLAIN] >= 0xC0 || k->c[PLAIN] == 0xB8 || k->vk == VK_OEM_5);
}

/* Is the right Alt key Ctrl and Alt in the active layout (AltGr)? */
int kbd_altgr(void) { return russian(); }

/* the character of a virtual key in the active layout, 0 for none (fl: as
 * the BIOS's flags, 3 Shift, 4 Ctrl, 8 Alt, 40h Caps Lock). The key's place
 * does not count, as on Windows 98 SE. */
u8 kbd_char(int vk, u8 fl)
{
    int ru = russian(), shift = (fl & 3) != 0, ctrl = (fl & 4) != 0, alt = (fl & 8) != 0, caps = (fl & 0x40) != 0;
    if (vk >= 'A' && vk <= 'Z') {
        if (ctrl)
            return alt ? 0 : (u8)(vk & 0x1F);
        return (u8)((ru ? ru_letters[vk - 'A'] : vk + 32) - (shift ^ caps ? 32 : 0));
    }
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9)
        return shift || ctrl || alt ? 0 : (u8)(vk - VK_NUMPAD0 + '0');
    const struct keychars *k = key_chars(ru, vk);
    if (!k)
        return 0;
    if (caps && caps_turns(ru, k)) {
        if (ctrl && !alt)
            return 0;
        shift ^= 1;
    }
    if (alt && !ctrl && (vk == VK_TAB || vk == VK_RETURN || vk == VK_ESCAPE || vk == VK_CANCEL))
        return 0;
    return k->c[(ctrl ? alt ? ALTGR : CTRL : PLAIN) + shift];
}

/* MapVirtualKey's character of a key: the capital letter in the US layout,
 * in the Russian one the small letter and what Shift gives of other keys */
u8 kbd_key_top(int vk)
{
    int ru = russian();
    if (vk >= 'A' && vk <= 'Z')
        return kbd_char(vk, ru ? 0 : 1);
    const struct keychars *k = key_chars(ru, vk);
    if (!k)
        return 0;
    if (vk == VK_DECIMAL)
        return '.';
    int letter = k->c[PLAIN] >= 0xC0;
    return k->c[ru && vk != VK_OEM_102 && !letter && k->c[SHIFT] ? SHIFT : PLAIN];
}

/* the key and the shift state (100h Shift, 200h Ctrl, 400h Alt) of a
 * character, -1 when the layout does not have it */
int kbd_key_of(u8 c)
{
    static const u16 state[NCOLS] = { 0, 0x100, 0x200, 0x300, 0x600, 0x700 };
    int n, ru = russian();
    if (!c)
        return -1;
    if (c == 0x80)
        return 0x232;                   /* on SE, in both layouts */
    /* a character that several keys have: first the keys before LAST_KEYS,
     * without Shift and Ctrl before with them */
    const struct keychars *k = keys_of(ru, &n);
    int main_keys = (int)(key_chars(ru, VK_BACK) - k);
    for (int from = 0, to = main_keys; from < n; from = to, to = n)
        for (int i = 0; i < NCOLS; i++)
            for (int j = from; j < to; j++)
                if (k[j].c[i] == c)
                    return k[j].vk | (i == CTRL_SHIFT && !ru ? 0x400 : state[i]);   /* SE says 4 in the US layout */
    for (int vk = 'A'; vk <= 'Z'; vk++)
        for (u8 fl = 0; fl < 3; fl++)
            if (kbd_char(vk, fl == 2 ? 4 : fl) == c)
                return vk | state[fl];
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
    char o = (char)oem, a = o, back;
    if ((u8)o >= ' ') {
        OemToCharBuffA(&o, &a, 1);
        CharToOemBuffA(&a, &back, 1);
        if (back != o)
            return 0xFFFFFFFF;          /* only a similar character */
    }
    /* as on Windows 98 SE: Ctrl+C before Ctrl+Break, Backspace, and the
     * Latin letters' keys in the Russian layout too */
    int letter = (a | 0x20) >= 'a' && (a | 0x20) <= 'z';
    int v = a == 3 ? 'C' | 0x200 : a == '\b' ? VK_BACK : letter ? (a & ~0x20) | (a & 0x20 ? 0 : 0x100) : VkKeyScanA(a);
    UINT sc = v == -1 ? 0 : MapVirtualKeyA(v & 0xFF, 0), state = (UINT)v >> 8 & 0xFF;
    /* 2 Shift, 4 Ctrl; not the characters that take Alt */
    return !sc || state > 3 ? 0xFFFFFFFF : sc | state << 17;
}

/* ------------------------------------------------- input from programs */

EXPORT UINT WINAPI SendInput(UINT n, LPINPUT in, int size)
{
    if (!in || size != (int)sizeof(INPUT))
        return fail(ERROR_INVALID_PARAMETER);
    for (UINT i = 0; i < n; i++) {
        if (in[i].type == INPUT_KEYBOARD) {
            const KEYBDINPUT *k = &in[i].ki;
            /* Windows 98 SE looks neither for the key of a place (KEYEVENTF_SCANCODE
             * is Windows 2000's) nor for the place of a key */
            keybd_event((BYTE)k->wVk, (BYTE)k->wScan, k->dwFlags, k->dwExtraInfo);
        } else if (in[i].type == INPUT_MOUSE) {
            const MOUSEINPUT *m = &in[i].mi;
            mouse_event(m->dwFlags, (DWORD)m->dx, (DWORD)m->dy, m->mouseData, m->dwExtraInfo);
        }
        /* INPUT_HARDWARE: nothing to give it to */
    }
    return n;
}
