/* DLLPRBA.DLL - the DLL that DLLPROB.EXE copies under many names
 * (dllprobe.c). The probe writes a letter over the mark of each copy, and
 * Who() tells which copy it is. With -DUSER it is DLLPRBB.DLL, which also
 * imports Who from DLLPRBC.DLL (a copy of DLLPRBA.DLL). DllMain adds a
 * line to the case's output.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>

__declspec(dllexport) volatile char mark[8] = "MARK=?\0";

__declspec(dllexport) int WINAPI Who(void) { return mark[5]; }

/* names that programs import from system DLLs */
__declspec(dllexport) DWORD WINAPI VerLanguageNameA(DWORD a, LPSTR b, DWORD c)
{
    (void)a; (void)b; (void)c;
    return mark[5];
}
__declspec(dllexport) int WINAPI DirectDrawCreate(void *a, void *b, void *c)
{
    (void)a; (void)b; (void)c;
    return mark[5];
}

#ifdef USER
__declspec(dllimport) int WINAPI WhoC(void);
__declspec(dllexport) int WINAPI Uses(void) { return WhoC(); }
#else
__declspec(dllexport) int WINAPI WhoC(void) { return mark[5]; }
#endif

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID reserved)
{
    if (why == DLL_PROCESS_ATTACH || why == DLL_PROCESS_DETACH) {
        char b[80];
        DWORD n;
        HANDLE f = CreateFileA("C:\\DLLPRB\\OUT.TXT", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                               OPEN_ALWAYS, 0, NULL);
        (void)h;
        if (f != INVALID_HANDLE_VALUE) {
            wsprintfA(b, "   %c %s %s\r\n", mark[5], why ? "attach" : "detach", reserved ? "static" : "dynamic");
            SetFilePointer(f, 0, NULL, FILE_END);
            WriteFile(f, b, (DWORD)lstrlenA(b), &n, NULL);
            CloseHandle(f);
        }
    }
    return TRUE;
}
