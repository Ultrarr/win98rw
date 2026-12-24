/* What our programs without a C runtime share: SHELL, FM, DOSPRMPT and
 * W98AGENT. Each is one source file that includes this once; one with
 * string resources says how many first (APP_STRINGS, their highest id
 * plus 1).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef APP_H
#define APP_H
#include <windows.h>

/* GCC may call these for copies and zeroing of structures. memcpy goes
 * upwards, so it can move a block down over itself. */
void *memset(void *d, int c, unsigned n)
{
    void *p = d;
    __asm__ volatile("rep stosb" : "+D"(p), "+c"(n) : "a"(c) : "memory");
    return d;
}

void *memcpy(void *d, const void *s, unsigned n)
{
    void *p = d;
    unsigned dwords = n / 4;
    __asm__ volatile("rep movsl\n\tmovl %3, %%ecx\n\trep movsb"
                     : "+D"(p), "+S"(s), "+c"(dwords) : "r"(n & 3) : "memory");
    return d;
}

/* the QEMU debug console (port E9h), where the self-tests report */
static inline void debug_out(const char *s)
{
    for (; *s; s++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*s));
}

/* the name after the last \, / or : of a path */
static inline const char *base_name(const char *p)
{
    const char *b = p;
    for (; *p; p++)
        if (*p == '\\' || *p == '/' || *p == ':')
            b = p + 1;
    return b;
}

/* a function of a DLL that is loaded when it is first needed, or NULL */
static inline void *dll_fn(const char *dll, const char *name)
{
    HMODULE m = LoadLibraryA(dll);
    return m ? (void *)GetProcAddress(m, name) : NULL;
}
/* the same for one a header declares, with its own type */
#define DLLFN(dll, fn) ((__typeof__(&fn))dll_fn(dll, #fn))

/* CreateProcess with what we never set left out; dir NULL: ours. The
 * caller closes pi's process handle. */
static inline BOOL spawn(const char *prog, char *line, const char *dir, PROCESS_INFORMATION *pi)
{
    STARTUPINFOA si;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    if (!CreateProcessA(prog, line, NULL, NULL, FALSE, 0, NULL, dir, &si, pi))
        return FALSE;
    CloseHandle(pi->hThread);
    return TRUE;
}

#ifdef APP_STRINGS
static HINSTANCE inst;          /* the EXE or the DLL with the resources */

/* the resource string id in the user's language, loaded once; a missing
 * one shows as its number */
static const char *str(UINT id)
{
    static char *strs[APP_STRINGS];
    char b[2048];
    if (id >= APP_STRINGS)
        return "";
    if (!strs[id]) {
        int n = LoadStringA(inst, id, b, sizeof b);
        if (n <= 0)
            n = wsprintfA(b, "#%u", id);
        if (!(strs[id] = HeapAlloc(GetProcessHeap(), 0, (DWORD)n + 1)))
            return "";
        lstrcpyA(strs[id], b);
    }
    return strs[id];
}
#endif

#endif
