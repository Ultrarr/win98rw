/* KERNEL32.DLL for win98rw: the PE loader (programs and DLLs).
 *
 * A module goes to its image base when that range is free, otherwise
 * anywhere with its base relocations applied. Imports are bound by name
 * or ordinal; a DLL that is not loaded yet is looked for in the program's
 * directory, then next to KERNEL32.DLL, then as given (current directory).
 * DllMain(DLL_PROCESS_ATTACH) runs once a DLL's own imports are bound.
 *
 * A function a DLL does not export is bound to a small stub, so that a
 * program whose rarely used imports we lack still starts; the stub raises
 * STATUS_ENTRYPOINT_NOT_FOUND (the failure box names the function in the
 * log) only if it is called. SET W98RW_IMPORTS=strict refuses to load such
 * a program, as Windows 98 does. A missing DLL always fails the load.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "k32.h"

struct module *shared_mods, *k32_mod;
HANDLE WINAPI W98RW_SharedHeap(void);
extern IMAGE_DOS_HEADER __ImageBase;

static const char *base_of(const char *p)
{
    const char *b = p;
    for (; *p; p++)
        if (*p == '\\' || *p == '/' || *p == ':')
            b = p + 1;
    return b;
}

/* "FOO" and "FOO.DLL" name the same module */
static int name_match(const char *a, const char *b)
{
    while (*a && *b && (*a | 0x20) == (*b | 0x20))
        a++, b++;
    if (!*a && !*b)
        return 1;
    if (!*a)
        return !stricmp_(b, ".DLL");
    if (!*b)
        return !stricmp_(a, ".DLL");
    return 0;
}

struct module *mod_first(void)
{
    return cur->mods ? cur->mods : shared_mods;
}

struct module *mod_next(struct module *m)
{
    return m->next ? m->next : m->shared ? NULL : shared_mods;
}

struct module *mod_by_name(const char *name)
{
    const char *b = base_of(name);
    for (struct module *m = mod_first(); m; m = mod_next(m))
        if (name_match(m->name, b))
            return m;
    return NULL;
}

struct module *mod_by_base(u32 base)
{
    for (struct module *m = mod_first(); m; m = mod_next(m))
        if (m->base == base)
            return m;
    return NULL;
}

