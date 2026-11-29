/* W32PROBE.EXE - baseline probe for Windows 9x and, later, for win98rw.
 *
 * Put it in the StartUp folder. Debug console output is enabled by /D or by
 * an existing C:\PROBE.DBG file (QEMU only, never on real hardware). It waits until the shell settles, then
 * writes C:\PROBE.TXT and mirrors it to the QEMU debug console (port 0E9h):
 *   - milliseconds since boot (GetTickCount) when the probe started,
 *   - physical and virtual memory from GlobalMemoryStatus,
 *   - running processes and the modules of each (Toolhelp32).
 * Imports only KERNEL32 and USER32 so it runs on a bare Windows 95/98.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include <tlhelp32.h>

static HANDLE out;
static int debugcon;

static void emit(const char *s)
{
    DWORD n;
    WriteFile(out, s, lstrlenA(s), &n, NULL);
    if (debugcon)
        for (; *s; s++)
            __asm__ volatile ("outb %0, $0xe9" :: "a"(*s));
}

static int has_arg(const char *cmd, char c)
{
    for (; *cmd; cmd++)
        if (cmd[0] == '/' && (cmd[1] | 0x20) == c)
            return 1;
    return 0;
}

typedef HANDLE (WINAPI *snap_t)(DWORD, DWORD);
typedef BOOL (WINAPI *p32_t)(HANDLE, LPPROCESSENTRY32);
typedef BOOL (WINAPI *m32_t)(HANDLE, LPMODULEENTRY32);

void __stdcall start(void)
{
    char buf[512];
    const char *cmd = GetCommandLineA();
    DWORD t0 = GetTickCount();
    MEMORYSTATUS ms;
    HMODULE k32 = GetModuleHandleA("KERNEL32.DLL");
    snap_t snap = (snap_t)GetProcAddress(k32, "CreateToolhelp32Snapshot");
    p32_t pfirst = (p32_t)GetProcAddress(k32, "Process32First");
    p32_t pnext = (p32_t)GetProcAddress(k32, "Process32Next");
    m32_t mfirst = (m32_t)GetProcAddress(k32, "Module32First");
    m32_t mnext = (m32_t)GetProcAddress(k32, "Module32Next");

    debugcon = has_arg(cmd, 'd') ||
               GetFileAttributesA("C:\\PROBE.DBG") != 0xFFFFFFFF;
    Sleep(10000);   /* let Explorer and other StartUp items finish loading */

    out = CreateFileA("C:\\PROBE.TXT", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                      FILE_ATTRIBUTE_NORMAL, NULL);
    ms.dwLength = sizeof ms;
    GlobalMemoryStatus(&ms);
    wsprintfA(buf, "PROBE start_ms=%lu now_ms=%lu\r\n"
                   "MEM load=%lu total_phys_kb=%lu avail_phys_kb=%lu "
                   "total_virt_kb=%lu avail_virt_kb=%lu total_page_kb=%lu avail_page_kb=%lu\r\n",
              t0, GetTickCount(), ms.dwMemoryLoad,
              ms.dwTotalPhys >> 10, ms.dwAvailPhys >> 10,
              ms.dwTotalVirtual >> 10, ms.dwAvailVirtual >> 10,
              ms.dwTotalPageFile >> 10, ms.dwAvailPageFile >> 10);
    emit(buf);

    if (snap && pfirst && pnext) {
        HANDLE h = snap(TH32CS_SNAPPROCESS, 0);
        PROCESSENTRY32 pe;
        pe.dwSize = sizeof pe;
        if (h != INVALID_HANDLE_VALUE && pfirst(h, &pe)) {
            do {
                wsprintfA(buf, "PROC pid=%08lx threads=%lu %s\r\n",
                          pe.th32ProcessID, pe.cntThreads, pe.szExeFile);
                emit(buf);
                if (mfirst && mnext) {
                    HANDLE hm = snap(TH32CS_SNAPMODULE, pe.th32ProcessID);
                    MODULEENTRY32 me;
                    me.dwSize = sizeof me;
                    if (hm != INVALID_HANDLE_VALUE && mfirst(hm, &me)) {
                        do {
                            wsprintfA(buf, "MOD pid=%08lx size=%lu %s\r\n",
                                      pe.th32ProcessID, me.modBaseSize, me.szExePath);
                            emit(buf);
                        } while (mnext(hm, &me));
                    }
                    if (hm != INVALID_HANDLE_VALUE)
                        CloseHandle(hm);
                }
            } while (pnext(h, &pe));
        }
        if (h != INVALID_HANDLE_VALUE)
            CloseHandle(h);
    }
    emit("PROBE done\r\n");
    CloseHandle(out);
    ExitProcess(0);
}
