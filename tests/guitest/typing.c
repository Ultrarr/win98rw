/* SPDX-License-Identifier: GPL-2.0-or-later
 * Keys that a program presses (keybd_event, SendInput, posted messages):
 * the messages, the characters TranslateMessage makes of them, the key
 * states, and the calls that ask the layout (ToAscii, VkKeyScan,
 * MapVirtualKey). Every case makes a record. GUITEST compares a checksum of
 * the records of a group with the one of Windows 98 SE. TYPETEST.EXE
 * (ALONE) is only this, for Windows 98 SE too, and prints the records:
 *   k down, u up, K and U the system's, c and C characters: the wParam and
 *   the lParam, =what TranslateMessage returned */
#include "guitest.h"
#ifdef ALONE
#define RECORDS_ALONE
#endif
#define RECORDS_CHECK 298
#include "records.h"

#ifndef KEYEVENTF_UNICODE
#define KEYEVENTF_UNICODE 4
#endif
#ifndef KEYEVENTF_SCANCODE
#define KEYEVENTF_SCANCODE 8
#endif

static HWND win;
static int by_input;                    /* press with SendInput */

static UINT WINAPI (*send_input)(UINT, LPINPUT, int);

static void key(int vk, int scan, DWORD fl)
{
    if (!by_input) {
        keybd_event((BYTE)vk, (BYTE)scan, fl, 0);
        return;
    }
    INPUT in;
    zero(&in, sizeof in);
    in.type = INPUT_KEYBOARD;
    in.ki.wVk = (WORD)vk;
    in.ki.wScan = (WORD)scan;
    in.ki.dwFlags = fl;
    if (send_input(1, &in, sizeof in) != 1)
        put(" refused");
}

static void hear(void)
{
    MSG m;
    for (int quiet = 0; quiet < 2;) {
        if (!PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) {
            quiet++;
#ifdef ALONE
            Sleep(1);                   /* Windows 98 SE may take a moment */
#endif
            continue;
        }
        quiet = 0;
        static const char names[] = "kuc?KUC?";
        if (m.message < WM_KEYDOWN || m.message > WM_SYSDEADCHAR) {
            DispatchMessageA(&m);       /* the keys stay here: no menu opens */
            continue;
        }
        char t[4] = { ' ', names[(m.message - WM_KEYDOWN) & 7], 0 };
        if (m.hwnd != win)
            put("!");
        put(t);
        P2("%x,%x", m.wParam, m.lParam);
        if ((m.message & 3) < 2)
            P1("=%d", TranslateMessage(&m) != 0);
    }
}

static void tap(int vk, int scan, DWORD fl)
{
    key(vk, scan, fl);
    hear();
    key(vk, scan, fl | KEYEVENTF_KEYUP);
    hear();
}

/* the keys that end a program, open a menu or switch windows, and the locks */
static int leave_out(int vk, int held)
{
    if (vk < 8 || (vk >= VK_SHIFT && vk <= VK_CAPITAL) || vk == VK_SNAPSHOT || vk == VK_LWIN || vk == VK_RWIN || vk == VK_NUMLOCK || vk == VK_SCROLL ||
        vk == 0x5E || vk == 0x5F || (vk >= VK_LSHIFT && vk <= VK_RMENU))
        return 1;
    return held && (vk == VK_TAB || vk == VK_ESCAPE || vk == VK_DELETE || vk == VK_F4 || vk == VK_F6);
}

static void every_key(int with, int also, int place)
{
    for (int vk = 1; vk < 255; vk++) {
        UINT sc = MapVirtualKeyA((UINT)vk, 0);
        if (leave_out(vk, with == VK_CONTROL || with == VK_MENU))
            continue;
        if (with)
            key(with, (int)MapVirtualKeyA((UINT)with, 0), 0);
        if (also)
            key(also, (int)MapVirtualKeyA((UINT)also, 0), 0);
        P1("%x:", vk);
        tap(vk, place ? (int)sc : 0, 0);
        if (also)
            key(also, (int)MapVirtualKeyA((UINT)also, 0), KEYEVENTF_KEYUP);
        if (with)
            key(with, (int)MapVirtualKeyA((UINT)with, 0), KEYEVENTF_KEYUP);
        hear();
        end_rec();
    }
}

