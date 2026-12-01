/* W16TEST.EXE - loads the hand-made 16-bit DLL W16TEST.DRV through
 * W16HOST.DLL and calls its functions: Pascal arguments and results, the
 * automatic data segment and LibMain, KERNEL imports (by ordinal, by
 * name, a fixup chain, constants such as __A000H). Prints
 * "W16TEST: PASS"; the exit code is the number of the failed check.
 * With /T the output also goes to the QEMU debug console, /V traces the
 * host. "W16TEST /L file.drv" only loads a driver and reports (local
 * experiments with real drivers; nothing is checked). "/F file" also
 * writes what it printed and the host's trace (/V) to that file when it
 * is done: the log on real hardware.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>

typedef unsigned short u16;
typedef unsigned int u32;

static int testmode;
static HANDLE out;
static char said[4096];
static int nsaid;

static int len(const char *s) { int n = 0; while (s[n]) n++; return n; }

static void say(const char *s)
{
    DWORD w;
    WriteFile(out, s, (DWORD)len(s), &w, NULL);
    for (const char *q = s; *q && nsaid < (int)sizeof said; q++)
        said[nsaid++] = *q;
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
typedef const char *(WINAPI *getlog_fn)(u32 *);

static char logpath[128];

/* /F: the output and the host's trace into the file */
static void write_log(HMODULE h)
{
    if (!logpath[0])
        return;
    HANDLE f = CreateFileA(logpath, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) {
        say("W16TEST: cannot create the log file\r\n");
        return;
    }
    DWORD w;
    WriteFile(f, said, (DWORD)nsaid, &w, NULL);
    getlog_fn W16_GetLog = h ? (getlog_fn)GetProcAddress(h, "W16_GetLog") : 0;
    u32 n = 0;
    const char *t = W16_GetLog ? W16_GetLog(&n) : 0;
    if (t && n) {
        WriteFile(f, "--- trace ---\r\n", 15, &w, NULL);
        WriteFile(f, t, n, &w, NULL);
    }
    CloseHandle(f);
}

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
        else if (p[0] == '/' && (p[1] | 0x20) == 'i')
            enable = 2;             /* InquireInfo only */
        else if (p[0] == '/' && (p[1] | 0x20) == 'n')
            enable = 3;             /* enable, but do not draw */
        else if (p[0] == '/' && (p[1] | 0x20) == 'f') {
            const char *q = p + 2;
            int n = 0;
            while (*q == ' ')
                q++;
            while (*q && *q != ' ' && n < (int)sizeof logpath - 1)
                logpath[n++] = *q++;
            logpath[n] = 0;
        } else if (p[0] == '/' && (p[1] | 0x20) == 'l') {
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
            if (enable != 2 && (u16)gi[13] && (u16)gi[13] <= sizeof pdev) {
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
                if ((u16)r && enable == 1) {
                    /* draw through the driver: a red brush, PATCOPY, then
                     * a screen to screen copy */
                    static unsigned char lb[8] = { 0, 0, 0xFF, 0, 0, 0 }, pb[1024];
                    static short dm[16] = { 13 };
                    u32 pl = W16_MapLS(lb, sizeof lb), pp = W16_MapLS(pb, sizeof pb), pm = W16_MapLS(dm, sizeof dm);
                    u16 ro[9] = { (u16)(pd >> 16), (u16)pd, 2, (u16)(pl >> 16), (u16)pl, (u16)(pp >> 16), (u16)pp, 0, 0 };
                    r = W16_CallProc(W16_GetProcAddress(m, (const char *)10), ro, 9, 0);
                    say("W16TEST: RealizeObject returned ");
                    hex(r);
                    u16 bb[16] = { (u16)(pd >> 16), (u16)pd, 40, 40, 0, 0, 0, 0, 200, 120,
                                   0x00F0, 0x0021, (u16)(pp >> 16), (u16)pp, (u16)(pm >> 16), (u16)pm };
                    r = W16_CallProc(W16_GetProcAddress(m, (const char *)1), bb, 16, 0);
                    say(", BitBlt(PATCOPY) ");
                    hex(r);
                    u16 cc[16] = { (u16)(pd >> 16), (u16)pd, 300, 200, (u16)(pd >> 16), (u16)pd, 40, 40, 200, 120,
                                   0x00CC, 0x0020, 0, 0, (u16)(pm >> 16), (u16)pm };
                    r = W16_CallProc(W16_GetProcAddress(m, (const char *)1), cc, 16, 0);
                    say(", BitBlt(SRCCOPY) ");
                    hex(r);
                    say("\r\n");
                }
            }
        }
        write_log(h);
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
    /* the built-in DIB engine on a 16x8 32 bpp bottom-up memory DIB:
     * CreateDIBPDevice, ColorInfo, RealizeObject (brush), Output
     * (rectangle), BitBlt (SRCCOPY within the surface) */
    u16 dib = W16_LoadModule("DIBENG");
    if (!dib)
        fail(14, "DIBENG not loaded", 0);
    static u32 bmi[10] = { 40, 16, 8, 0x00200001, 0 };
    static u32 bits[16 * 8], phys;
    static unsigned char de[0x30], logbr[8] = { 0, 0, 0xFF, 0, 0, 0 }, pbr[512];
    static short rect[4] = { 2, 1, 6, 4 }, dm[24] = { 13 };   /* DRAWMODE with StretchBltMode */
    u32 pb = W16_MapLS(bmi, sizeof bmi), pd = W16_MapLS(de, sizeof de);
    u32 pbits = W16_MapLS(bits, sizeof bits);
    u16 c[7] = { (u16)(pb >> 16), (u16)pb, (u16)(pd >> 16), (u16)pd, (u16)(pbits >> 16), (u16)pbits, 0 };
    r = W16_CallProc(W16_GetProcAddress(dib, "CreateDIBPDevice"), c, 7, 0);
    if (r != 0x30 || de[0] != 0x50 || de[1] != 0x52)
        fail(15, "CreateDIBPDevice", r);
    u32 pp = W16_MapLS(&phys, 4);
    u16 ci[6] = { (u16)(pd >> 16), (u16)pd, 0, 0xFF, (u16)(pp >> 16), (u16)pp };
    r = W16_CallProc(W16_GetProcAddress(dib, (const char *)2), ci, 6, 0);
    if ((r & 0xFFFFFF) != 0xFF || phys != 0xFF0000)
        fail(16, "DIB_ColorInfo", phys);
    u32 pl = W16_MapLS(logbr, sizeof logbr), pr = W16_MapLS(pbr, sizeof pbr);
    u16 ro[9] = { (u16)(pd >> 16), (u16)pd, 2, (u16)(pl >> 16), (u16)pl, (u16)(pr >> 16), (u16)pr, 0, 0 };
    r = W16_CallProc(W16_GetProcAddress(dib, (const char *)10), ro, 9, 0);
    if (!r)
        fail(17, "DIB_RealizeObject (brush)", r);
    u32 pt = W16_MapLS(rect, sizeof rect), pm = W16_MapLS(dm, sizeof dm);
    u16 o[14] = { (u16)(pd >> 16), (u16)pd, 6, 2, (u16)(pt >> 16), (u16)pt, 0, 0,
                  (u16)(pr >> 16), (u16)pr, (u16)(pm >> 16), (u16)pm, 0, 0 };
    r = W16_CallProc(W16_GetProcAddress(dib, (const char *)8), o, 14, 0);
