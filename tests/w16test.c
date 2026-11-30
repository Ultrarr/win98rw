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
typedef u32 (WINAPI *mapls_fn)(const void *, u32);

void __stdcall start(void)
{
    out = GetStdHandle(STD_OUTPUT_HANDLE);
    const char *cmd = GetCommandLineA(), *load = 0;
    int trace = 0, enable = 0;
    for (const char *p = cmd; *p; p++)
        if (p[0] == '/' && (p[1] | 0x20) == 't')
            testmode = 1;
        else if (p[0] == '/' && (p[1] | 0x20) == 'v')
            trace = 1;
        else if (p[0] == '/' && (p[1] | 0x20) == 'e')
            enable = 1;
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
        if (m && enable) {
            /* Enable(lpDevice, InquireInfo, "DISPLAY", 0, 0): GDIINFO */
            mapls_fn W16_MapLS = (mapls_fn)GetProcAddress(h, "W16_MapLS");
            static unsigned char info[256];
            u32 pi = W16_MapLS(info, sizeof info), pt = W16_MapLS("DISPLAY", 8);
            u16 a[9] = { (u16)(pi >> 16), (u16)pi, 1, (u16)(pt >> 16), (u16)pt, 0, 0, 0, 0 };
            u32 r = W16_CallProc(W16_GetProcAddress(m, (const char *)5), a, 9, 0);
            const short *gi = (const short *)info;
            say("W16TEST: Enable(InquireInfo) returned ");
            hex(r);
            say(", version ");
            hex((u16)gi[0]);
            say(", size ");
            hex((u16)gi[4]);
            say("x");
            hex((u16)gi[5]);
            say(", bpp ");
            hex((u16)gi[6]);
            say(", PDEVICE size ");
            hex((u16)gi[13]);
            say("\r\n");
            /* then Enable(lpDevice, EnableDevice, ...) into a PDEVICE */
            static unsigned char pdev[8192];
            if ((u16)gi[13] && (u16)gi[13] <= sizeof pdev) {
                u32 pd = W16_MapLS(pdev, sizeof pdev);
                u16 b[9] = { (u16)(pd >> 16), (u16)pd, 0, (u16)(pt >> 16), (u16)pt, 0, 0, 0, 0 };
                r = W16_CallProc(W16_GetProcAddress(m, (const char *)5), b, 9, 0);
                const u16 *de = (const u16 *)pdev;
                say("W16TEST: Enable(EnableDevice) returned ");
                hex(r);
                say(", type ");
                hex(de[0]);
                say(", ");
                hex(de[1]);
                say("x");
                hex(de[2]);
                say(", pitch ");
                hex(de[3]);
                say(", bpp ");
                hex(((const unsigned char *)pdev)[9]);
                say("\r\n");
            }
        }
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
    /* the VDD's protected mode API, as display drivers call it: INT 2Fh
     * AX=1684h BX=0Ah, then VDD_GET_DISPLAY_CONFIG (85h) into ES:DI */
    u32 es = 0, di = 0;
    __asm__ volatile("push %%es\n int $0x2f\n movw %%es, %w0\n pop %%es"
                     : "=r"(es), "=D"(di) : "a"(0x1684), "b"(0x0A), "D"(0) : "memory", "cc");
    es &= 0xFFFF;
    if (!es)
        fail(12, "no VDD protected mode entry", 0);
    struct { u32 eax, ebx, ecx, edx, esi, edi; u16 ds, es; } rg = { 0x85, 1, 50, 0, 0, 0, 0, 0 };
    static u16 dinfo[25];
    mapls_fn W16_MapLS = (mapls_fn)GetProcAddress(h, "W16_MapLS");
    rg.es = (u16)(W16_MapLS(dinfo, sizeof dinfo) >> 16);
    W16_CallProc((es << 16) | (di & 0xFFFF), 0, 0, &rg);
    /* DISPLAYINFO: size, flags, devnode (2 words), name (8), x, y, dpi, planes/bpp */
    if (dinfo[0] < 50 || dinfo[12] == 0 || dinfo[13] == 0 || (dinfo[15] >> 8) == 0)
        fail(13, "VDD_GET_DISPLAY_CONFIG", dinfo[12] | (u32)dinfo[13] << 16);
    say("W16TEST: PASS\r\n");
    ExitProcess(0);
}
