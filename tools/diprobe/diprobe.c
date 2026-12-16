/* DIPROBE.EXE - the start of a display driver's DirectDraw HAL as
 * DDRAW.DLL performs it, from Win32 on the active screen, on Windows 98
 * and win98rw: QUERYESCSUPPORT(DCICOMMAND), DCICOMMAND DDVERSIONINFO and
 * DDGET32BITDRIVERNAME through ExtEscape on a DISPLAY DC, then
 * LoadLibrary of the named 32-bit HAL DLL and a call of its entry with
 * the context the driver returned (docs/cleanroom/win16-display.md,
 * "DriverInit on the active screen"). /2 repeats the sequence. The log
 * goes to C:\DIPROBE.LOG (appended) and the emulator debug console.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <stddef.h>

#define DCICOMMAND 3075
#define DDGET32BITDRIVERNAME 11
#define DDVERSIONINFO 13

static HANDLE log_file;
static char line[400];

void *memset(void *d, int c, size_t n)
{
    char *p = d;
    while (n--)
        *p++ = (char)c;
    return d;
}

static void note(const char *s)
{
    if (log_file) {
        DWORD n;
        WriteFile(log_file, s, (DWORD)lstrlenA(s), &n, NULL);
        WriteFile(log_file, "\r\n", 2, &n, NULL);
        FlushFileBuffers(log_file);
    }
    for (; *s; s++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*s));
    __asm__ volatile("outb %0, $0xe9" :: "a"((char)'\n'));
}

struct dcicmd { DWORD command, param1, param2, version, reserved; };
struct drvdata { char name[260]; char entry[64]; DWORD context; };

static void run(int pass)
{
    HDC dc = CreateDCA("DISPLAY", NULL, NULL, NULL);
    wsprintfA(line, "DIPROBE: pass %d, DISPLAY DC %lx, %d bpp", pass, (DWORD)dc,
              dc ? GetDeviceCaps(dc, BITSPIXEL) * GetDeviceCaps(dc, PLANES) : 0);
    note(line);
    if (!dc)
        return;
    int q = DCICOMMAND;
    int r = ExtEscape(dc, QUERYESCSUPPORT, sizeof q, (LPCSTR)&q, 0, NULL);
    wsprintfA(line, "DIPROBE: QUERYESCSUPPORT(DCICOMMAND) %d", r);
    note(line);
    struct dcicmd c;
    DWORD ver[3];
    memset(&c, 0, sizeof c);
    memset(ver, 0, sizeof ver);
    c.command = DDVERSIONINFO;
    c.param1 = 0x0700;
    c.version = 0x200;
    r = ExtEscape(dc, DCICOMMAND, sizeof c, (LPCSTR)&c, sizeof ver, (LPSTR)ver);
    wsprintfA(line, "DIPROBE: DDVERSIONINFO %d, HAL version %lx", r, ver[0]);
    note(line);
    static struct drvdata d;
    memset(&d, 0, sizeof d);
    c.command = DDGET32BITDRIVERNAME;
    c.param1 = 0;
    r = ExtEscape(dc, DCICOMMAND, sizeof c, (LPCSTR)&c, sizeof d, (LPSTR)&d);
    d.name[259] = d.entry[63] = 0;
    wsprintfA(line, "DIPROBE: DDGET32BITDRIVERNAME %d, %s, %s, context %lx", r, d.name, d.entry, d.context);
    note(line);
    if (r > 0 && d.name[0]) {
        HMODULE m = LoadLibraryA(d.name);
        if (!m) {
            char path[300];
            UINT n = GetSystemDirectoryA(path, 260);
            if (n && n < 260) {
                path[n++] = '\\';
                lstrcpynA(path + n, d.name, sizeof path - n);
                m = LoadLibraryA(path);
            }
        }
        typedef DWORD (WINAPI *init_fn)(DWORD);
        init_fn fn = m ? (init_fn)GetProcAddress(m, d.entry) : NULL;
        wsprintfA(line, "DIPROBE: HAL module %lx, entry %lx, error %lu", (DWORD)m, (DWORD)fn,
                  fn ? 0 : GetLastError());
        note(line);
        if (fn) {
            DWORD v = fn(d.context);
            wsprintfA(line, "DIPROBE: DriverInit(%lx) returned %lx", d.context, v);
            note(line);
        }
    }
    DeleteDC(dc);
}

void WINAPI start(void)
{
    const char *cl = GetCommandLineA();
    int twice = 0;
    for (const char *p = cl; *p; p++)
        if (p[0] == '/' && p[1] == '2')
            twice = 1;
    log_file = CreateFileA("C:\\DIPROBE.LOG", GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    if (log_file != INVALID_HANDLE_VALUE)
        SetFilePointer(log_file, 0, NULL, FILE_END);
    else
        log_file = NULL;
    OSVERSIONINFOA vi;
    memset(&vi, 0, sizeof vi);
    vi.dwOSVersionInfoSize = sizeof vi;
    GetVersionExA(&vi);
    wsprintfA(line, "DIPROBE: Windows %lu.%lu.%lu", vi.dwMajorVersion, vi.dwMinorVersion, vi.dwBuildNumber & 0xFFFF);
    note(line);
    run(1);
    if (twice)
        run(2);
    note("DIPROBE: END");
    if (log_file)
        CloseHandle(log_file);
    ExitProcess(0);
}