#define PX(x, y) bits[(7 - (y)) * 16 + (x)]
    if ((r & 0xFFFF) != 1 || PX(2, 1) != 0xFF0000 || PX(5, 3) != 0xFF0000 ||
        PX(6, 3) || PX(5, 4) || PX(1, 1) || PX(2, 0))
        fail(18, "DIB_Output (rectangle)", PX(2, 1));
    u16 bb[16] = { (u16)(pd >> 16), (u16)pd, 10, 4, (u16)(pd >> 16), (u16)pd, 2, 1, 4, 3,
                   0x00CC, 0x0020, 0, 0, (u16)(pm >> 16), (u16)pm };
    r = W16_CallProc(W16_GetProcAddress(dib, (const char *)1), bb, 16, 0);
    if (PX(10, 4) != 0xFF0000 || PX(13, 6) != 0xFF0000 || PX(14, 6) || PX(10, 7) || PX(9, 4))
        fail(19, "DIB_BitBlt (SRCCOPY)", PX(10, 4));
    /* DIB_ExtTextOut: "AB" in a two character font 4 pixels high (A 3
     * wide, B 2 wide) at (9, 0), clipped from x = 10 */
    static unsigned char fi[112];
    static short tdm[16] = { 13, 1, 0, 0, 0x3456, 0x0012 }, clip[4] = { 10, 0, 16, 8 };
    static char ab[2] = { 'A', 'B' };
    fi[22] = 4;                                 /* dfPixHeight */
    fi[29] = 'A';                               /* dfFirstChar, dfLastChar */
    fi[30] = 'B';
    fi[82] = 3; fi[84] = 100;                   /* A: width, glyph offset */
    fi[88] = 2; fi[90] = 104;                   /* B */
    fi[96] = 106;                               /* the entry after the last */
    fi[100] = 0xE0; fi[101] = 0xA0; fi[102] = 0xE0; fi[103] = 0xA0;
    fi[104] = 0xC0; fi[106] = 0xC0;
    u32 pf = W16_MapLS(fi, sizeof fi), ps = W16_MapLS(ab, 2), pc = W16_MapLS(clip, sizeof clip);
    u32 ptd = W16_MapLS(tdm, sizeof tdm);
    u16 et[20] = { (u16)(pd >> 16), (u16)pd, 9, 0, (u16)(pc >> 16), (u16)pc, (u16)(ps >> 16), (u16)ps, 2,
                   (u16)(pf >> 16), (u16)pf, (u16)(ptd >> 16), (u16)ptd, 0, 0, 0, 0, 0, 0, 0 };
    r = W16_CallProc(W16_GetProcAddress(dib, (const char *)14), et, 20, 0);
    if (r != 0x00040005 || PX(10, 0) != 0x123456 || PX(9, 0) || PX(10, 1) || PX(11, 1) != 0x123456 ||
        PX(12, 0) != 0x123456 || PX(12, 1) || PX(13, 2) != 0x123456 || PX(14, 0))
        fail(20, "DIB_ExtTextOut", r);
    /* DIB_StretchBlt on a second 16x8 32 bpp DIB: a 2x2 block made 4x4,
     * mirrored, then shrunk again with a clip rectangle */
    static u32 bits2[16 * 8], bits3[16 * 8];
    static unsigned char de2[0x30], de3[0x30];