static void lock_key(int vk)
{
    P2("lock %x %x:", vk, GetKeyState(vk) & 1);
    tap(vk, (int)MapVirtualKeyA((UINT)vk, 0), vk == VK_NUMLOCK ? KEYEVENTF_EXTENDEDKEY : 0);
    P1(" now %x", GetKeyState(vk) & 1);
    end_rec();
}

static void some_keys(void)
{
    static const BYTE vks[] = { 'A', 'Z', 'Q', '3', '7', 0xBA, 0xBB, 0xBC, 0xBD, 0xBE, 0xBF, 0xC0, 0xDB, 0xDC, 0xDD, 0xDE,
                                VK_NUMPAD1, VK_ADD, VK_DIVIDE, VK_DECIMAL, VK_SPACE, VK_RETURN };
    for (unsigned i = 0; i < sizeof vks; i++) {
        P1("%x:", vks[i]);
        tap(vks[i], (int)MapVirtualKeyA(vks[i], 0), 0);
        end_rec();
    }
}

static void states(int vk)
{
    P1(" %x", GetKeyState(vk) & 0x8001);
    P1("/%x", GetAsyncKeyState(vk) & 0x8001);
}

static void odd_places(void)
{
    static const struct { BYTE vk, sc; BYTE fl; } t[] = {
        { 'A', 0x30, 0 }, { 'A', 0x4D, 0 }, { 'A', 0xFF, 0 }, { 'A', 0x1E, KEYEVENTF_EXTENDEDKEY }, { 0, 0x1E, 0 }, { 0, 0x02, 0 },
        { 0, 0x4D, KEYEVENTF_EXTENDEDKEY }, { 0, 0, 0 }, { VK_RETURN, 0x1C, KEYEVENTF_EXTENDEDKEY },
        { VK_RIGHT, 0x4D, KEYEVENTF_EXTENDEDKEY }, { VK_RIGHT, 0x4D, 0 }, { VK_RIGHT, 0, 0 }, { VK_DIVIDE, 0x35, KEYEVENTF_EXTENDEDKEY },
        { VK_NUMPAD5, 0x4C, 0 }, { VK_CLEAR, 0x4C, 0 }, { 0xBA, 0x1E, 0 }, { 'B', 0x9E, 0 },
    };
    for (unsigned i = 0; i < sizeof t / sizeof *t; i++) {
        P4("%x %x %x:", t[i].vk, t[i].sc, t[i].fl, 0);
        tap(t[i].vk, t[i].sc, t[i].fl);
        end_rec();
    }
}

static void sequences(void)
{
    put("held:");
    key('A', 0x1E, 0), hear(), states('A');
    key('A', 0x1E, 0), hear(), states('A');
    key('A', 0x1E, KEYEVENTF_KEYUP), hear(), states('A');
    key('A', 0x1E, KEYEVENTF_KEYUP), hear();
    end_rec();
    put("all at once:");
    key(VK_SHIFT, 0x2A, 0);
    key('A', 0x1E, 0);
    key('A', 0x1E, KEYEVENTF_KEYUP);
    key(VK_SHIFT, 0x2A, KEYEVENTF_KEYUP);
    key('B', 0x30, 0);
    key('B', 0x30, KEYEVENTF_KEYUP);
    states('A'), states(VK_SHIFT);
    hear(), states('A');
    end_rec();
    static const BYTE mods[] = { VK_LSHIFT, VK_RSHIFT, VK_LCONTROL, VK_RCONTROL, VK_LMENU, VK_RMENU, VK_SHIFT, VK_CONTROL, VK_MENU };
    for (unsigned i = 0; i < sizeof mods; i++) {
        P1("held %x:", mods[i]);
        key(mods[i], (int)MapVirtualKeyA(mods[i], 0), 0), hear();
        states(VK_SHIFT), states(VK_CONTROL), states(VK_MENU), states(mods[i]);
        tap('A', 0x1E, 0);
        key(mods[i], (int)MapVirtualKeyA(mods[i], 0), KEYEVENTF_KEYUP), hear();
        end_rec();
    }
    put("shift without a place:");
    key(VK_SHIFT, 0, 0), hear();
    tap('A', 0x1E, 0), tap('1', 2, 0), tap('A', 0, 0);
    key(VK_SHIFT, 0, KEYEVENTF_KEYUP), hear();
    end_rec();
    static const struct { WORD vk; DWORD lp; } posted[] = {
        { 'A', 0 }, { 'A', 1 }, { 'A', 0x1E0001 }, { 'A', 0x300001 }, { 0xBA, 0 }, { 0xBA, 0x270001 }, { VK_NUMPAD1, 0 }, { VK_RETURN, 0 },
        { 'A', 0xC01E0001 }, { 'A', 0x801E0001 },
    };
    for (unsigned i = 0; i < sizeof posted / sizeof *posted; i++) {
        put("posted:");
        PostMessageA(win, WM_KEYDOWN, posted[i].vk, (LPARAM)posted[i].lp);
        hear();
        put(" sys");
        PostMessageA(win, WM_SYSKEYDOWN, posted[i].vk, (LPARAM)(posted[i].lp | 0x20000000));
        hear();
        end_rec();
    }
}

