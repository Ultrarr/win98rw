/* APIPROBE, group classes: whose a window class is when several modules of a
 * program register, ask for and unregister the same name; and what
 * EnumDisplayDevices answers for the name of a device, and which hooks need
 * a module (H05).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include "probe.h"

#define NAME "ApiProbeClass"

enum { NONE, EXE, ONE, TWO, USER, BOGUS, INSTS };
static HINSTANCE inst[INSTS];
static const char *const inst_name[INSTS] = { "null", "exe", "dll1", "dll2", "user32", "bogus" };

static LRESULT CALLBACK proc0(HWND w, UINT m, WPARAM wp, LPARAM lp) { return DefWindowProcA(w, m, wp, lp); }
static LRESULT CALLBACK proc1(HWND w, UINT m, WPARAM wp, LPARAM lp) { return DefWindowProcA(w, m, wp, lp) + 0 * m; }
static LRESULT CALLBACK proc2(HWND w, UINT m, WPARAM wp, LPARAM lp) { return m == WM_NULL ? 2 : DefWindowProcA(w, m, wp, lp); }

static const char *whose(HINSTANCE h)
{
    for (int i = 0; i < INSTS; i++)
        if (inst[i] == h)
            return inst_name[i];
    return "other";
}

/* A class is known by its window bytes: 3, 4 and 5 are ours. The system's
 * BUTTON has fewer, and not the same number everywhere. */
static const char *number(int extra)
{
    static char b[2][12];
    static int turn;
    if (extra < 12)
        return "system";
    turn ^= 1;
    wsprintfA(b[turn], "%d", extra / 4);
    return b[turn];
}

static ATOM reg(const char *name, int i, UINT style, int id)
{
    static const WNDPROC procs[3] = { proc0, proc1, proc2 };
    WNDCLASSA c;
    memset(&c, 0, sizeof c);
    c.style = style;
    c.lpfnWndProc = procs[id % 3];
    c.cbWndExtra = 4 * id;
    c.hInstance = inst[i];
    c.lpszClassName = name;
    return RegisterClassA(&c);
}

/* which class each module finds: its number, and whose it is said to be */
static void find(const char *what, const char *name)
{
    static char line[300];
    int n = 0;
    for (int i = 0; i < INSTS; i++) {
        WNDCLASSA c;
        memset(&c, 0, sizeof c);
        BOOL r = GetClassInfoA(inst[i], name, &c);
        if (r)
            n += wsprintfA(line + n, " %s=%s/%s", inst_name[i], number(c.cbWndExtra), whose(c.hInstance));
        else
            n += wsprintfA(line + n, " %s=no", inst_name[i]);
    }
    say("API class %s, info:%s", what, line);
}

/* which class a window gets */
static void make(const char *what, const char *name)
{
    static char line[300];
    int n = 0;
    for (int i = 0; i < INSTS; i++) {
        HWND w = CreateWindowExA(0, name, "", WS_POPUP, 0, 0, 10, 10, 0, 0, inst[i], 0);
        if (w)
            n += wsprintfA(line + n, " %s=%s/%s", inst_name[i], number((int)GetClassLongA(w, GCL_CBWNDEXTRA)),
                           whose((HINSTANCE)GetWindowLongA(w, GWL_HINSTANCE)));
        else
            n += wsprintfA(line + n, " %s=no", inst_name[i]);
        if (w)
            DestroyWindow(w);
    }
    say("API class %s, window:%s", what, line);
}

static int drop(const char *name, int i)
{
    BOOL r = UnregisterClassA(name, inst[i]);
    return r != 0;
}

/* everything of that name goes */
static void clear(const char *name)
{
    for (int k = 0; k < 4; k++)
        for (int i = 0; i < INSTS; i++)
            drop(name, i);
}

static const char *kind(UINT style) { return style & CS_GLOBALCLASS ? "global" : "local"; }

static void one_class(int i, UINT style)
{
    char what[60];
    wsprintfA(what, "%s of %s", kind(style), inst_name[i]);
    ATOM a = reg(NAME, i, style, 3);
    say("API class %s: %d", what, a != 0);
    if (!a)
        return;
    find(what, NAME);
    make(what, NAME);
    /* the module that may unregister it */
    for (int k = 0; k < INSTS; k++) {
        clear(NAME);
        reg(NAME, i, style, 3);
        int r = drop(NAME, k);
        say("API class %s, unregistered by %s: %d", what, inst_name[k], r);
    }
    clear(NAME);
}

