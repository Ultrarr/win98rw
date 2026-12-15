/* CONTEST.EXE - the Win32 console of win98rw's KERNEL32.DLL: output to the
 * text screen (attributes, cursor, wrap and scroll), reading it back,
 * rectangles, scrolling, a second screen buffer, the W functions, input
 * records, a cooked line with echo, raw input, Ctrl+C handlers, 80x50.
 * Built with -nostdlib so it imports only KERNEL32. Prints
 * "CONTEST: PASS"; the exit code is the number of the failed check.
 * With /T the output also goes to the QEMU debug console (port E9h).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>

static int testmode;
static HANDLE out, in;

static int len(const char *s) { int n = 0; while (s[n]) n++; return n; }

static void dbgout(const char *s)
{
    if (testmode)
        for (; *s; s++)
            __asm__ volatile("outb %0, $0xe9" :: "a"(*s));
}

static void say(const char *s)
{
    DWORD w;
    WriteFile(out, s, (DWORD)len(s), &w, NULL);
    dbgout(s);
}

static void fail(int n, const char *what)
{
    char b[8] = { 'F', 'A', 'I', 'L', ' ', (char)('0' + n / 10), (char)('0' + n % 10), 0 };
    say("CONTEST: ");
    say(b);
    say(": ");
    say(what);
    say("\r\n");
    ExitProcess((UINT)n);
}

static int same(const char *a, const char *b, int n)
{
    for (int i = 0; i < n; i++)
        if (a[i] != b[i])
            return 0;
    return 1;
}

/* low memory through a pointer GCC does not see as a constant */
static volatile void *low(DWORD a) { __asm__("" : "+r"(a)); return (volatile void *)a; }

/* a CRT controller register (the BIOS data area, in page 0, is shut to
 * Win32 programs as on Windows 98) */
static BYTE crtc(BYTE reg)
{
    WORD port = 0x3D4;
    __asm__ volatile("outb %b0, %w1; incw %w1; inb %w1, %b0" : "+a"(reg), "+d"(port));
    return reg;
}

static COORD xy(int x, int y) { COORD c = { (SHORT)x, (SHORT)y }; return c; }

static INPUT_RECORD key(char c, WORD vk, WORD scan, DWORD state)
{
    INPUT_RECORD ir;
    for (unsigned i = 0; i < sizeof ir; i++)
        ((volatile char *)&ir)[i] = 0;
    ir.EventType = KEY_EVENT;
    ir.Event.KeyEvent.bKeyDown = TRUE;
    ir.Event.KeyEvent.wRepeatCount = 1;
    ir.Event.KeyEvent.wVirtualKeyCode = vk;
    ir.Event.KeyEvent.wVirtualScanCode = scan;
    ir.Event.KeyEvent.uChar.AsciiChar = c;
    ir.Event.KeyEvent.dwControlKeyState = state;
    return ir;
}

static void type(const char *s)
{
    for (; *s; s++) {
        INPUT_RECORD r[2];
        WORD vk = *s == '\r' ? VK_RETURN : *s == '\b' ? VK_BACK : (WORD)(*s & ~0x20);
        r[0] = key(*s, vk, 0, 0);
        r[1] = r[0];
        r[1].Event.KeyEvent.bKeyDown = FALSE;
        DWORD n;
        if (!WriteConsoleInputA(in, r, 2, &n) || n != 2)
            fail(40, "WriteConsoleInput");
    }
}

static int ctrl_c_seen;
static BOOL WINAPI on_ctrl(DWORD ev)
{
    if (ev == CTRL_C_EVENT)
        ctrl_c_seen++;
    return TRUE;
}

