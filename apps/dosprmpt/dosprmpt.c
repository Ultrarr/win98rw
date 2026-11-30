/* DOSPRMPT.EXE - "MS-DOS Prompt" for win98rw: a DOS VM in a window.
 *
 * DOSPRMPT [program [arguments]] starts the program (default: COMSPEC, the
 * command shell) in a new DOS VM and shows its text screen in a window,
 * as the MS-DOS Prompt of Windows 98 does. Keys typed into the window go
 * to the VM; Alt+Enter puts it full screen (Alt+Enter there brings it back
 * into the window). The window closes when the VM ends; closing the
 * window while the VM runs asks first, and ends the VM by typing EXIT.
 * A VM that sets a graphics mode goes full screen by itself.
 *
 * Uses KERNEL32's W98RW_DosVm* functions (looked up with GetProcAddress,
 * so on another Windows it just says it needs win98rw). No C runtime:
 * imports only KERNEL32, USER32 and GDI32. The strings are resources in
 * English and Russian (dosprmpt.rc); LoadStringA picks the user's language,
 * from DOSPRMPT.DLL's own resources in the DLL.
 *
 * DOSPRMPT /T is the CI self-test: it types a command, checks the output
 * in the window, goes full screen and back, types EXIT and checks that the
 * VM and the window end, and that the title is our resource string. It
 * prints DOSPRMPT: PASS or DOSPRMPT: FAIL n to the QEMU debug console
 * (port E9h).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "dosprmptres.h"

void *memset(void *d, int c, unsigned n)
{
    unsigned char *p = d;
    while (n--)
        *p++ = (unsigned char)c;
    return d;
}

void *memcpy(void *d, const void *s, unsigned n)
{
    unsigned char *p = d;
    const unsigned char *q = s;
    while (n--)
        *p++ = *q++;
    return d;
}

typedef DWORD (WINAPI *create_t)(LPCSTR, LPCSTR);
typedef DWORD (WINAPI *screen_t)(DWORD, LPVOID, DWORD);
typedef DWORD (WINAPI *keys_t)(DWORD, const BYTE *, DWORD);
typedef BOOL (WINAPI *full_t)(DWORD, BOOL);
typedef BOOL (WINAPI *req_t)(DWORD);

static create_t vm_create;
static screen_t vm_screen;
static keys_t vm_keys;
static full_t vm_full;
static req_t vm_request_full;

#define MAXCOLS 132
#define MAXROWS 60
#define SCRSIZE (16 + MAXCOLS * MAXROWS * 2)

/* one DOS window; several can be open in a program that hosts them
 * through DOSPRMPT.DLL */
struct dw {
    DWORD f_vm;                         /* the VM's id, 0 once it ended */
    BYTE f_scr[SCRSIZE];                /* header + cells, as last read */
    int f_have_screen;
    int f_cols, f_rows;
    HWND f_wnd;
    int f_blink_on;
    BYTE f_pend[256];                   /* keys waiting for room in the VM's queue (16) */
    int f_pend_n;
};
static struct dw *D;                    /* the window being handled */
#define vm (D->f_vm)
#define scr (D->f_scr)
#define have_screen (D->f_have_screen)
#define cols (D->f_cols)
#define rows (D->f_rows)
#define main_wnd (D->f_wnd)
#define blink_on (D->f_blink_on)
#define pend (D->f_pend)
#define pend_n (D->f_pend_n)

static int cw = 8, ch = 16;             /* character cell in pixels */
static HFONT font;
static int test_mode;                   /* DOSPRMPT /T */
static int standalone;                  /* DOSPRMPT.EXE: quit with the last window */
static int windows;                     /* open DOS windows */
static HINSTANCE inst;                  /* the EXE, or the DLL (DllMain) */

#define TIMER_POLL 1
#define TIMER_BLINK 2
#define TIMER_TEST 3