static IMAGE_NT_HEADERS32 *nt_of(u32 base)
{
    return (IMAGE_NT_HEADERS32 *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
}

/* ---------------------------------------------------------- file I/O */

static int f_open(const char *path)
{
    u32 n = strlen(path);
    if (n >= 127)
        return -1;
    memcpy(xb, path, n + 1);
    struct rm r = { 0 };
    r.eax = 0x3D00;
    r.edx = xb_off(xb);
    return dos(&r) ? -1 : (int)(r.eax & 0xFFFF);
}

static void f_close(int h)
{
    struct rm r = { 0 };
    r.eax = 0x3E00;
    r.ebx = (u32)h;
    dos(&r);
}

static int f_seek(int h, u32 pos)
{
    struct rm r = { 0 };
    r.eax = 0x4200;
    r.ebx = (u32)h;
    r.ecx = pos >> 16;
    r.edx = pos & 0xFFFF;
    return dos(&r) ? -1 : 0;
}

/* reads n bytes to dst; returns bytes read */
static u32 f_read(int h, void *dst, u32 n)
{
    u32 got = 0;
    while (got < n) {
        u32 want = n - got > XB_DATA ? XB_DATA : n - got;
        struct rm r = { 0 };
        r.eax = 0x3F00;
        r.ebx = (u32)h;
        r.ecx = want;
        r.edx = xb_off(xb);
        if (dos(&r))
            break;
        u32 k = r.eax & 0xFFFF;
        memcpy((u8 *)dst + got, xb, k);
        got += k;
        if (k < want)
            break;
    }
    return got;
}

/* ------------------------------------------------------------ exports */

u32 pe_export(struct module *m, const char *name, u32 ord)
{
    IMAGE_NT_HEADERS32 *nt = nt_of(m->base);
    IMAGE_DATA_DIRECTORY *dd = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    if (!dd->VirtualAddress)
        return 0;
    IMAGE_EXPORT_DIRECTORY *ed = (IMAGE_EXPORT_DIRECTORY *)(m->base + dd->VirtualAddress);
    u32 *funcs = (u32 *)(m->base + ed->AddressOfFunctions);
    u32 idx = ~0u;
    if (name) {
        u32 *names = (u32 *)(m->base + ed->AddressOfNames);
        u16 *ords = (u16 *)(m->base + ed->AddressOfNameOrdinals);
        u32 lo = 0, hi = ed->NumberOfNames;
        while (lo < hi) {                   /* names are sorted */
            u32 mid = (lo + hi) / 2;
            const char *a = name, *b = (const char *)(m->base + names[mid]);
            while (*a && *a == *b)
                a++, b++;
            int c = (u8)*a - (u8)*b;
            if (!c) { idx = ords[mid]; break; }
            if (c < 0) hi = mid; else lo = mid + 1;
        }
    } else if (ord >= ed->Base) {
        idx = ord - ed->Base;
    }
    if (idx >= ed->NumberOfFunctions || !funcs[idx])
        return 0;
    u32 rva = funcs[idx];
    if (rva >= dd->VirtualAddress && rva < dd->VirtualAddress + dd->Size) {
        /* forwarder "DLL.Function" */
        const char *fw = (const char *)(m->base + rva);
        char dll[64];
        u32 i = 0;
        while (fw[i] && fw[i] != '.' && i < sizeof dll - 1) { dll[i] = fw[i]; i++; }
        dll[i] = 0;
        if (fw[i] != '.')
            return 0;
        DWORD err;
        struct module *t = pe_load(dll, &err);
        return t ? pe_export(t, fw + i + 1, 0) : 0;
    }
    return m->base + rva;
}

/* ------------------------------------------------------------ loading */

/* the stub for one missing import: mov eax, imm32 / jmp missing_called */
struct missing {
    u8 code[12];
    const char *dll, *fn;
    u32 ord;
};

static __attribute__((regparm(1), noreturn, used)) void missing_called(struct missing *ms)
{
    if (ms->fn)
        note("W32RUN: called %s!%s, which is not implemented\r\n", ms->dll, ms->fn);
    else
        note("W32RUN: called %s!#%u, which is not implemented\r\n", ms->dll, ms->ord);
    ULONG_PTR a[2] = { (ULONG_PTR)ms->dll, ms->fn ? (ULONG_PTR)ms->fn : ms->ord };
    RaiseException(0xC0000139 /* STATUS_ENTRYPOINT_NOT_FOUND */, EXCEPTION_NONCONTINUABLE, 2, a);
    ExitProcess(0xC0000139);
}

static int lax_imports(void)
{
    char v[16];
    DWORD n = GetEnvironmentVariableA("W98RW_IMPORTS", v, sizeof v);
    return !(n && n < sizeof v && !stricmp_(v, "strict"));
}

static u32 missing_stub(struct module *m, const char *dll, const char *fn, u32 ord)
{
    struct missing *ms = HeapAlloc(m->shared ? W98RW_SharedHeap() : GetProcessHeap(), 0, sizeof *ms);
    if (!ms)
        return 0;
    ms->dll = dll;
    ms->fn = fn;
    ms->ord = ord;
    ms->code[0] = 0xB8;                         /* mov eax, ms */
    *(u32 *)(ms->code + 1) = (u32)ms;
    ms->code[5] = 0xE9;                         /* jmp missing_called */
    *(u32 *)(ms->code + 6) = (u32)missing_called - (u32)(ms->code + 10);
    ms->code[10] = ms->code[11] = 0xCC;
    return (u32)ms->code;
}

static int bind_imports(struct module *m, DWORD *err)
{
    IMAGE_NT_HEADERS32 *nt = nt_of(m->base);
    IMAGE_DATA_DIRECTORY *dd = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dd->VirtualAddress)
        return 1;
    int ok = 1;                         /* report every missing import */
    int lax = lax_imports();
    for (IMAGE_IMPORT_DESCRIPTOR *d = (IMAGE_IMPORT_DESCRIPTOR *)(m->base + dd->VirtualAddress);
         d->Name; d++) {
        const char *dll = (const char *)(m->base + d->Name);
        struct module *t = pe_load(dll, err);
        if (!t) {
            note("W32RUN: %s needs %s (error %u)\r\n", m->name, dll, (unsigned)*err);
            return 0;
        }
        u32 *iat = (u32 *)(m->base + d->FirstThunk);
        u32 *ilt = d->OriginalFirstThunk ? (u32 *)(m->base + d->OriginalFirstThunk) : iat;
        for (; *ilt; ilt++, iat++) {
            u32 a;
            const char *fn = NULL;
            if (*ilt & IMAGE_ORDINAL_FLAG32) {
                a = pe_export(t, NULL, *ilt & 0xFFFF);
            } else {
                fn = (const char *)(m->base + *ilt + 2);
                a = pe_export(t, fn, 0);
            }
            if (!a) {
                if (fn)
                    note("W32RUN: %s: %s!%s is missing\r\n", m->name, t->name, fn);
                else
                    note("W32RUN: %s: %s!#%u is missing\r\n", m->name, t->name, *ilt & 0xFFFF);
                if (lax)
                    a = missing_stub(m, t->name, fn, *ilt & 0xFFFF);
                if (!a) {
                    *err = ERROR_PROC_NOT_FOUND;
                    ok = 0;
                }
            }
            *iat = a;
        }
    }
    return ok;
}

