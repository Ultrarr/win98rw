/* late.c - linked into the Wine test programs that scripts/winetest.sh
 * builds from Wine's tree: looks up, on its first call, a function the
 * program would otherwise import although Windows 98 lacks it
 * (tests/wine/late.lst, the thunks come from tools/winelate.py). A
 * function the system does not have fails as an unsupported call does.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>

struct late {
    const char *dll, *name;
    void **imp;         /* the pointer the program calls through */
    void *fail;         /* returns 0 with ERROR_CALL_NOT_IMPLEMENTED */
};
extern struct late late_table[];

void *__cdecl late_resolve(int i);
void *__cdecl late_resolve(int i)
{
    struct late *l = &late_table[i];
    DWORD err = GetLastError();
    HMODULE m = GetModuleHandleA(l->dll);
    if (!m)
        m = LoadLibraryA(l->dll);
    void *f = m ? (void *)GetProcAddress(m, l->name) : NULL;
    *l->imp = f ? f : l->fail;
    SetLastError(err);
    return *l->imp;
}

/* stdin, stdout and stderr in Wine's msvcrt headers come from __iob_func(),
 * which Windows 98's MSVCRT.DLL does not have: it has the _iob array */
static void *__cdecl iob_func(void)
{
    static void *iob;
    if (!iob) {
        HMODULE m = GetModuleHandleA("msvcrt.dll");
        void *(__cdecl *f)(void) = (void *)GetProcAddress(m, "__iob_func");
        iob = f ? f() : (void *)GetProcAddress(m, "_iob");
    }
    return iob;
}
void *imp_iob_func __asm__("__imp____iob_func") = (void *)iob_func;
void *__cdecl iob_func_plain(void) __asm__("___iob_func");
void *__cdecl iob_func_plain(void) { return iob_func(); }

/* the start of the program: Wine's mainCRTStartup finds the program's
 * header through the PEB, which Windows 98 does not have (its fs:[30h]
 * points to the process database), so it is replaced here */
int __cdecl main(int argc, char **argv, char **env);
void __cdecl __getmainargs(int *argc, char ***argv, char ***env, int wildcard, int *newmode);
void __cdecl __set_app_type(int type);
void __cdecl exit(int code);
int __cdecl mainCRTStartup(void);
int __cdecl mainCRTStartup(void)
{
    int argc, newmode = 0;
    char **argv, **env;
    __getmainargs(&argc, &argv, &env, 0, &newmode);
    const BYTE *base = (const BYTE *)GetModuleHandleA(NULL);
    const IMAGE_NT_HEADERS *nt = (const IMAGE_NT_HEADERS *)(base + ((const IMAGE_DOS_HEADER *)base)->e_lfanew);
    __set_app_type(nt->OptionalHeader.Subsystem == IMAGE_SUBSYSTEM_WINDOWS_GUI ? 2 : 1);
    exit(main(argc, argv, env));
    return 0;
}
