/* APIPROBE, group protect: which protections and types VirtualAlloc,
 * VirtualProtect and VirtualFree take, what VirtualQuery shows after them,
 * and which pages of a watched buffer ReadFile counts as written.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include "probe.h"

static DWORD prot_at(const char *p)
{
    MEMORY_BASIC_INFORMATION m;
    return VirtualQuery(p, &m, sizeof m) ? m.Protect : 0;
}

static void run(const char *what, const char *base, const char *p)
{
    MEMORY_BASIC_INFORMATION m;
    if (!VirtualQuery(p, &m, sizeof m))
        return;
    say("API protect %s %lx: size %lx state %lx protect %lx alloc %lx", what, (DWORD)(p - base), (DWORD)m.RegionSize,
        m.State, m.Protect, m.AllocationProtect);
}

static void watched(HANDLE h, const char *what, int late, char *w, DWORD n)
{
    typedef UINT(WINAPI * get)(DWORD, PVOID, SIZE_T, PVOID *, ULONG_PTR *, PULONG);
    get g = (get)GetProcAddress(GetModuleHandleA("KERNEL32"), "GetWriteWatch");
    PVOID at[8];
    ULONG_PTR cnt = 8;
    ULONG gran;
    DWORD got = 0;
    OVERLAPPED ov;
    if (!g)
        return;
    memset(&ov, 0, sizeof ov);
    g(1, w, 0x6000, at, &cnt, &gran);
    CLR;
    BOOL r = ReadFile(h, w + 0x800, n, &got, late ? &ov : 0);
    const char *e = err();
    cnt = 8;
    g(1, w, 0x6000, at, &cnt, &gran);
    say("API protect read %s of %lx: %d %s got %lx pages %lu first %lx", what, n, r != 0, e, got, (DWORD)cnt,
        cnt ? (DWORD)((char *)at[0] - w) : 0);
}

void protect(void)
{
    static const WORD v[] = { 0, 1, 2, 3, 4, 6, 8, 0x10, 0x12, 0x20, 0x40, 0x80, 0x84, 0x101, 0x102, 0x104, 0x140, 0x200,
                              0x201, 0x204, 0x404, 0x804, 0x8004 };
    static const DWORD types[] = { 0, 0x10, 0x4000, 0x8000, 0x10000, 0x80000, 0x100000, 0x200000, 0x400000, 0x1010, 0x3010,
                                   0x5000, 0x81000, 0x101000, 0x103000, 0x201000, 0x203000, 0x401000, 0x1001000,
                                   0x2001000, 0x20001000, 0x40001000, 0x40003000 };
    char *image = (char *)GetModuleHandleA(0);
    char *p = VirtualAlloc(0, 0x4000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    const char *e;
    DWORD old, was;
    HANDLE map = CreateFileMappingA(INVALID_HANDLE_VALUE, 0, PAGE_READWRITE, 0, 0x2000, 0);
    char *view = MapViewOfFile(map, FILE_MAP_ALL_ACCESS, 0, 0, 0);
    char *heap = HeapAlloc(GetProcessHeap(), 0, 0x3000);
    char *hp = (char *)(((DWORD)heap + 0xFFF) & ~0xFFFu);
    say("API protect now image %lx view %lx heap %lx stack %lx", prot_at(image), prot_at(view), prot_at(hp), prot_at((char *)&e));
    for (unsigned i = 0; i < sizeof v / sizeof *v; i++) {
        for (int k = 0; k < (v[i] == 2 || v[i] == 0x104 ? 4 : 1); k++) {
            char *at = k == 0 ? p + 0x1000 : k == 1 ? image : k == 2 ? view : hp;
            VirtualProtect(at, 0x1000, PAGE_READWRITE, &was);
            old = 0xABCD;
            CLR;
            BOOL r = VirtualProtect(at, 0x1000, v[i], &old);
            e = err();
            DWORD now = prot_at(at);
            VirtualProtect(at, 0x1000, PAGE_READWRITE, &was);
            say("API protect %s to %x: %d %s old %lx now %lx", k == 0 ? "memory" : k == 1 ? "image" : k == 2 ? "view" : "heap",
                v[i], r != 0, e, old, now);
        }
        CLR;
        char *q = VirtualAlloc(0, 0x1000, MEM_COMMIT, v[i]);
        e = err();
        say("API protect alloc %x: %d %s protect %lx", v[i], q != 0, e, q ? prot_at(q) : 0);
        if (q)
            VirtualFree(q, 0, MEM_RELEASE);
        CLR;
        q = VirtualAlloc(0, 0x1000, MEM_RESERVE, v[i]);
        e = err();
        say("API protect reserve %x: %d %s", v[i], q != 0, e);
        if (q)
            VirtualFree(q, 0, MEM_RELEASE);
    }
    for (unsigned i = 0; i < sizeof types / sizeof *types; i++) {
        CLR;
        char *q = VirtualAlloc(0, 0x1000, types[i], PAGE_READWRITE);
        e = err();
        say("API protect type %lx: %d %s", types[i], q != 0, e);
        if (q)
            VirtualFree(q, 0, MEM_RELEASE);
        CLR;
        q = VirtualAlloc(p + 0x1000, 0x1000, types[i], PAGE_READWRITE);
        e = err();
        say("API protect type %lx inside: %lx %s", types[i], q ? (DWORD)(q - p) : 0, e);
    }
    /* runs of pages in a reservation */
    char *a = VirtualAlloc(0, 0x10000, MEM_RESERVE, PAGE_NOACCESS);
    VirtualAlloc(a + 0x2000, 0x4000, MEM_COMMIT, PAGE_READWRITE);
    run("run", a, a);
    run("run", a, a + 0x2000);
    run("run", a, a + 0x6000);
    VirtualProtect(a + 0x3000, 0x1000, PAGE_READONLY, &old);
    for (int i = 2; i < 6; i++)
        run("split", a, a + i * 0x1000);
    CLR;
    BOOL r = VirtualProtect(a + 0x2FFF, 2, PAGE_READONLY, &old);
    e = err();
    say("API protect two pages: %d %s old %lx", r != 0, e, old);
    run("split again", a, a + 0x2000);
    CLR;
    old = 0xABCD;
    r = VirtualProtect(a + 0x5000, 0x2000, PAGE_READONLY, &old);
    e = err();
    say("API protect past the committed: %d %s old %lx", r != 0, e, old);
    run("past", a, a + 0x5000);
    CLR;
    r = VirtualProtect(a + 0x8000, 0x1000, PAGE_READONLY, &old);
    e = err();
    say("API protect reserved: %d %s", r, e);
    CLR;
    r = VirtualProtect(a + 0x2000, 0, PAGE_READWRITE, &old);
    e = err();
    say("API protect no bytes: %d %s", r, e);
    CLR;
    r = VirtualProtect((void *)0x50000000, 0x1000, PAGE_READONLY, &old);
    e = err();
    say("API protect free: %d %s", r, e);
    /* committing again: only pages that were not get the new protection */
    VirtualAlloc(a + 0x3000, 0x2000, MEM_COMMIT, PAGE_NOACCESS);
    run("commit again", a, a + 0x2000);
    run("commit again", a, a + 0x3000);
    VirtualFree(a + 0x3000, 0x1000, MEM_DECOMMIT);
    run("decommit", a, a + 0x3000);
    VirtualAlloc(a + 0x3000, 0x1000, MEM_COMMIT, PAGE_READWRITE);
    run("commit after", a, a + 0x3000);
    static const DWORD frees[] = { 0, 0x1000, 0x2000, 0x10000, 0xC000, 0x4010 };
    for (unsigned i = 0; i < sizeof frees / sizeof *frees; i++) {
        CLR;
        r = VirtualFree(a, 0x10000, frees[i]);
        e = err();
        say("API protect free type %lx: %d %s", frees[i], r, e);
        CLR;
        r = VirtualFree(a, 0, frees[i]);
        e = err();
        say("API protect free type %lx no size: %d %s", frees[i], r, e);
    }
    CLR;
    r = VirtualFree(a, 0x10000, MEM_RELEASE);
    e = err();
    say("API protect release with a size: %d %s", r, e);
    CLR;
    r = VirtualFree(a + 0x2000, 0, MEM_RELEASE);
    e = err();
    say("API protect release from inside: %d %s", r, e);
    CLR;
    r = VirtualFree(a + 0x2000, 0, MEM_DECOMMIT);
    e = err();
    say("API protect decommit from inside, no size: %d %s", r, e);
    CLR;
    r = VirtualFree(a, 0x11000, MEM_DECOMMIT);
    e = err();
    say("API protect decommit too much: %d %s", r, e);
    CLR;
    r = VirtualFree(a, 0, MEM_RELEASE);
    e = err();
    say("API protect release: %d %s", r, e);
    /* what a read counts as written */
    char dir[MAX_PATH], name[MAX_PATH];
    DWORD put;
    GetTempPathA(sizeof dir, dir);
    GetTempFileNameA(dir, "PRT", 0, name);
    HANDLE f = CreateFileA(name, GENERIC_READ | GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_FLAG_DELETE_ON_CLOSE, 0);
    WriteFile(f, p, 0x1800, &put, 0);
    SetFilePointer(f, 0, 0, FILE_BEGIN);
    char *w = VirtualAlloc(0, 0x6000, MEM_RESERVE | MEM_COMMIT | 0x200000, PAGE_READWRITE);
    if (w) {
        watched(f, "file", 0, w, 0x4000);
        watched(f, "end", 0, w, 0x4000);
        watched(f, "none", 0, w, 0);
        watched((HANDLE)0xDEAD, "bad", 0, w, 0x4000);
        watched((HANDLE)0xDEAD, "bad late", 1, w, 0x4000);
        watched(INVALID_HANDLE_VALUE, "invalid", 0, w, 0x4000);
        watched(INVALID_HANDLE_VALUE, "invalid late", 1, w, 0x4000);
        VirtualFree(w, 0, MEM_RELEASE);
    }
    CloseHandle(f);
    typedef UINT(WINAPI * reset)(LPVOID, SIZE_T);
    reset rs = (reset)GetProcAddress(GetModuleHandleA("KERNEL32"), "ResetWriteWatch");
    if (rs)
        say("API protect watch of an image %d of address 0 %d", rs(image, 0x1000), rs(0, 0x1000));
    HeapFree(GetProcessHeap(), 0, heap);
    UnmapViewOfFile(view);
    CloseHandle(map);
    VirtualFree(p, 0, MEM_RELEASE);
}