/* the 16 text colours of the VGA */
static const COLORREF vga[16] = {
    RGB(0, 0, 0), RGB(0, 0, 170), RGB(0, 170, 0), RGB(0, 170, 170),
    RGB(170, 0, 0), RGB(170, 0, 170), RGB(170, 85, 0), RGB(170, 170, 170),
    RGB(85, 85, 85), RGB(85, 85, 255), RGB(85, 255, 85), RGB(85, 255, 255),
    RGB(255, 85, 85), RGB(255, 85, 255), RGB(255, 255, 85), RGB(255, 255, 255),
};

static void e9(const char *s)
{
    for (; *s; s++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*s));
}

static void test_fail(int n, const char *what)
{
    char b[160];
    if (D) {
    wsprintfA(b, "DOSPRMPT: vm %d screen %d flags %x mode %x %dx%d\r\n", (int)vm, have_screen, scr[3], scr[0], scr[1], scr[2]);
    e9(b);
    for (int y = 0; have_screen && (scr[3] & 1) && y < rows; y++) {
        int x = 0;
        for (; x < cols && x < 80; x++) {
            BYTE c = scr[16 + (y * cols + x) * 2];
            b[x] = c >= ' ' && c < 0x7F ? (char)c : '.';
        }
        b[x] = '\r'; b[x + 1] = '\n'; b[x + 2] = 0;
        e9(b);
    }
    }
    wsprintfA(b, "DOSPRMPT: FAIL %d: %s\r\n", n, what);
    e9(b);
    ExitProcess((UINT)n);
}

/* ------------------------------------------------------------ strings */

/* Our resource string in the user's language (from inst, so the DLL reads
 * its own), loaded once; def (English) when it is missing */
static const char *str(UINT id, const char *def)
{
    static char pool[1024];
    static int used;
    static const char *s[IDS_DOS_LAST + 1];
    if (id > IDS_DOS_LAST)
        return def;
    if (s[id])
        return s[id];
    int room = (int)sizeof pool - used;
    int n = room > 2 ? LoadStringA(inst, id, pool + used, room) : 0;
    if (n <= 0 || n >= room - 1)
        return def;
    s[id] = pool + used;
    used += n + 1;
    return s[id];
}

/* ------------------------------------------------------------ keys */

static void flush_keys(void)
{
    if (!vm || !pend_n)
        return;
    DWORD took = vm_keys(vm, pend, (DWORD)pend_n);
    if (took) {
        pend_n -= (int)took;
        for (int i = 0; i < pend_n; i++)
            pend[i] = pend[i + took];
    }
}

static void put_code(BYTE c)
{
    if (pend_n < (int)sizeof pend)
        pend[pend_n++] = c;
}

/* one key press: modifiers down, the key down and up, modifiers up. Our
 * USER32 gets keys from the BIOS, so it reports a key with its
 * modifiers rather than separate Shift/Ctrl/Alt presses. */
static void send_key(UINT vk, LPARAM lp)
{
    BYTE scan = (BYTE)(lp >> 16);
    int ext = (lp >> 24) & 1;
    if (!scan)
        return;
    int shift = vk != VK_SHIFT && (GetKeyState(VK_SHIFT) & 0x8000);
    int ctrl = vk != VK_CONTROL && (GetKeyState(VK_CONTROL) & 0x8000);
    int alt = vk != VK_MENU && ((lp >> 29) & 1 || (GetKeyState(VK_MENU) & 0x8000));
    if (shift) put_code(0x2A);
    if (ctrl) put_code(0x1D);
    if (alt) put_code(0x38);
    if (ext) put_code(0xE0);
    put_code(scan);
    if (ext) put_code(0xE0);
    put_code((BYTE)(scan | 0x80));
    if (alt) put_code(0xB8);
    if (ctrl) put_code(0x9D);
    if (shift) put_code(0xAA);
    flush_keys();
}

/* typing text (the self-test and EXIT on close): letters, digits, space,
 * Enter and a few signs of the US layout */