static void input_flags(void)
{
    static const struct { WORD vk, sc; BYTE fl; } t[] = {
        { 0, 0x1E, KEYEVENTF_SCANCODE }, { 'B', 0x1E, KEYEVENTF_SCANCODE }, { 0, 0x4D, KEYEVENTF_SCANCODE | KEYEVENTF_EXTENDEDKEY },
        { 0, 0x4D, KEYEVENTF_SCANCODE }, { 0, 'z', KEYEVENTF_UNICODE }, { 0, 0x44F, KEYEVENTF_UNICODE }, { 'A', 0, 0 }, { 'A', 0x1E, 0 }, { 0, 0x1E, 0 },
        { VK_RIGHT, 0, 0 },
    };
    for (unsigned i = 0; i < sizeof t / sizeof *t; i++) {
        P4("input %x %x %x:", t[i].vk, t[i].sc, t[i].fl, 0);
        tap(t[i].vk, t[i].sc, t[i].fl);
        end_rec();
    }
}

static void to_ascii(const char *name, int a, int b, int c3, int caps, int num)
{
    static BYTE ks[256];
    zero(ks, sizeof ks);
    if (a)
        ks[a] = 0x80;
    if (b)
        ks[b] = 0x80;
    if (c3)
        ks[c3] = 0x80;
    ks[VK_CAPITAL] = (BYTE)caps;
    ks[VK_NUMLOCK] = (BYTE)num;
    for (int vk = 1; vk < 255; vk++) {
        WORD c = 0;
        int n = ToAscii((UINT)vk, MapVirtualKeyA((UINT)vk, 0), ks, &c, 0);
        if (n) {
            put(name);
            P4(" %x: %d %x", vk, n, c, 0);
            end_rec();
        }
    }
}

