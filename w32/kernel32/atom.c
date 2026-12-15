/* KERNEL32.DLL for win98rw: atoms, global and local.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "k32.h"

/* The global atom table: one for all processes (KERNEL32's data is
 * shared). Atoms C000h up; integer atoms ("#123" or below C000h) are
 * their own value. Names compare without case, as documented. */
#define GATOMS 512
#define ATOM_MAX 255                /* longest name, as in Windows */
static struct { char *name; u16 refs; } gatoms[GATOMS];

/* names live in the shared heap: the tables are seen by every process */
static char *atom_name(char *old, LPCSTR s)
{
    HANDLE h = W98RW_SharedHeap();
    if (old)
        HeapFree(h, 0, old);
    char *n = HeapAlloc(h, 0, (u32)lstrlenA(s) + 1);
    if (n)
        lstrcpyA(n, s);
    return n;
}

int k32_atom_int(LPCSTR s, ATOM *a)
{
    if (IS_INTRESOURCE(s)) {
        /* integer atoms are 1 to BFFFh: C000h up are string atoms */
        *a = (ATOM)((UINT_PTR)s < 0xC000 ? (UINT_PTR)s : 0);
        if ((UINT_PTR)s >= 0xC000)
            SETERR(ERROR_INVALID_PARAMETER);
        return 1;
    }
    if (s[0] != '#')
        return 0;
    u32 v = 0;
    for (const char *p = s + 1; *p; p++) {
        if (*p < '0' || *p > '9')
            return 0;
        v = v * 10 + (u32)(*p - '0');
    }
    *a = (ATOM)(v < 0xC000 ? v : 0);
    return 1;
}

static int atom_find(LPCSTR s)
{
    for (int i = 0; i < GATOMS; i++)
        if (gatoms[i].refs && !lstrcmpiA(gatoms[i].name, s))
            return i;
    return -1;
}

EXPORT ATOM WINAPI GlobalFindAtomA(LPCSTR s)
{
    ATOM a;
    if (k32_atom_int(s, &a))
        return a;
    int i = atom_find(s);
    if (i < 0) {
        SETERR(ERROR_FILE_NOT_FOUND);
        return 0;
    }
    return (ATOM)(0xC000 + i);
}

EXPORT ATOM WINAPI GlobalAddAtomA(LPCSTR s)
{
    ATOM a;
    if (k32_atom_int(s, &a))
        return a;
    if (!s[0] || lstrlenA(s) > ATOM_MAX) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    int i = atom_find(s);
    if (i >= 0) {
        gatoms[i].refs++;
        return (ATOM)(0xC000 + i);
    }
    for (i = 0; i < GATOMS; i++)
        if (!gatoms[i].refs) {
            if (!(gatoms[i].name = atom_name(gatoms[i].name, s)))
                break;
            gatoms[i].refs = 1;
            return (ATOM)(0xC000 + i);
        }
    SetLastError(ERROR_NOT_ENOUGH_MEMORY);
    return 0;
}

EXPORT ATOM WINAPI GlobalDeleteAtom(ATOM a)
{
    u32 i = (u32)a - 0xC000;
    if (a < 0xC000)
        return 0;
    if (i >= GATOMS || !gatoms[i].refs)
        return a;
    gatoms[i].refs--;
    return 0;
}

EXPORT UINT WINAPI GlobalGetAtomNameA(ATOM a, LPSTR buf, int n)
{
    char tmp[8];
    const char *s;
    if (n <= 0)
        return 0;
    if (a < 0xC000) {
        if (!a)
            return 0;
        u32 v = a;
        int k = 7;
        tmp[k] = 0;
        do tmp[--k] = (char)('0' + v % 10); while ((v /= 10) && k > 1);
        tmp[--k] = '#';
        s = tmp + k;
    } else {
        u32 i = (u32)a - 0xC000;
        if (i >= GATOMS || !gatoms[i].refs) {
            SetLastError(ERROR_INVALID_HANDLE);
            return 0;
        }
        s = gatoms[i].name;
    }
    lstrcpynA(buf, s, n);
    return (UINT)lstrlenA(buf);
}