static void type_text(const char *s)
{
    static const char row1[] = "1234567890-=", row2[] = "qwertyuiop[]",
                      row3[] = "asdfghjkl;'", row4[] = "zxcvbnm,./";
    for (; *s; s++) {
        char c = *s;
        BYTE sc = 0;
        if (c >= 'A' && c <= 'Z')
            c = (char)(c + 32);
        for (int i = 0; row1[i] && !sc; i++) if (row1[i] == c) sc = (BYTE)(2 + i);
        for (int i = 0; row2[i] && !sc; i++) if (row2[i] == c) sc = (BYTE)(0x10 + i);
        for (int i = 0; row3[i] && !sc; i++) if (row3[i] == c) sc = (BYTE)(0x1E + i);
        for (int i = 0; row4[i] && !sc; i++) if (row4[i] == c) sc = (BYTE)(0x2C + i);
        if (c == ' ') sc = 0x39;
        if (c == '\r') sc = 0x1C;
        if (!sc)
            continue;
        put_code(sc);
        put_code((BYTE)(sc | 0x80));
    }
    flush_keys();
}

/* ------------------------------------------------------------ screen */

static void fit_window(void)
{
    RECT r = { 0, 0, cols * cw, rows * ch };
    DWORD st = (DWORD)GetWindowLongA(main_wnd, GWL_STYLE);
    AdjustWindowRect(&r, st, FALSE);
    SetWindowPos(main_wnd, NULL, 0, 0, r.right - r.left, r.bottom - r.top,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

static void set_title(void)
{
    int full = have_screen && (scr[3] & 2);
    SetWindowTextA(main_wnd, full ? str(IDS_DOS_TITLE_FULL, "MS-DOS Prompt (full screen)") :
                                    str(IDS_DOS_TITLE, "MS-DOS Prompt"));
}

/* reads the screen; returns 1 if it changed */
static int poll_screen(void)
{
    if (!vm)
        return 0;
    BYTE old3 = scr[3];
    DWORD n = vm_screen(vm, scr, sizeof scr);
    if (!n) {                           /* the VM ended */
        vm = 0;
        return 0;
    }
    int first = !have_screen;
    have_screen = 1;
    if ((scr[3] & 1) && (scr[1] != cols || scr[2] != rows) && scr[1] && scr[2] &&
        scr[1] <= MAXCOLS && scr[2] <= MAXROWS) {
        cols = scr[1];
        rows = scr[2];
        fit_window();
    }
    if (first || (old3 & 2) != (scr[3] & 2))
        set_title();
    return first || (scr[3] & 4) || (old3 & 0x13) != (scr[3] & 0x13);
}

static void paint(HDC dc)
{
    HGDIOBJ of = SelectObject(dc, font);
    if (!have_screen || !(scr[3] & 1)) {
        RECT r;
        GetClientRect(main_wnd, &r);
        FillRect(dc, &r, GetStockObject(BLACK_BRUSH));
        SetTextColor(dc, vga[7]);
        SetBkColor(dc, vga[0]);
        const char *m = !vm ? str(IDS_DOS_ENDED, "The DOS session has ended.") :
                        (scr[3] & 0x10) ? str(IDS_DOS_NEEDS_FULL, "This program needs the full screen (Alt+Enter).") :
                        str(IDS_DOS_RUNS_FULL, "The DOS session runs full screen. Alt+Enter brings it back.");
        /* the window's font is the OEM one: the ANSI text in the OEM code page */
        char o[MAXCOLS];
        int n = lstrlenA(m);
        if (n > (int)sizeof o)
            n = (int)sizeof o;
        if (!CharToOemBuffA(m, o, (DWORD)n))
            memcpy(o, m, (unsigned)n);
        TextOutA(dc, cw, ch, o, n);
        SelectObject(dc, of);
        return;
    }
    const BYTE *cell = scr + 16;
    char run[MAXCOLS];
    for (int y = 0; y < rows; y++) {
        int x = 0;
        while (x < cols) {
            BYTE a = cell[(y * cols + x) * 2 + 1];
            int n = 0;
            while (x + n < cols && cell[(y * cols + x + n) * 2 + 1] == a) {
                BYTE c = cell[(y * cols + x + n) * 2];
                run[n++] = (char)(c ? c : ' ');
            }
            SetTextColor(dc, vga[a & 15]);
            SetBkColor(dc, vga[(a >> 4) & 7]);
            TextOutA(dc, x * cw, y * ch, run, n);
            x += n;
        }
    }
    /* the cursor: CRTC registers 0Ah/0Bh (start and end line, bit 5 off) */
    int cx = scr[4], cy = scr[5], cs = scr[6], ce = scr[7];
    if (blink_on && GetFocus() == main_wnd && !(cs & 0x20) && cx < cols && cy < rows) {
        cs &= 0x1F;
        ce &= 0x1F;
        int lines = 16;                 /* scan lines per character on the VGA */
        if (rows > 30)
            lines = 8;
        if (ce < cs || ce >= lines)
            ce = lines - 1;
        if (cs >= lines)
            cs = lines - 2;
        RECT r = { cx * cw, cy * ch + cs * ch / lines, cx * cw + cw, cy * ch + (ce + 1) * ch / lines };
        InvertRect(dc, &r);
    }
    SelectObject(dc, of);
}

/* ------------------------------------------------------------ self-test */

/* s anywhere on the screen, or (col0) at the start of a line */
static int screen_has(const char *s, int col0)
{
    if (!have_screen || !(scr[3] & 1))
        return 0;
    int n = lstrlenA(s);
    for (int y = 0; y < rows; y++)
        for (int x = 0; x + n <= cols && (!col0 || !x); x++) {
            int k = 0;
            while (k < n && scr[16 + (y * cols + x + k) * 2] == (BYTE)s[k])
                k++;
            if (k == n)
                return 1;
        }
    return 0;
}

static void test_step(void)
{
    static int step, ticks;
    ticks++;
    switch (step) {
    case 0:                             /* the shell's prompt */
        if (ticks == 1) {               /* the title: our string, any language */
            char want[128], got[128];
            if (LoadStringA(inst, IDS_DOS_TITLE, want, sizeof want) <= 0)
                test_fail(8, "no string resources");
            if (!GetWindowTextA(main_wnd, got, sizeof got) || lstrcmpA(want, got))
                test_fail(9, "the window title is not the resource string");
        }
        if (screen_has(":\\>", 0)) {
            type_text("echo dosprompt ok\r");
            step = 1, ticks = 0;
            e9("DOSPRMPT: the shell runs in the window\r\n");
        } else if (ticks > 300) {
            test_fail(1, "no shell prompt in the window");
        }
        break;
    case 1:
        if (screen_has("dosprompt ok", 1) && !pend_n) {   /* ECHO's output line */
            step = 2, ticks = 0;
            e9("DOSPRMPT: typed keys run a command\r\n");
            if (!vm_request_full(vm))
                test_fail(3, "W98RW_DosVmRequestFullScreen");
        } else if (ticks > 300) {
            test_fail(2, "typed command did not run");
        }
        break;
    case 2:                             /* USER32 puts it full screen */
        if (scr[3] & 2) {
            step = 3, ticks = 0;
            if (!vm_full(vm, FALSE))
                test_fail(5, "back into the window");
        } else if (ticks > 300) {
            test_fail(4, "Alt+Enter request did not go full screen");
        }
        break;
    case 3:
        if (!(scr[3] & 2) && GetForegroundWindow() == main_wnd) {
            e9("DOSPRMPT: full screen and back into the window\r\n");
            type_text("exit\r");
            step = 4, ticks = 0;
        } else if (ticks > 300) {
            test_fail(6, "the window did not get the screen back");
        }
        break;
    case 4:
        if (!vm) {
            e9("DOSPRMPT: PASS\r\n");
            step = 5;
        } else if (ticks > 300) {
            test_fail(7, "EXIT did not end the VM");
        }
        break;
    }
}

/* ------------------------------------------------------------ window */

static LRESULT CALLBACK wnd_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    D = (struct dw *)GetWindowLongA(h, GWL_USERDATA);
    if (!D)
        return DefWindowProcA(h, m, wp, lp);
    switch (m) {
    case WM_TIMER:
        if (wp == TIMER_POLL) {
            flush_keys();
            if (poll_screen())
                InvalidateRect(h, NULL, FALSE);
            if (!vm) {
                KillTimer(h, TIMER_POLL);
                if (!test_mode) {
                    DestroyWindow(h);
                    return 0;
                }
                InvalidateRect(h, NULL, FALSE);
            }
        } else if (wp == TIMER_BLINK) {
            blink_on = !blink_on;
            InvalidateRect(h, NULL, FALSE);
        } else if (wp == TIMER_TEST) {
            test_step();
            if (!vm && test_mode)
                DestroyWindow(h);
        }
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        paint(dc);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_SYSKEYDOWN:
        if (wp == VK_RETURN) {          /* Alt+Enter */
            if (vm)
                vm_request_full(vm);
            return 0;
        }
        if (wp == VK_F4 && (lp >> 29 & 1))
            break;                      /* Alt+F4 closes the window */
        if (wp == VK_SPACE)
            break;                      /* the system menu */
        send_key((UINT)wp, lp);
        return 0;
    case WM_KEYDOWN:
        if (wp == VK_RETURN && (lp >> 29 & 1)) {
            if (vm)
                vm_request_full(vm);
            return 0;
        }
        send_key((UINT)wp, lp);
        return 0;
    case WM_KEYUP:
    case WM_SYSKEYUP:
    case WM_CHAR:
    case WM_SYSCHAR:
        return 0;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_CLOSE:
        if (vm && !test_mode) {
            if (MessageBoxA(h, str(IDS_DOS_STILL_RUNNING, "The DOS session is still running. Type EXIT in it to end it?"),
                            str(IDS_DOS_TITLE, "MS-DOS Prompt"), MB_YESNO | MB_ICONQUESTION) == IDYES)
                type_text("\rexit\r");
            return 0;
        }
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        SetWindowLongA(h, GWL_USERDATA, 0);
        HeapFree(GetProcessHeap(), 0, D);
        D = NULL;
        if (--windows == 0 && standalone)
            PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}

/* the command line after our own name: "/T" and the program to run */
static __attribute__((unused)) const char *args_of(const char *c)
{
    if (*c == '"') {
        c++;
        while (*c && *c != '"')
            c++;
        if (*c)
            c++;
    } else {
        while (*c && *c != ' ' && *c != '\t')
            c++;
    }
    while (*c == ' ' || *c == '\t')
        c++;
    return c;
}

static int setup(void)
{
    static int done;
    if (done)
        return done > 0;
    done = -1;
    HMODULE k32 = GetModuleHandleA("KERNEL32.DLL");
    vm_create = (create_t)GetProcAddress(k32, "W98RW_DosVmCreate");
    vm_screen = (screen_t)GetProcAddress(k32, "W98RW_DosVmScreen");
    vm_keys = (keys_t)GetProcAddress(k32, "W98RW_DosVmKeys");
    vm_full = (full_t)GetProcAddress(k32, "W98RW_DosVmFullScreen");
    vm_request_full = (req_t)GetProcAddress(k32, "W98RW_DosVmRequestFullScreen");
    if (!vm_create || !vm_screen || !vm_keys || !vm_full || !vm_request_full)
        return 0;

    font = GetStockObject(OEM_FIXED_FONT);
    HDC dc = GetDC(NULL);
    HGDIOBJ of = SelectObject(dc, font);
    TEXTMETRICA tm;
    if (GetTextMetricsA(dc, &tm)) {
        cw = tm.tmAveCharWidth > 0 ? tm.tmAveCharWidth : 8;
        ch = tm.tmHeight > 0 ? tm.tmHeight : 16;
    }
    SelectObject(dc, of);
    ReleaseDC(NULL, dc);

    WNDCLASSA wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
    wc.hIcon = LoadIconA(NULL, (LPCSTR)IDI_APPLICATION);
    wc.lpszClassName = "W98RW_DosPrompt";
    if (!RegisterClassA(&wc))
        return 0;
    done = 1;
    return 1;
}

/* Opens a DOS window running cmd ("program arguments"; NULL or empty:
 * COMSPEC) in this program, driven by its message loop. Returns the
 * window, or NULL (no win98rw, no VM). Exported by DOSPRMPT.DLL, so the
 * desktop shell can open DOS windows without a process of their own. */
__declspec(dllexport) HWND WINAPI DosPromptOpen(LPCSTR cmd)
{
    if (!setup())
        return NULL;
    static char prog[128];
    const char *a = cmd ? cmd : "", *pargs = NULL;
    while (*a == ' ')
        a++;
    prog[0] = 0;
    if (*a) {
        int i = 0;
        while (*a && *a != ' ' && i < (int)sizeof prog - 1)
            prog[i++] = *a++;
        prog[i] = 0;
        while (*a == ' ')
            a++;
        pargs = *a ? a : NULL;
    }
    struct dw *d = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *d);
    if (!d)
        return NULL;
    d->f_cols = 80;
    d->f_rows = 25;
    d->f_blink_on = 1;
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT r = { 0, 0, d->f_cols * cw, d->f_rows * ch };
    AdjustWindowRect(&r, style, FALSE);
    HWND h = CreateWindowExA(0, "W98RW_DosPrompt", str(IDS_DOS_TITLE, "MS-DOS Prompt"), style,
                             CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top,
                             NULL, NULL, inst, NULL);
    if (!h) {
        HeapFree(GetProcessHeap(), 0, d);
        return NULL;
    }
    d->f_wnd = h;
    d->f_vm = vm_create(prog[0] ? prog : NULL, pargs);
    if (!d->f_vm) {
        DestroyWindow(h);
        HeapFree(GetProcessHeap(), 0, d);
        return NULL;
    }
    SetWindowLongA(h, GWL_USERDATA, (LONG)d);
    windows++;
    ShowWindow(h, SW_SHOW);
    UpdateWindow(h);
    SetFocus(h);
    SetTimer(h, TIMER_POLL, 55, NULL);
    SetTimer(h, TIMER_BLINK, 275, NULL);
    if (test_mode)
        SetTimer(h, TIMER_TEST, 55, NULL);
    return h;
}

#ifdef DOSPRMPT_DLL
BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r)
{
    if (why == DLL_PROCESS_ATTACH)
        inst = h;
    return TRUE;
}
#else
void __stdcall start(void)
{
    inst = GetModuleHandleA(NULL);
    standalone = 1;
    const char *a = args_of(GetCommandLineA());
    if ((a[0] == '/' || a[0] == '-') && (a[1] == 'T' || a[1] == 't') && (a[2] == ' ' || !a[2])) {
        test_mode = 1;
        a += 2;
    }
    if (!DosPromptOpen(a)) {
        if (test_mode)
            test_fail(10, "DosPromptOpen");
        MessageBoxA(NULL, setup() ? str(IDS_DOS_CANNOT_START, "Could not start a DOS session.") :
                                    str(IDS_DOS_NEEDS_W98RW, "MS-DOS Prompt needs win98rw."),
                    str(IDS_DOS_TITLE, "MS-DOS Prompt"), MB_OK | MB_ICONSTOP);
        ExitProcess(1);
    }
    MSG m;
    while (GetMessageA(&m, NULL, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
    ExitProcess(0);
}
#endif