void __stdcall start(void)
{
    out = GetStdHandle(STD_OUTPUT_HANDLE);
    in = GetStdHandle(STD_INPUT_HANDLE);
    const char *cmd = GetCommandLineA();
    for (const char *p = cmd; *p; p++)
        if (p[0] == '/' && (p[1] | 0x20) == 't')
            testmode = 1;
    say("CONTEST: Win32 console\r\n");

    DWORD m;
    if (GetFileType(out) != FILE_TYPE_CHAR || !GetConsoleMode(out, &m) || !GetConsoleMode(in, &m) ||
        !(m & ENABLE_LINE_INPUT))
        fail(1, "standard handles are not the console");
    CONSOLE_SCREEN_BUFFER_INFO si;
    if (!GetConsoleScreenBufferInfo(out, &si) || si.dwSize.X != 80 || si.dwSize.Y < 25)
        fail(2, "GetConsoleScreenBufferInfo");
    int rows = si.dwSize.Y;
    WORD attr0 = si.wAttributes;

    /* text with an attribute, on the screen itself */
    SetConsoleTextAttribute(out, 0x1E);
    SetConsoleCursorPosition(out, xy(0, 5));
    DWORD n;
    WriteConsoleA(out, "HELLO", 5, &n, NULL);
    char rb[16];
    WORD ab[16];
    if (!ReadConsoleOutputCharacterA(out, rb, 5, xy(0, 5), &n) || n != 5 || !same(rb, "HELLO", 5))
        fail(3, "ReadConsoleOutputCharacter");
    if (!ReadConsoleOutputAttribute(out, ab, 5, xy(0, 5), &n) || ab[0] != 0x1E || ab[4] != 0x1E)
        fail(4, "ReadConsoleOutputAttribute");
    GetConsoleScreenBufferInfo(out, &si);
    if (si.dwCursorPosition.X != 5 || si.dwCursorPosition.Y != 5)
        fail(5, "cursor after WriteConsole");
    volatile WORD *vid = low(0xB8000);
    if (vid[5 * 80] != (0x1E00 | 'H') || vid[5 * 80 + 4] != (0x1E00 | 'O'))
        fail(6, "text is not in video memory");
    /* the CRT controller's cursor */
    BYTE hi = crtc(0x0E), lo = crtc(0x0F);
    if (((hi << 8) | lo) != 5 * 80 + 5)
        fail(7, "hardware cursor not moved");

    /* fills, runs across lines, rectangles */
    FillConsoleOutputCharacterA(out, '#', 85, xy(78, 6), &n);
    FillConsoleOutputAttribute(out, 0x4F, 85, xy(78, 6), &n);
    if (n != 85 || vid[6 * 80 + 78] != (0x4F00 | '#') || vid[8 * 80 + 2] != (0x4F00 | '#') ||
        (vid[8 * 80 + 3] & 0xFF) == '#')
        fail(8, "FillConsoleOutput");
    CHAR_INFO ci[6], co[6];
    for (int i = 0; i < 6; i++) {
        ci[i].Char.AsciiChar = (CHAR)('a' + i);
        ci[i].Attributes = (WORD)(0x20 + i);
    }
    SMALL_RECT rg = { 10, 10, 12, 11 };
    if (!WriteConsoleOutputA(out, ci, xy(3, 2), xy(0, 0), &rg) || rg.Right != 12 || rg.Bottom != 11)
        fail(9, "WriteConsoleOutput");
    if (vid[10 * 80 + 10] != (0x2000 | 'a') || vid[11 * 80 + 12] != (0x2500 | 'f'))
        fail(10, "WriteConsoleOutput cells");
    SMALL_RECT rr = { 10, 10, 12, 11 };
    if (!ReadConsoleOutputA(out, co, xy(3, 2), xy(0, 0), &rr) || co[4].Char.AsciiChar != 'e' ||
        co[4].Attributes != 0x24)
        fail(11, "ReadConsoleOutput");

    /* scroll the rectangle up by one row, fill with '.' */
    CHAR_INFO fill;
    fill.Char.AsciiChar = '.';
    fill.Attributes = 0x07;
    SMALL_RECT sr = { 10, 10, 12, 11 };
    if (!ScrollConsoleScreenBufferA(out, &sr, NULL, xy(10, 9), &fill))
        fail(12, "ScrollConsoleScreenBuffer");
    if (vid[9 * 80 + 10] != (0x2000 | 'a') || vid[10 * 80 + 12] != (0x2500 | 'f') ||
        vid[11 * 80 + 11] != (0x0700 | '.'))
        fail(13, "ScrollConsoleScreenBuffer cells");

    /* wrap at the end of a line and scroll at the bottom */
    SetConsoleTextAttribute(out, 0x07);
    WriteConsoleOutputCharacterA(out, "TOPLINE", 7, xy(0, 1), &n);
    SetConsoleCursorPosition(out, xy(78, rows - 1));
    WriteConsoleA(out, "ABCD", 4, &n, NULL);
    GetConsoleScreenBufferInfo(out, &si);
    if (si.dwCursorPosition.X != 2 || si.dwCursorPosition.Y != rows - 1)
        fail(14, "cursor after wrap");
    ReadConsoleOutputCharacterA(out, rb, 2, xy(78, rows - 2), &n);
    if (!same(rb, "AB", 2) || (vid[(rows - 1) * 80] & 0xFF) != 'C' || (vid[0] & 0xFF) != 'T')
        fail(15, "scroll at the bottom");
    WriteConsoleA(out, "\r\n", 2, &n, NULL);

    /* W functions through the OEM code page */
    UINT cp = GetConsoleOutputCP();
    if (cp != 437 && cp != 866)
        fail(16, "GetConsoleOutputCP");
    WCHAR wz[3] = { 0x0416, 0x2591, 'w' };     /* Cyrillic Zhe, light shade */
    WriteConsoleOutputCharacterW(out, wz, 3, xy(20, 3), &n);
    if ((vid[3 * 80 + 20] & 0xFF) != (cp == 866 ? 0x86 : '?') || (vid[3 * 80 + 21] & 0xFF) != 0xB0 ||
        (vid[3 * 80 + 22] & 0xFF) != 'w')
        fail(17, "WriteConsoleOutputCharacterW");
    WCHAR wr[3];
    ReadConsoleOutputCharacterW(out, wr, 3, xy(20, 3), &n);
    if (wr[1] != 0x2591 || wr[2] != 'w' || (cp == 866 && wr[0] != 0x0416))
        fail(18, "ReadConsoleOutputCharacterW");

    /* input records: write, count, peek, read, flush */
    FlushConsoleInputBuffer(in);
    INPUT_RECORD ir[4];
    ir[0] = key('q', 'Q', 0x10, 0);
    ir[1] = ir[0];
    ir[1].Event.KeyEvent.bKeyDown = FALSE;
    WriteConsoleInputA(in, ir, 2, &n);
    DWORD cnt;
    if (!GetNumberOfConsoleInputEvents(in, &cnt) || cnt != 2)
        fail(19, "GetNumberOfConsoleInputEvents");
    INPUT_RECORD got[4];
    if (!PeekConsoleInputA(in, got, 4, &n) || n != 2 || got[0].Event.KeyEvent.uChar.AsciiChar != 'q')
        fail(20, "PeekConsoleInput");
    if (!ReadConsoleInputA(in, got, 1, &n) || n != 1 || !got[0].Event.KeyEvent.bKeyDown ||
        got[0].Event.KeyEvent.wVirtualKeyCode != 'Q')
        fail(21, "ReadConsoleInput");
    GetNumberOfConsoleInputEvents(in, &cnt);
    if (cnt != 1)
        fail(22, "ReadConsoleInput did not remove");
    FlushConsoleInputBuffer(in);
    GetNumberOfConsoleInputEvents(in, &cnt);
    if (cnt != 0)
        fail(23, "FlushConsoleInputBuffer");

    /* a cooked line with backspace and echo */
    SetConsoleCursorPosition(out, xy(0, 14));
    FillConsoleOutputCharacterA(out, ' ', 80, xy(0, 14), &n);
    type("dirx\b\r");
    char line[32];
    if (!ReadConsoleA(in, line, sizeof line, &n, NULL) || n != 5 || !same(line, "dir\r\n", 5))
        fail(24, "ReadConsole line");
    ReadConsoleOutputCharacterA(out, rb, 4, xy(0, 14), &n);
    if (!same(rb, "dir ", 4))
        fail(25, "echo of the line");
    GetConsoleScreenBufferInfo(out, &si);
    if (si.dwCursorPosition.X != 0 || si.dwCursorPosition.Y != 15)
        fail(26, "cursor after the line");
    type("abcdef\r");                           /* a line read in parts */
    if (!ReadFile(in, line, 4, &n, NULL) || n != 4 || !same(line, "abcd", 4) ||
        !ReadFile(in, line, 10, &n, NULL) || n != 4 || !same(line, "ef\r\n", 4))
        fail(27, "ReadFile on the console in parts");
    WCHAR wl[8];
    type("hi\r");
    if (!ReadConsoleW(in, wl, 8, &n, NULL) || n != 4 || wl[0] != 'h' || wl[2] != '\r')
        fail(28, "ReadConsoleW");

    /* raw input: no echo, no line */
    if (!SetConsoleMode(in, 0))
        fail(29, "SetConsoleMode raw");
    type("xy");
    if (!ReadConsoleA(in, line, 1, &n, NULL) || n != 1 || line[0] != 'x' ||
        !ReadConsoleA(in, line, 8, &n, NULL) || n != 1 || line[0] != 'y')
        fail(30, "raw ReadConsole");
    if (SetConsoleMode(in, ENABLE_ECHO_INPUT))
        fail(31, "echo without line input accepted");
    SetConsoleMode(in, ENABLE_PROCESSED_INPUT | ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT);

    /* Ctrl+C goes to the handler, not into the line */
    if (!SetConsoleCtrlHandler(on_ctrl, TRUE))
        fail(32, "SetConsoleCtrlHandler");
    ir[0] = key(3, 'C', 0x2E, LEFT_CTRL_PRESSED);
    WriteConsoleInputA(in, ir, 1, &n);
    type("z\r");
    if (!ReadConsoleA(in, line, sizeof line, &n, NULL) || n != 3 || line[0] != 'z' || ctrl_c_seen != 1)
        fail(33, "Ctrl+C handler");
    GenerateConsoleCtrlEvent(CTRL_C_EVENT, 0);
    if (ctrl_c_seen != 2)
        fail(34, "GenerateConsoleCtrlEvent");
    SetConsoleCtrlHandler(on_ctrl, FALSE);

    /* a second screen buffer: off screen, then on screen, then back */
    WORD keep = vid[5 * 80];
    HANDLE sb = CreateConsoleScreenBuffer(GENERIC_READ | GENERIC_WRITE, 0, NULL, CONSOLE_TEXTMODE_BUFFER, NULL);
    if (sb == INVALID_HANDLE_VALUE)
        fail(35, "CreateConsoleScreenBuffer");
    SetConsoleCursorPosition(sb, xy(0, 5));
    WriteConsoleA(sb, "OTHER", 5, &n, NULL);
    if (vid[5 * 80] != keep)
        fail(36, "inactive buffer wrote to the screen");
    if (!SetConsoleActiveScreenBuffer(sb) || (vid[5 * 80] & 0xFF) != 'O')
        fail(37, "SetConsoleActiveScreenBuffer");
    if (!SetConsoleActiveScreenBuffer(out) || vid[5 * 80] != keep)
        fail(38, "screen not restored");
    CloseHandle(sb);

    /* title, 80x50 and back */
    char t[32];
    SetConsoleTitleA("contest");
    if (GetConsoleTitleA(t, sizeof t) != 7 || !same(t, "contest", 7))
        fail(39, "console title");
    if (!SetConsoleScreenBufferSize(out, xy(80, 50)))
        fail(41, "SetConsoleScreenBufferSize 80x50");
    GetConsoleScreenBufferInfo(out, &si);
    if (si.dwSize.Y != 50 || (crtc(0x09) & 0x1F) != 7 || vid[5 * 80] != keep)
        fail(42, "80x50 screen");
    if (!SetConsoleScreenBufferSize(out, xy(80, 25)) || (crtc(0x09) & 0x1F) != 15)
        fail(43, "back to 80x25");

    /* keys from the BIOS keyboard (INT 16h AH=05h puts them there) */
    static const WORD keys[] = { 0x186F, 0x256B, 0x1C0D, 0x4800 };  /* o k Enter Up */
    for (int i = 0; i < 4; i++) {
        DWORD ax = 0x0500;
        __asm__ volatile("int $0x16" : "+a"(ax) : "c"((DWORD)keys[i]) : "memory", "cc");
    }
    if (!ReadConsoleA(in, line, sizeof line, &n, NULL) || n != 4 || !same(line, "ok\r\n", 4))
        fail(44, "line from the BIOS keyboard");
    if (!ReadConsoleInputA(in, got, 1, &n) || got[0].Event.KeyEvent.bKeyDown)
        fail(45, "no key-up after Enter");     /* the line took Enter's key-down only */
    if (!ReadConsoleInputA(in, got, 1, &n) || got[0].Event.KeyEvent.wVirtualKeyCode != VK_UP ||
        got[0].Event.KeyEvent.wVirtualScanCode != 0x48 || got[0].Event.KeyEvent.uChar.AsciiChar)
        fail(46, "cursor key from the BIOS keyboard");
    FlushConsoleInputBuffer(in);

    /* a DOS VM from Win32 (the MS-DOS Prompt): a shell, typed into */
    typedef DWORD (WINAPI *create_t)(LPCSTR, LPCSTR);
    typedef DWORD (WINAPI *screen_t)(DWORD, LPVOID, DWORD);
    typedef DWORD (WINAPI *keys_t)(DWORD, const BYTE *, DWORD);
    HMODULE k32 = GetModuleHandleA("KERNEL32.DLL");
    create_t vm_create = (create_t)GetProcAddress(k32, "W98RW_DosVmCreate");
    screen_t vm_screen = (screen_t)GetProcAddress(k32, "W98RW_DosVmScreen");
    keys_t vm_keys = (keys_t)GetProcAddress(k32, "W98RW_DosVmKeys");
    if (!vm_create || !vm_screen || !vm_keys)
        fail(47, "W98RW_DosVm* exports");
    DWORD vm = vm_create(NULL, NULL);
    if (!vm)
        fail(48, "W98RW_DosVmCreate");
    static BYTE scr[16 + 80 * 50 * 2];
    static const BYTE typed[] = {   /* echo dosok, Enter, exit, Enter */
        0x12, 0x92, 0x2E, 0xAE, 0x23, 0xA3, 0x18, 0x98, 0x39, 0xB9, 0x20, 0xA0, 0x18, 0x98,
        0x1F, 0x9F, 0x18, 0x98, 0x25, 0xA5, 0x1C, 0x9C,
        0x12, 0x92, 0x2D, 0xAD, 0x17, 0x97, 0x14, 0x94, 0x1C, 0x9C,
    };
    int found = 0, gone = 0;
    DWORD sent = 0, t0 = GetTickCount();
    while (GetTickCount() - t0 < 20000 && !gone) {
        if (sent < sizeof typed && (found || sent < 22))
            sent += vm_keys(vm, typed + sent, (sent < 22 ? 22 : sizeof typed) - sent);
        DWORD k = vm_screen(vm, scr, sizeof scr);
        if (!k) {
            gone = 1;
            break;
        }
        for (int row = 0; row < scr[2] && !found; row++) {
            const BYTE *c = scr + 16 + row * scr[1] * 2;
            if (c[0] == 'd' && c[2] == 'o' && c[4] == 's' && c[6] == 'o' && c[8] == 'k')
                found = 1;
        }
        Sleep(20);
    }
    if (!found) {
        char row[84];
        DWORD k = vm_screen(vm, scr, sizeof scr);
        for (int y = 0; k && y < scr[2]; y++) {
            int x = 0;
            for (; x < scr[1] && x < 80; x++) {
                BYTE c = scr[16 + (y * scr[1] + x) * 2];
                row[x] = c >= ' ' && c < 0x7F ? (char)c : '.';
            }
            row[x] = '\n';
            row[x + 1] = 0;
            dbgout(row);
        }
        char sb[16] = "sent ";
        sb[5] = (char)('0' + sent / 10); sb[6] = (char)('0' + sent % 10); sb[7] = '\n'; sb[8] = 0;
        dbgout(sb);
        fail(49, "typed command in the DOS VM did not run");
    }
    if (!gone)
        fail(50, "EXIT did not end the DOS VM");

    SetConsoleTextAttribute(out, attr0);
    SetConsoleCursorPosition(out, xy(0, 24));
    say("CONTEST: PASS\r\n");
    ExitProcess(0);
}