#define P2(x, y) bits2[(7 - (y)) * 16 + (x)]
#define P3(x, y) bits3[(7 - (y)) * 16 + (x)]
    P2(0, 0) = 1; P2(1, 0) = 2; P2(0, 1) = 3; P2(1, 1) = 4;
    u32 pd2 = W16_MapLS(de2, sizeof de2), pd3 = W16_MapLS(de3, sizeof de3);
    u32 pbits2 = W16_MapLS(bits2, sizeof bits2), pbits3 = W16_MapLS(bits3, sizeof bits3);
    u16 c2[7] = { (u16)(pb >> 16), (u16)pb, (u16)(pd2 >> 16), (u16)pd2, (u16)(pbits2 >> 16), (u16)pbits2, 0 };
    u16 c3[7] = { (u16)(pb >> 16), (u16)pb, (u16)(pd3 >> 16), (u16)pd3, (u16)(pbits3 >> 16), (u16)pbits3, 0 };
    if (W16_CallProc(W16_GetProcAddress(dib, "CreateDIBPDevice"), c2, 7, 0) != 0x30 ||
        W16_CallProc(W16_GetProcAddress(dib, "CreateDIBPDevice"), c3, 7, 0) != 0x30)
        fail(21, "CreateDIBPDevice (second and third DIB)", 0);
    u32 stretchblt = W16_GetProcAddress(dib, (const char *)27);
    u16 sb[20] = { (u16)(pd2 >> 16), (u16)pd2, 4, 0, 4, 4, (u16)(pd2 >> 16), (u16)pd2, 0, 0, 2, 2,
                   0x00CC, 0x0020, 0, 0, (u16)(pm >> 16), (u16)pm, 0, 0 };
    r = W16_CallProc(stretchblt, sb, 20, 0);
    if ((r & 0xFFFF) != 1 || P2(4, 0) != 1 || P2(5, 1) != 1 || P2(6, 0) != 2 || P2(7, 3) != 4 ||
        P2(4, 2) != 3 || P2(8, 0) || P2(4, 4))
        fail(22, "DIB_StretchBlt (2x)", P2(6, 0));
    u16 sm[20] = { (u16)(pd2 >> 16), (u16)pd2, 12, 0, (u16)-2, 1, (u16)(pd2 >> 16), (u16)pd2, 0, 0, 2, 1,
                   0x00CC, 0x0020, 0, 0, (u16)(pm >> 16), (u16)pm, 0, 0 };
    W16_CallProc(stretchblt, sm, 20, 0);
    static short sclip[4] = { 0, 4, 1, 8 };
    u32 psc = W16_MapLS(sclip, sizeof sclip);
    u16 ss[20] = { (u16)(pd2 >> 16), (u16)pd2, 0, 4, 2, 2, (u16)(pd2 >> 16), (u16)pd2, 4, 0, 4, 4,
                   0x00CC, 0x0020, 0, 0, (u16)(pm >> 16), (u16)pm, (u16)(psc >> 16), (u16)psc };
    W16_CallProc(stretchblt, ss, 20, 0);
    if (P2(10, 0) != 2 || P2(11, 0) != 1 || P2(12, 0) || P2(9, 0) ||
        P2(0, 4) != 1 || P2(0, 5) != 3 || P2(1, 4) || P2(1, 5))
        fail(23, "DIB_StretchBlt (mirrored, shrunk, clipped)", P2(10, 0) | P2(0, 5) << 8);
    /* DIB_StretchDIBits: a bottom-up 2x2 8 bpp DIB (red, blue) made 4x4 */
    static u32 bmi8[12] = { 40, 2, 2, 0x00080001, 0, 0, 0, 0, 2, 0, 0x00FF0000, 0x000000FF };
    static unsigned char dib8[8] = { 1, 0, 0, 0, 0, 1, 0, 0 };     /* bottom line first */
    u32 pi8 = W16_MapLS(bmi8, sizeof bmi8), pb8 = W16_MapLS(dib8, sizeof dib8);
    u16 sd[25] = { (u16)(pd2 >> 16), (u16)pd2, 0, 12, 4, 4, 4, 0, 0, 2, 2,
                   (u16)(pb8 >> 16), (u16)pb8, (u16)(pi8 >> 16), (u16)pi8, 0, 0, 0x00CC, 0x0020, 0, 0,
                   (u16)(pm >> 16), (u16)pm, 0, 0 };
    r = W16_CallProc(W16_GetProcAddress(dib, (const char *)28), sd, 25, 0);
    if ((r & 0xFFFF) != 1 || P2(12, 4) != 0xFF0000 || P2(13, 5) != 0xFF0000 || P2(14, 4) != 0xFF ||
        P2(12, 6) != 0xFF || P2(15, 7) != 0xFF0000 || P2(11, 4))
        fail(24, "DIB_StretchDIBits", P2(12, 4));
    /* the software cursor on the third DIB: an 8x2 monochrome shape with
     * its hot spot at (1, 1): white, black, screen, inverted pixels */
    for (int i = 0; i < 16 * 8; i++)
        bits3[i] = 0x112233;
    static unsigned char shape[12 + 8] = { 1, 0, 1, 0, 8, 0, 2, 0, 2, 0, 1, 1,
                                           0x0F, 0xFF, 0xFF, 0xFF,           /* AND */
                                           0xC4, 0x00, 0x80, 0x00 };         /* XOR */
    u32 psh = W16_MapLS(shape, sizeof shape);
    u16 sc[4] = { (u16)(psh >> 16), (u16)psh, (u16)(pd3 >> 16), (u16)pd3 };
    W16_CallProc(W16_GetProcAddress(dib, (const char *)102), sc, 4, 0);
    u16 mc[4] = { 5, 3, (u16)(pd3 >> 16), (u16)pd3 };
    W16_CallProc(W16_GetProcAddress(dib, (const char *)103), mc, 4, 0);
    if (P3(4, 2) != 0xFFFFFF || P3(5, 2) != 0xFFFFFF || P3(6, 2) || P3(7, 2) || P3(8, 2) != 0x112233 ||
        P3(9, 2) != 0xEEDDCC || P3(4, 3) != 0xEEDDCC || P3(5, 3) != 0x112233 || P3(0, 0) != 0x112233)
        fail(25, "DIB_SetCursorExt, DIB_MoveCursorExt", P3(4, 2));
    /* drawing over it takes it off and puts it back on the new pixels */
    u16 bc[16] = { (u16)(pd3 >> 16), (u16)pd3, 0, 0, 0, 0, 0, 0, 16, 8,
                   0x00F0, 0x0021, (u16)(pr >> 16), (u16)pr, (u16)(pm >> 16), (u16)pm };
    W16_CallProc(W16_GetProcAddress(dib, (const char *)1), bc, 16, 0);
    if (P3(4, 2) != 0xFFFFFF || P3(8, 2) != 0xFF0000 || P3(9, 2) != 0x00FFFF || P3(0, 0) != 0xFF0000 ||
        P3(6, 2))
        fail(26, "cursor exclusion around BitBlt", P3(9, 2));
    u16 mc2[4] = { 12, 6, (u16)(pd3 >> 16), (u16)pd3 };
    W16_CallProc(W16_GetProcAddress(dib, (const char *)103), mc2, 4, 0);
    u16 ba[7] = { (u16)(pd3 >> 16), (u16)pd3, 10, 4, 14, 8, 0x0009 };
    W16_CallProc(W16_GetProcAddress(dib, (const char *)105), ba, 7, 0);
    u32 during = P3(11, 5);
    u16 ea[3] = { (u16)(pd3 >> 16), (u16)pd3, 0x0009 };
    W16_CallProc(W16_GetProcAddress(dib, (const char *)106), ea, 3, 0);
    if (P3(4, 2) != 0xFF0000 || P3(6, 2) != 0xFF0000 || during != 0xFF0000 || P3(11, 5) != 0xFFFFFF)
        fail(27, "DIB_BeginAccess/DIB_EndAccess (CURSOREXCLUDE)", during);
    u16 hc[4] = { 0, 0, (u16)(pd3 >> 16), (u16)pd3 };
    W16_CallProc(W16_GetProcAddress(dib, (const char *)102), hc, 4, 0);
    if (P3(11, 5) != 0xFF0000 || P3(12, 5) != 0xFF0000)
        fail(28, "DIB_SetCursorExt (hide)", P3(11, 5));
    say("W16TEST: PASS\r\n");
    ExitProcess(0);
}
