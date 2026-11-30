/* W16TEST.EXE - loads the hand-made 16-bit DLL W16TEST.DRV through
 * W16HOST.DLL and calls its functions: Pascal arguments and results, the
 * automatic data segment and LibMain, KERNEL imports (by ordinal, by
 * name, a fixup chain, constants such as __A000H). Prints
 * "W16TEST: PASS"; the exit code is the number of the failed check.
 * With /T the output also goes to the QEMU debug console, /V traces the
 * host. "W16TEST /L file.drv" only loads a driver and reports (local
 * experiments with real drivers; nothing is checked).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>

typedef unsigned short u16;
typedef unsigned int u32;

static int testmode;
static HANDLE out;

static int len(const char *s) { int n = 0; while (s[n]) n++; return n; }

static void say(const char *s)
{
    DWORD w;
    WriteFile(out, s, (DWORD)len(s), &w, NULL);
    if (testmode)
        for (; *s; s++)
            __asm__ volatile("outb %0, $0xe9" :: "a"(*s));
}

static void hex(u32 v)
{
    char b[11] = "0x";
    for (int i = 0; i < 8; i++)
        b[2 + i] = "0123456789ABCDEF"[(v >> (28 - 4 * i)) & 15];
    b[10] = 0;
    say(b);
}

static void fail(int n, const char *what, u32 got)
{
    char b[8] = { 'F', 'A', 'I', 'L', ' ', (char)('0' + n / 10), (char)('0' + n % 10), 0 };
    say("W16TEST: ");
    say(b);
    say(": ");
    say(what);
    say(", got ");
    hex(got);
    say("\r\n");
    ExitProcess((UINT)n);
}

typedef int (WINAPI *init_fn)(int);
typedef u16 (WINAPI *load_fn)(const char *);
typedef u32 (WINAPI *proc_fn)(u16, const char *);
typedef u32 (WINAPI *call_fn)(u32, const u16 *, int, void *);
typedef void *(WINAPI *mapsl_fn)(u32);

void __stdcall start(void)
{
    out = GetStdHandle(STD_OUTPUT_HANDLE);
    const char *cmd = GetCommandLineA(), *load = 0;
    int trace = 0;
    for (const char *p = cmd; *p; p++)
        if (p[0] == '/' && (p[1] | 0x20) == 't')
            testmode = 1;
        else if (p[0] == '/' && (p[1] | 0x20) == 'v')
            trace = 1;
        else if (p[0] == '/' && (p[1] | 0x20) == 'l') {
            load = p + 2;
            while (*load == ' ')
                load++;
        }
    HMODULE h = LoadLibraryA("W16HOST.DLL");
    if (!h)
        fail(1, "W16HOST.DLL not loaded", 0);
    init_fn W16_Init = (init_fn)GetProcAddress(h, "W16_Init");
    load_fn W16_LoadModule = (load_fn)GetProcAddress(h, "W16_LoadModule");
    proc_fn W16_GetProcAddress = (proc_fn)GetProcAddress(h, "W16_GetProcAddress");
    call_fn W16_CallProc = (call_fn)GetProcAddress(h, "W16_CallProc");
    mapsl_fn W16_MapSL = (mapsl_fn)GetProcAddress(h, "W16_MapSL");
    if (!W16_Init || !W16_LoadModule || !W16_GetProcAddress || !W16_CallProc || !W16_MapSL)
        fail(2, "W16HOST.DLL exports", 0);
    if (W16_Init(trace))
        fail(3, "W16_Init", 0);

    if (load) {
        char path[128];
        int n = 0;
        while (load[n] && load[n] != ' ' && n < 127) {
            path[n] = load[n];
            n++;
        }
        path[n] = 0;
        u16 m = W16_LoadModule(path);
        say("W16TEST: ");
        say(path);
        say(m ? " loaded, handle " : " not loaded ");
        hex(m);
        say("\r\n");
        ExitProcess(m ? 0 : 1);
    }

    u16 m = W16_LoadModule("W16TEST.DRV");
    if (!m)
        fail(4, "W16TEST.DRV not loaded", 0);
    u32 test1 = W16_GetProcAddress(m, "TEST1");
    if (!test1 || test1 != W16_GetProcAddress(m, (const char *)1))
        fail(5, "GetProcAddress by name and ordinal", test1);
    u16 a1[3] = { 5, 0x0001, 0x0FFF };      /* Test1(5, 0x00010FFF) */
    u32 r = W16_CallProc(test1, a1, 3, 0);
    if (r != 0x00011004)
        fail(6, "Pascal arguments", r);
    r = W16_CallProc(W16_GetProcAddress(m, "GETINIT"), 0, 0, 0);
    if ((r & 0xFFFF) != 0x1234)
        fail(7, "LibMain and the patched prologue", r);
    r = W16_CallProc(W16_GetProcAddress(m, (const char *)3), 0, 0, 0);
    if ((r & 0xFFFF) != 1)
        fail(8, "KERNEL imports", r);
    r = W16_CallProc(W16_GetProcAddress(m, (const char *)4), 0, 0, 0);
    if (r != 0xA0000)
        fail(9, "__A000H", r);
    r = W16_CallProc(W16_GetProcAddress(m, (const char *)5), 0, 0, 0);
    const char *s = W16_MapSL(r), *want = "hello from 16 bits";
    for (int i = 0; !s || want[i] || s[i]; i++)
        if (!s || s[i] != want[i])
            fail(10, "internal selector fixup", r);
    u16 a6[1] = { 77 };
    r = W16_CallProc(W16_GetProcAddress(m, (const char *)6), a6, 1, 0);
    if ((r & 0xFFFF) != 77)
        fail(11, "GetPrivateProfileInt", r);
    say("W16TEST: PASS\r\n");
    ExitProcess(0);
}