static void two_classes(int i, UINT si, int k, UINT sk)
{
    char what[80];
    wsprintfA(what, "%s of %s and %s of %s", kind(si), inst_name[i], kind(sk), inst_name[k]);
    ATOM a = reg(NAME, i, si, 3), b = reg(NAME, k, sk, 4);
    say("API class %s: %d %d, one atom %d", what, a != 0, b != 0, a == b);
    find(what, NAME);
    if (b) {
        make(what, NAME);
        int r = drop(NAME, k);
        say("API class %s, second unregistered: %d", what, r);
        find(what, NAME);
    }
    clear(NAME);
}

/* a name the system has */
static void system_class(const char *name, int own)
{
    char what[80];
    WNDCLASSA c;
    WNDCLASSEXA x;
    static const int by[] = { NONE, EXE, ONE, USER, BOGUS };
    for (int i = 0; i < (int)(sizeof by / sizeof *by); i++) {
        memset(&c, 0, sizeof c);
        BOOL r = GetClassInfoA(inst[by[i]], name, &c);
        say("API class %s for %s: %d, of %s, style %x, name %d", name, inst_name[by[i]], r != 0, whose(c.hInstance),
            c.style, r && c.lpszClassName == name);
        memset(&x, 0, sizeof x);
        x.cbSize = sizeof x;
        r = GetClassInfoExA(inst[by[i]], name, &x);
        say("API class %s for %s, Ex: %d, of %s, size %d", name, inst_name[by[i]], r != 0, whose(x.hInstance), x.cbSize);
    }
    for (int i = 0; i < (int)(sizeof by / sizeof *by); i++) {
        int r = drop(name, by[i]);
        say("API class %s unregistered by %s: %d", name, inst_name[by[i]], r);
    }
    find(name, name);
    if (!own)
        return;
    for (int g = 0; g < 2; g++) {
        UINT style = g ? CS_GLOBALCLASS : 0;
        ATOM a = reg(name, EXE, style, 5);
        wsprintfA(what, "%s, a %s one of exe", name, kind(style));
        say("API class %s: %d", what, a != 0);
        find(what, name);
        make(what, name);
        int r = drop(name, EXE);
        say("API class %s, unregistered: %d", what, r);
        find(what, name);
    }
}

/* what a program that makes its own class of a system one reads */
static void system_bytes(void)
{
    static const char *const names[] = { "BUTTON", "EDIT", "STATIC", "LISTBOX", "COMBOBOX", "ComboLBox", "SCROLLBAR", "MDICLIENT",
                                         "#32768", "#32769", "#32770", "#32771", "#32772" };
    for (int i = 0; i < (int)(sizeof names / sizeof *names); i++) {
        WNDCLASSA c;
        memset(&c, 0, sizeof c);
        BOOL r = GetClassInfoA(NULL, names[i], &c);
        say("API class %s, the system's: %d, style %x, bytes %d %d, brush %d, cursor %d, icon %d", names[i], r != 0, c.style, c.cbClsExtra,
            c.cbWndExtra, (UINT_PTR)c.hbrBackground < 100 ? (int)(UINT_PTR)c.hbrBackground : -1, c.hCursor != 0, c.hIcon != 0);
    }
}