static void tables(const DWORD *want)
{
    for (int t = 0; t < 4; t++)
        for (int c = 0; c < 256; c++) {
            UINT r = MapVirtualKeyA((UINT)c, (UINT)t);
            if (r)
                { P4("map%d %x: %x", t, c, r, 0); end_rec(); }
        }
    group("MapVirtualKey", want[0]);
    for (int c = 0; c < 256; c++) {
        P2("scan %x: %x", c, (WORD)VkKeyScanA((CHAR)c));
        end_rec();
    }
    group("VkKeyScan", want[1]);
    to_ascii("plain", 0, 0, 0, 0, 0);
    to_ascii("shift", VK_SHIFT, 0, 0, 0, 0);
    to_ascii("ctrl", VK_CONTROL, 0, 0, 0, 0);
    to_ascii("ctrl+shift", VK_CONTROL, VK_SHIFT, 0, 0, 0);
    to_ascii("alt", VK_MENU, 0, 0, 0, 0);
    to_ascii("ctrl+alt", VK_MENU, VK_CONTROL, 0, 0, 0);
    to_ascii("caps", 0, 0, 0, 1, 0);
    to_ascii("caps+shift", VK_SHIFT, 0, 0, 1, 0);
    to_ascii("ctrl+alt+shift", VK_MENU, VK_CONTROL, VK_SHIFT, 0, 0);
    to_ascii("alt+shift", VK_MENU, VK_SHIFT, 0, 0, 0);
    to_ascii("alt+caps", VK_MENU, 0, 0, 1, 0);
    to_ascii("ctrl+caps", VK_CONTROL, 0, 0, 1, 0);
    to_ascii("ctrl+alt+caps", VK_MENU, VK_CONTROL, 0, 1, 0);
    to_ascii("num", 0, 0, 0, 0, 1);
    static BYTE ks[256];
    static const WORD places[] = { 0, 0x1E, 0x9E, 0x801E, 0x30, 0x2E };
    zero(ks, sizeof ks);
    for (unsigned i = 0; i < sizeof places / sizeof *places; i++) {
        WORD c = 0;
        int n = ToAscii('A', places[i], ks, &c, 0);
        P4("place %x: %d %x", places[i], n, c, 0);
        end_rec();
    }
    group("ToAscii", want[2]);
    for (WORD c = 0; c < 0x80; c++) {   /* from 80h on it depends on the OEM code page */
        P2("oem %x: %x", c, OemKeyScan(c));
        end_rec();
    }
    group("OemKeyScan", want[12]);
}

/* Alt held and the number of a character on the keypad: these first, and
 * these that go through the OEM code page */
static const char *const numbers[] = { "65", "065", "0233", "0", "256", "321", "0321", "1", "5", "0168", "00233", "6x5", "6+5", "0128", "0255", "127", "0160", NULL };
static const char *const oem_numbers[] = { "233", "20", "168", "241", "1233", "128", "255", "160", NULL };
static void alt_numbers(const char *const *n)
{
    for (int how = 0; how < 5; how++)
        for (unsigned i = 0; n[i]; i++) {
            static const BYTE ends[] = { VK_INSERT, VK_END, VK_DOWN, VK_NEXT, VK_LEFT, VK_CLEAR, VK_RIGHT, VK_HOME, VK_UP, VK_PRIOR };
            static const BYTE places[] = { 0x52, 0x4F, 0x50, 0x51, 0x4B, 0x4C, 0x4D, 0x47, 0x48, 0x49 };
            if (how > 1 && i > 3)
                break;
            P1("%d ", how), put(n[i]), put(":");
            key(VK_MENU, 0x38, 0), hear();
            for (const char *c = n[i]; *c; c++) {
                int d = *c - '0';
                if (*c == 'x' || *c == '+')
                    tap(*c == 'x' ? 'X' : VK_ADD, *c == 'x' ? 0x2D : 0x4E, 0);
                else
                    tap(how == 0 ? VK_NUMPAD0 + d : how == 4 ? 'A' : ends[d], how == 3 ? 0 : places[d], how == 2 ? KEYEVENTF_EXTENDEDKEY : 0);
            }
            key(VK_MENU, 0x38, KEYEVENTF_KEYUP), hear();
            end_rec();
        }
}

/* SetKeyboardState counts for the characters, and turns the locks */
static void set_states(void)
{
    static const BYTE vks[] = { VK_SHIFT, VK_CONTROL, VK_MENU, VK_CAPITAL, VK_NUMLOCK, VK_SCROLL, VK_LSHIFT };
    static BYTE ks[256], ks2[256];
    for (unsigned i = 0; i < sizeof vks; i++)
        for (int v = 0; v < 2; v++) {
            zero(ks, sizeof ks);
            ks[vks[i]] = v ? 0x80 : 1;
            P2("set %x %x:", vks[i], ks[vks[i]]);
            SetKeyboardState(ks);
            for (unsigned k = 0; k < sizeof vks; k++)
                states(vks[k]);
            GetKeyboardState(ks2);
            P1(" %x", ks2[vks[i]]);
            PostMessageA(win, WM_KEYDOWN, 'A', 0x1E0001);
            PostMessageA(win, WM_KEYDOWN, VK_NUMPAD1, 0x4F0001);
            hear();
            zero(ks, sizeof ks);
            SetKeyboardState(ks);
            end_rec();
        }
}