static void relocate(u32 base, IMAGE_NT_HEADERS32 *nt)
{
    u32 delta = base - nt->OptionalHeader.ImageBase;
    IMAGE_DATA_DIRECTORY *dd = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC];
    u8 *p = (u8 *)(base + dd->VirtualAddress), *end = p + dd->Size;
    while (p < end) {
        IMAGE_BASE_RELOCATION *br = (IMAGE_BASE_RELOCATION *)p;
        if (br->SizeOfBlock < 8)
            break;
        u16 *e = (u16 *)(p + 8);
        for (u32 i = 0; i < (br->SizeOfBlock - 8) / 2; i++) {
            u32 at = base + br->VirtualAddress + (e[i] & 0xFFF);
            switch (e[i] >> 12) {
            case IMAGE_REL_BASED_HIGHLOW: *(u32 *)at += delta; break;
            case IMAGE_REL_BASED_HIGH: *(u16 *)at += (u16)(delta >> 16); break;
            case IMAGE_REL_BASED_LOW: *(u16 *)at += (u16)delta; break;
            default: break;
            }
        }
        p += br->SizeOfBlock;
    }
    nt->OptionalHeader.ImageBase = base;
}

static struct module *load_file(const char *path, DWORD *err)
{
    int h = f_open(path);
    if (h < 0) {
        *err = ERROR_FILE_NOT_FOUND;
        return NULL;
    }
    static u8 hdr[4096];
    *err = ERROR_BAD_EXE_FORMAT;
    u32 n = f_read(h, hdr, sizeof hdr);
    IMAGE_DOS_HEADER *mz = (IMAGE_DOS_HEADER *)hdr;
    IMAGE_NT_HEADERS32 *nt = (IMAGE_NT_HEADERS32 *)(hdr + mz->e_lfanew);
    if (n < 512 || mz->e_magic != IMAGE_DOS_SIGNATURE || (u32)mz->e_lfanew > n - sizeof *nt ||
        nt->Signature != IMAGE_NT_SIGNATURE || nt->FileHeader.Machine != IMAGE_FILE_MACHINE_I386 ||
        nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC) {
        f_close(h);
        return NULL;
    }
    u32 size = nt->OptionalHeader.SizeOfImage, hsize = nt->OptionalHeader.SizeOfHeaders;
    u32 handle, base = dpmi_alloc(nt->OptionalHeader.ImageBase, size, &handle);
    int relocs = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC].VirtualAddress &&
                 !(nt->FileHeader.Characteristics & IMAGE_FILE_RELOCS_STRIPPED);
    if (!base && relocs)
        base = dpmi_alloc(0, size, &handle);
    if (!base) {
        dbg("k32: %s: no memory at %x (%u bytes)\n", path, nt->OptionalHeader.ImageBase, size);
        *err = ERROR_NOT_ENOUGH_MEMORY;
        f_close(h);
        return NULL;
    }
    memcpy((void *)base, hdr, hsize < n ? hsize : n);
    nt = nt_of(base);
    IMAGE_SECTION_HEADER *s = IMAGE_FIRST_SECTION(nt);
    for (u32 i = 0; i < nt->FileHeader.NumberOfSections; i++, s++) {
        u32 len = s->SizeOfRawData;
        if (s->Misc.VirtualSize && len > s->Misc.VirtualSize)
            len = s->Misc.VirtualSize;
        if (!len || !s->PointerToRawData)
            continue;
        if (s->VirtualAddress + len > size || f_seek(h, s->PointerToRawData) ||
            f_read(h, (void *)(base + s->VirtualAddress), len) != len) {
            f_close(h);
            dpmi_free(handle);
            return NULL;
        }
    }
    f_close(h);
    if (base != nt->OptionalHeader.ImageBase)
        relocate(base, nt);
    /* a module in the shared arena is one copy for every process: its
     * struct goes to the shared heap */
    int shared = base >= SHARED_ARENA;
    struct module *m = HeapAlloc(shared ? W98RW_SharedHeap() : GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *m);
    m->shared = shared;
    m->base = base;
    m->size = size;
    m->entry = nt->OptionalHeader.AddressOfEntryPoint ? base + nt->OptionalHeader.AddressOfEntryPoint : 0;
    m->is_dll = (nt->FileHeader.Characteristics & IMAGE_FILE_DLL) != 0;
    m->refs = 1;
    /* the full path, from DOS (INT 21h/60h) */
    struct rm r = { 0 };
    u32 pl = strlen(path);
    memcpy(xb, path, pl + 1);
    r.eax = 0x6000;
    r.esi = xb_off(xb);
    r.edi = xb_off(xb + 256);
    if (!dos(&r) && strlen((char *)xb + 256) < sizeof m->path)
        strcpy_(m->path, (char *)xb + 256);
    else
        strcpy_(m->path, path);
    m->name = base_of(m->path);
    if (shared) {
        m->next = shared_mods;
        shared_mods = m;
    } else {
        m->next = cur->mods;
        cur->mods = m;
    }
    dbg("k32: %s at %x, %u bytes%s\n", m->path, base, size, base != nt->OptionalHeader.ImageBase ? "" : "");
    return m;
}