static void details(void)
{
    WNDCLASSA c;
    WNDCLASSEXA x;
    int r;
    /* a class with a window stays */
    ATOM a = reg(NAME, EXE, 0, 3);
    HWND w = CreateWindowExA(0, NAME, "", WS_POPUP, 0, 0, 10, 10, 0, 0, inst[EXE], 0);
    r = drop(NAME, EXE);
    say("API class with a window, unregistered: %d", r);
    r = drop(NAME, ONE);
    say("API class with a window, unregistered by dll1: %d", r);
    ATOM b = reg(NAME, ONE, 0, 4);
    say("API class with a window, another of dll1: %d", b != 0);
    r = drop(NAME, ONE);
    say("API class with a window, that one unregistered: %d", r);
    /* the class of another module, by the window */
    LONG o = SetClassLongA(w, GCL_HMODULE, (LONG)inst[ONE]);
    say("API class module changed: %s, now %s", whose((HINSTANCE)o), whose((HINSTANCE)GetClassLongA(w, GCL_HMODULE)));
    find("moved to dll1", NAME);
    DestroyWindow(w);
    r = drop(NAME, EXE);
    say("API class moved, unregistered by exe: %d", r);
    clear(NAME);

    /* by its atom, and the name in other case */
    a = reg(NAME, EXE, 0, 3);
    memset(&c, 0, sizeof c);
    BOOL q = GetClassInfoA(inst[EXE], (LPCSTR)(UINT_PTR)a, &c);
    say("API class by atom: %d, the atom as name %d", q != 0, c.lpszClassName == (LPCSTR)(UINT_PTR)a);
    static const char other[] = "aPIpROBEcLASS";
    memset(&c, 0, sizeof c);
    q = GetClassInfoA(inst[EXE], other, &c);
    say("API class in other case: %d, the caller's name %d", q != 0, c.lpszClassName == other);
    q = GetClassInfoA(inst[EXE], NAME, &c);
    say("API class info answers the atom: %d", (ATOM)q == a);
    memset(&x, 0, sizeof x);
    r = GetClassInfoExA(inst[EXE], NAME, &x);
    say("API class Ex without a size: %d, size %d, the atom %d", r != 0, x.cbSize, (ATOM)r == a);
    r = drop((LPCSTR)(UINT_PTR)a, ONE);
    say("API class by atom, unregistered by dll1: %d", r);
    r = drop((LPCSTR)(UINT_PTR)a, EXE);
    say("API class by atom, unregistered by exe: %d", r);
    r = drop(NAME, EXE);
    say("API class gone, unregistered: %d", r);
    q = GetClassInfoA(inst[EXE], NAME, &c);
    say("API class gone, info: %d", q != 0);
    r = drop("", EXE);
    say("API class without a name, unregistered: %d", r);

    /* what RegisterClassEx refuses */
    static const int sizes[] = { 0, 40, 47, 48, 49, 100 };
    for (int i = 0; i < (int)(sizeof sizes / sizeof *sizes); i++) {
        memset(&x, 0, sizeof x);
        x.cbSize = (UINT)sizes[i];
        x.lpfnWndProc = proc0;
        x.hInstance = inst[EXE];
        x.lpszClassName = NAME;
        a = RegisterClassExA(&x);
        say("API class of size %d: %d", sizes[i], a != 0);
        clear(NAME);
    }
    memset(&c, 0, sizeof c);
    c.hInstance = inst[EXE];
    c.lpszClassName = NAME;
    a = RegisterClassA(&c);
    say("API class without a procedure: %d", a != 0);
    clear(NAME);
    static const int extra[] = { -1, 40, 41, 1000 };
    for (int i = 0; i < 8; i++) {
        memset(&c, 0, sizeof c);
        c.lpfnWndProc = proc0;
        c.hInstance = inst[EXE];
        c.lpszClassName = NAME;
        *(i < 4 ? &c.cbWndExtra : &c.cbClsExtra) = extra[i & 3];
        a = RegisterClassA(&c);
        say("API class with %d %s bytes: %d", extra[i & 3], i < 4 ? "window" : "class", a != 0);
        clear(NAME);
    }
    static char longname[300];
    static const int len[] = { 63, 64, 127, 128, 255, 256 };
    for (int i = 0; i < (int)(sizeof len / sizeof *len); i++) {
        memset(longname, 'c', (size_t)len[i]);
        longname[len[i]] = 0;
        a = reg(longname, EXE, 0, 3);
        memset(&c, 0, sizeof c);
        q = GetClassInfoA(inst[EXE], longname, &c);
        longname[len[i] - 1] = 'x';
        BOOL q2 = GetClassInfoA(inst[EXE], longname, &c);
        longname[len[i] - 1] = 'c';
        say("API class name of %d: %d, found %d, with another end %d", len[i], a != 0, q != 0, q2 != 0);
        clear(longname);
    }
}

/* the classes of a DLL that is unloaded */
static void unload(void)
{
    static const UINT styles[] = { 0, CS_GLOBALCLASS };
    for (int g = 0; g < 2; g++) {
        HMODULE m = LoadLibraryA("LZ32.DLL");
        WNDCLASSA c;
        memset(&c, 0, sizeof c);
        c.style = styles[g];
        c.lpfnWndProc = proc0;
        c.hInstance = m;
        c.lpszClassName = "ApiProbeGone";
        ATOM a = RegisterClassA(&c);
        FreeLibrary(m);
        int gone = !GetModuleHandleA("LZ32.DLL");
        BOOL q = GetClassInfoA(m, "ApiProbeGone", &c);
        BOOL u = UnregisterClassA("ApiProbeGone", m);
        say("API class %s of an unloaded DLL: %d, unloaded %d, info %d, unregistered %d", kind(styles[g]), a != 0,
            gone, q != 0, u != 0);
    }
}

static LRESULT CALLBACK pass(int code, WPARAM wp, LPARAM lp) { return CallNextHookEx(NULL, code, wp, lp); }