static void a_layout(const char *name, const DWORD *want)
{
    (void)name;
#ifdef ALONE
    note(name);
#endif
    tables(want);
    every_key(0, 0, 1), group("each key", want[3]);
    every_key(VK_SHIFT, 0, 1), group("with Shift", want[4]);
    every_key(VK_CONTROL, 0, 1), group("with Ctrl", want[5]);
    every_key(VK_CONTROL, VK_SHIFT, 1), group("with Ctrl and Shift", want[6]);
    every_key(VK_MENU, 0, 1), group("with Alt", want[7]);
    every_key(VK_MENU, VK_CONTROL, 1), group("with Ctrl and Alt", want[8]);
    every_key(0, 0, 0), group("without a place", want[9]);
    static const BYTE locks[] = { VK_CAPITAL, VK_NUMLOCK };
    for (int i = 0; i < 2; i++) {
        lock_key(locks[i]);
        some_keys();
        key(VK_SHIFT, 0x2A, 0);
        some_keys();
        key(VK_SHIFT, 0x2A, KEYEVENTF_KEYUP);
        lock_key(locks[i]);
    }
    group("with the locks", want[10]);
    alt_numbers(numbers), group("Alt and numbers", want[11]);
    alt_numbers(oem_numbers), group("Alt and OEM numbers", 0);
}

void test_typing(void)
{
    /* on Windows 98 SE; the characters of the OEM numbers depend on the code
     * page, which is 437 there and may be 866 here */
    static const DWORD us[] = {
        0x63E6FB33, 0x878404DA, 0x4B080E5A, 0x910F701C, 0x37929B3E, 0xB8A8C88A, 0xEA63215C, 0xB1E62A1D,
        0xB184F5E3, 0x56D8E15D, 0x1FAD2F9E, 0x2874A838, 0xF4971878,
    }, ru_sums[] = {
        0x29749ABF, 0xD9B34BAC, 0xAFE4D897, 0x71442891, 0xE4CAA590, 0xEB8D7FF5, 0x01443335, 0x851F63B7,
        0xC8BF82DB, 0x02C2C7DD, 0xED545A5D, 0x880F6838, 0xBCB3C7EE,
    };
    send_input = (void *)GetProcAddress(GetModuleHandleA("USER32"), "SendInput");
    win = CreateWindowA("STATIC", "typing", WS_POPUP | WS_VISIBLE, 50, 50, 200, 100, NULL, NULL, GetModuleHandleA(NULL), NULL);
    SetForegroundWindow(win);
    SetFocus(win);
    hear();
    nrec = 0;
    static BYTE ks[256];
    SetKeyboardState(ks);               /* the same start wherever this runs */
    for (int vk = 0; vk < 256; vk++)
        GetAsyncKeyState(vk);
    HKL was = GetKeyboardLayout(0);
    a_layout("English", us);
    odd_places(), group("odd places", 0x0292C790);
    sequences(), group("sequences", 0xD000BF55);
    set_states(), group("SetKeyboardState", 0xDF128C17);
    if (send_input) {
        by_input = 1;
        some_keys(), group("SendInput", 0xDFF843D8);
        input_flags(), group("SendInput's flags", 0xC0CCF0B9);
        by_input = 0;
    }
    HKL ru = LoadKeyboardLayoutA("00000419", KLF_ACTIVATE);
    hear();
    nrec = 0;
    P2("Russian %x now %x", ru, GetKeyboardLayout(0));
    end_rec();
    if (ru) {
        a_layout("Russian", ru_sums);
        if (send_input) {
            by_input = 1;
            some_keys(), group("SendInput, Russian", 0x95A8EBB1);
            by_input = 0;
        }
        ActivateKeyboardLayout(was, 0);
    }
    DestroyWindow(win);
    pump();
}

#ifdef ALONE
RECORDS_MAIN("TYPETEST", test_typing)
#endif