static struct module *find_and_load(const char *name, DWORD *err)
{
    char p[160];
    const char *bn = base_of(name);
    if (bn != name) {                   /* a path was given */
        return load_file(name, err);
    }
    const char *dirs[2] = { exe_mod ? exe_mod->path : NULL, (const char *)boot.k32path };
    for (int i = 0; i < 2; i++) {
        if (!dirs[i])
            continue;
        const char *d = dirs[i], *e = base_of(d);
        u32 n = (u32)(e - d);
        if (n + strlen(name) + 1 > sizeof p)
            continue;
        memcpy(p, d, n);
        strcpy_(p + n, name);
        struct module *m = load_file(p, err);
        if (m || *err != ERROR_FILE_NOT_FOUND)
            return m;
    }
    return load_file(name, err);
}

typedef BOOL (WINAPI *dllmain_t)(HINSTANCE, DWORD, LPVOID);

/* A shared DLL is attached once while any process uses it: when the last
 * one ends it is detached (GDI32 gives the screen back), and attached again
 * when a process needs it later. */
static int use_shared(struct module *m, DWORD *err)
{
    if (m == k32_mod)
        return 1;
    for (u32 i = 0; i < cur->nuses; i++)
        if (cur->uses[i] == m)
            return 1;
    if (cur->nuses < sizeof cur->uses / sizeof cur->uses[0]) {
        cur->uses[cur->nuses++] = m;
        m->users++;
    }
    if (!m->attached && m->is_dll && m->entry) {
        if (!((dllmain_t)m->entry)((HINSTANCE)m->base, DLL_PROCESS_ATTACH, NULL)) {
            *err = ERROR_DLL_INIT_FAILED;
            return 0;
        }
        m->attached = 1;
    }
    return 1;
}

void pe_release_shared(struct proc *p)
{
    while (p->nuses) {
        struct module *m = p->uses[--p->nuses];
        if (--m->users <= 0 && m->attached && m->entry) {
            m->users = 0;
            m->attached = 0;
            ((dllmain_t)m->entry)((HINSTANCE)m->base, DLL_PROCESS_DETACH, NULL);
        }
    }
}

struct module *pe_load(const char *name, DWORD *err)
{
    struct module *m = mod_by_name(name);
    if (m) {
        m->refs++;
        if (m->shared && !use_shared(m, err))
            return NULL;
        return m;
    }
    char n2[128];
    const char *bn = base_of(name);
    int dot = 0;
    for (const char *p = bn; *p; p++)
        dot |= *p == '.';
    if (!dot && strlen(name) + 5 < sizeof n2) {
        strcpy_(n2, name);
        strcpy_(n2 + strlen(n2), ".DLL");
        name = n2;
    }
    m = find_and_load(name, err);
    if (!m)
        return NULL;
    if (!exe_mod && !m->is_dll)
        exe_mod = m;
    if (!bind_imports(m, err)) {
        if (!*err || *err == ERROR_FILE_NOT_FOUND)
            *err = ERROR_DLL_NOT_FOUND;
        return NULL;
    }
    if (m->shared) {
        if (!use_shared(m, err)) {
            dbg("k32: %s: DllMain failed\n", m->name);
            return NULL;
        }
    } else if (m->is_dll && m->entry) {
        if (!((dllmain_t)m->entry)((HINSTANCE)m->base, DLL_PROCESS_ATTACH, NULL)) {
            dbg("k32: %s: DllMain failed\n", m->name);
            *err = ERROR_DLL_INIT_FAILED;
            return NULL;
        }
    }
    return m;
}

void pe_init_self(void)
{
    static struct module self;
    self.base = (u32)&__ImageBase;
    self.size = nt_of(self.base)->OptionalHeader.SizeOfImage;
    self.is_dll = 1;
    self.refs = 1;
    u32 n = strlen((const char *)boot.k32path);
    if (n < sizeof self.path)
        strcpy_(self.path, (const char *)boot.k32path);
    self.name = base_of(self.path);
    self.shared = 1;
    self.next = shared_mods;
    shared_mods = k32_mod = &self;
}