/* ---------------------------------------------------------- local atoms
 * A table of the process's own (AddAtom, FindAtom ...), next to the global
 * one above. KERNEL32's data is shared by all processes, so each
 * entry carries its process, and a process's atoms go when it ends (the
 * entries of a process that is gone are taken again). Atoms are C000h
 * and up, as global ones; InitAtomTable's size is a hint only. */
#define LATOMS 256
static struct { u32 pid; u16 refs; char *name; } latoms[LATOMS];

static int latom_find(LPCSTR s)
{
    u32 pid = GetCurrentProcessId();
    for (int i = 0; i < LATOMS; i++)
        if (latoms[i].refs && latoms[i].pid == pid && !lstrcmpiA(latoms[i].name, s))
            return i;
    return -1;
}

static int latom_index(ATOM a)
{
    u32 i = (u32)a - 0xC000;
    if (a < 0xC000 || i >= LATOMS || !latoms[i].refs || latoms[i].pid != GetCurrentProcessId())
        return -1;
    return (int)i;
}

EXPORT BOOL WINAPI InitAtomTable(DWORD n) { (void)n; return TRUE; }

EXPORT ATOM WINAPI FindAtomA(LPCSTR s)
{
    ATOM a;
    if (k32_atom_int(s, &a))
        return a;
    int i = latom_find(s);
    if (i < 0) {
        SETERR(ERROR_FILE_NOT_FOUND);
        return 0;
    }
    return (ATOM)(0xC000 + i);
}

EXPORT ATOM WINAPI AddAtomA(LPCSTR s)
{
    ATOM a;
    if (k32_atom_int(s, &a))
        return a;
    if (!s || !s[0] || lstrlenA(s) > ATOM_MAX) {
        SETERR(ERROR_INVALID_PARAMETER);
        return 0;
    }
    int i = latom_find(s);
    if (i >= 0) {
        latoms[i].refs++;
        return (ATOM)(0xC000 + i);
    }
    for (i = 0; i < LATOMS; i++)
        if (!latoms[i].refs || !k32_proc_alive(latoms[i].pid)) {
            if (!(latoms[i].name = atom_name(latoms[i].name, s)))
                break;
            latoms[i].pid = GetCurrentProcessId();
            latoms[i].refs = 1;
            return (ATOM)(0xC000 + i);
        }
    SETERR(ERROR_NOT_ENOUGH_MEMORY);
    return 0;
}

EXPORT ATOM WINAPI DeleteAtom(ATOM a)
{
    if (a < 0xC000)
        return 0;                   /* an integer atom: nothing to free */
    int i = latom_index(a);
    if (i < 0) {
        SETERR(ERROR_INVALID_HANDLE);
        return a;
    }
    latoms[i].refs--;
    return 0;
}

EXPORT UINT WINAPI GetAtomNameA(ATOM a, LPSTR buf, int n)
{
    char tmp[8];
    const char *s;
    if (!buf || n <= 0) {
        SETERR(ERROR_INVALID_PARAMETER);
        return 0;
    }
    if (a < 0xC000) {
        if (!a) {
            SETERR(ERROR_INVALID_PARAMETER);
            return 0;
        }
        u32 v = a;
        int k = 7;
        tmp[k] = 0;
        do tmp[--k] = (char)('0' + v % 10); while ((v /= 10) && k > 1);
        tmp[--k] = '#';
        s = tmp + k;
    } else {
        int i = latom_index(a);
        if (i < 0) {
            SETERR(ERROR_INVALID_HANDLE);
            return 0;
        }
        s = latoms[i].name;
    }
    lstrcpynA(buf, s, n);
    if (lstrlenA(s) >= n)            /* cut: what fits is returned */
        SETERR(ERROR_INSUFFICIENT_BUFFER);
    return (UINT)lstrlenA(buf);
}