/* a hook of one thread and of all, with a module and without */
static void hook_modules(void)
{
    static const struct { int id; const char *name; } ids[] = {
        { WH_CBT, "CBT" }, { WH_GETMESSAGE, "GETMESSAGE" }, { WH_CALLWNDPROC, "CALLWNDPROC" }, { WH_KEYBOARD, "KEYBOARD" },
        { WH_MOUSE, "MOUSE" }, { WH_SHELL, "SHELL" }, { WH_MSGFILTER, "MSGFILTER" }, { WH_SYSMSGFILTER, "SYSMSGFILTER" },
        { WH_JOURNALRECORD, "JOURNALRECORD" } };
    static const int by[] = { NONE, EXE, ONE, BOGUS };
    for (int i = 0; i < (int)(sizeof ids / sizeof *ids); i++)
        for (int all = 0; all < 2; all++) {
            static char line[200];
            int n = 0;
            for (int k = 0; k < (int)(sizeof by / sizeof *by); k++) {
                HHOOK h = SetWindowsHookExA(ids[i].id, pass, inst[by[k]], all ? 0 : GetCurrentThreadId());
                if (h)
                    UnhookWindowsHookEx(h);
                n += wsprintfA(line + n, " %s=%d", inst_name[by[k]], h != 0);
            }
            say("API hook %s of %s:%s", ids[i].name, all ? "all threads" : "a thread", line);
        }
    HHOOK h = SetWindowsHookExA(WH_CBT, NULL, inst[EXE], GetCurrentThreadId());
    say("API hook without a procedure: %d", h != 0);
}

static void adapters(void)
{
    static const char *const names[] = { NULL, "", "\\\\.\\DISPLAY1", "\\\\.\\Display1", "\\\\.\\DISPLAY", "DISPLAY", "\\\\.\\DISPLAY2",
                                         "\\\\.\\DISPLAY1\\Monitor0", "nosuch" };
    static const DWORD sizes[] = { 0, 4, 36, 40, 167, 168, 169, 296, 423, 424, 425, 600 };
    static BYTE b[700];
    DISPLAY_DEVICEA *d = (DISPLAY_DEVICEA *)b;
    const char *e;
    for (int i = 0; i < (int)(sizeof names / sizeof *names); i++)
        for (DWORD k = 0; k < 3; k++) {
            memset(b, 0, sizeof b);
            d->cb = sizeof *d;
            CLR;
            BOOL r = EnumDisplayDevicesA(names[i], k, d, 0);
            e = err();
            say("API adapters \"%s\" %lu: %d %s, flags %lx, name \"%s\"", names[i] ? names[i] : "null", k, r != 0, e, d->StateFlags,
                r ? d->DeviceName : "");
            /* the adapter's own depend on the card */
            if (r)
                say("%s adapters \"%s\", id \"%s\", key \"%s\"", names[i] ? "API" : "INFO", d->DeviceString, d->DeviceID,
                    d->DeviceKey);
        }
    for (int m = 0; m < 2; m++)
        for (int i = 0; i < (int)(sizeof sizes / sizeof *sizes); i++) {
            memset(b, 0, sizeof b);
            for (int k = 4; k < (int)sizeof b; k++)
                b[k] = 0xEE;
            d->cb = sizes[i];
            CLR;
            BOOL r = EnumDisplayDevicesA(m ? "\\\\.\\DISPLAY1" : NULL, 0, d, 0);
            e = err();
            int last = sizeof b - 1;
            while (last > 3 && b[last] == 0xEE)
                last--;
            say("API adapters %s, size %lu: %d %s, size after %lu, written past it %d", m ? "monitor" : "adapter", sizes[i], r != 0, e,
                d->cb, last >= (int)sizes[i] && last > 3);
        }
    static BYTE wide[900];
    DISPLAY_DEVICEW *w = (DISPLAY_DEVICEW *)wide;
    w->cb = sizeof *w;
    CLR;
    BOOL r = EnumDisplayDevicesW(NULL, 0, w, 0);
    e = err();
    say("API adapters, W: %d %s", r != 0, e);
}

void classes(void)
{
    static const int who[] = { NONE, EXE, ONE, BOGUS };
    inst[EXE] = GetModuleHandleA(NULL);
    inst[ONE] = LoadLibraryA("VERSION.DLL");
    inst[TWO] = LoadLibraryA("MSVCRT.DLL");
    inst[USER] = GetModuleHandleA("USER32.DLL");
    inst[BOGUS] = (HINSTANCE)0x12340000;
    say("API class modules: %d %d", inst[ONE] != 0, inst[TWO] != 0);
    for (int g = 0; g < 2; g++)
        for (int i = 0; i < INSTS; i++)
            one_class(i, g ? CS_GLOBALCLASS : 0);
    for (int g = 0; g < 4; g++)
        for (int i = 0; i < 4; i++)
            for (int k = 0; k < 4; k++)
                two_classes(who[i], g & 1 ? CS_GLOBALCLASS : 0, who[k], g & 2 ? CS_GLOBALCLASS : 0);
    system_class("BUTTON", 1);
    system_class("#32770", 0);
    system_bytes();
    details();
    unload();
    adapters();
    hook_modules();
}
