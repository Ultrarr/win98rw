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
#include "../../common/vendor/files.h"
#include "../../common/vendor/process.h"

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
        if (name_match(m->name, b) || (m->lname[0] && name_match(m->lname, b)))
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

/* The executable's static TLS (PE format, .tls section). The template
 * and index are relocated virtual addresses, the directory is an RVA.
 * Static DLL slots and TLS callbacks are not implemented here. */
static int exe_tls_template(struct module *m)
{
    IMAGE_OPTIONAL_HEADER32 *opt = &nt_of(m->base)->OptionalHeader;
    IMAGE_DATA_DIRECTORY *d = &opt->DataDirectory[IMAGE_DIRECTORY_ENTRY_TLS];
    if (opt->NumberOfRvaAndSizes <= IMAGE_DIRECTORY_ENTRY_TLS || !d->VirtualAddress)
        return 1;
    if (d->Size < sizeof(IMAGE_TLS_DIRECTORY32) || d->VirtualAddress > m->size ||
        sizeof(IMAGE_TLS_DIRECTORY32) > m->size - d->VirtualAddress)
        return 0;
    IMAGE_TLS_DIRECTORY32 *tls = (void *)(m->base + d->VirtualAddress);
    u32 start = tls->StartAddressOfRawData, end = tls->EndAddressOfRawData;
    u32 raw = end - start, zero = tls->SizeOfZeroFill;
    if (!raw && !zero)
        return 1;
    if (end < start || (raw && (start < m->base || end - m->base > m->size)) ||
        tls->AddressOfIndex - m->base > m->size - sizeof(DWORD) || raw + zero < raw)
        return 0;
    cur->tls_start = start;
    cur->tls_raw = raw;
    cur->tls_size = raw + zero;
    *(DWORD *)tls->AddressOfIndex = 0;
    return 1;
}

/* ---------------------------------------------------------- file I/O */

/* A handle is DOS's, or the kernel's (its own disks, api.c) + KH */
#define KH 0x10000

static int f_open(const char *path)
{
    static char sh[260];
    if (lfn_short(path, sh, sizeof sh))
        path = sh;
    u32 n = strlen(path);
    if (n >= 127)
        return -1;
    u32 k = kio_open_ro(path);
    if (k)
        return (int)(k + KH);
    if (no_floppy_b(path))
        return -1;
    memcpy(xb, path, n + 1);
    struct rm r = { 0 };
    r.eax = 0x3D00;
    r.edx = xb_off(xb);
    return dos(&r) ? -1 : (int)(r.eax & 0xFFFF);
}

static void f_close(int h)
{
    if (h >= KH) {
        kio_close((u32)h - KH);
        return;
    }
    struct rm r = { 0 };
    r.eax = 0x3E00;
    r.ebx = (u32)h;
    dos(&r);
}

static int f_seek(int h, u32 pos)
{
    if (h >= KH)
        return kio_seek((u32)h - KH, pos);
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
    if (h >= KH)
        return kio_read((u32)h - KH, dst, n);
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

/* size and DOS date << 16 | time */
static int f_stat(int h, u32 *size, u32 *time)
{
    if (h >= KH)
        return kio_stat((u32)h - KH, size, time);
    struct rm r = { 0 };
    r.eax = 0x5700;             /* the file's time and date */
    r.ebx = (u32)h;
    if (dos(&r))
        return -1;
    *time = (r.edx & 0xFFFF) << 16 | (r.ecx & 0xFFFF);
    memset(&r, 0, sizeof r);
    r.eax = 0x4202;             /* and its size */
    r.ebx = (u32)h;
    if (dos(&r))
        return -1;
    *size = (r.edx & 0xFFFF) << 16 | (r.eax & 0xFFFF);
    return 0;
}

/* ------------------------------------------------------------ exports */

/* what kernel32.def gives for KERNEL32's ordinals of Windows 98 that we do
 * not have */
void K32_NoOrdinal(void);
void K32_NoOrdinal(void) { }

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
        if (t)
            t->pinned = 1;
        return t ? pe_export(t, fw + i + 1, 0) : 0;
    }
    if (!name && m->base + rva == (u32)K32_NoOrdinal)
        return 0;
    return m->base + rva;
}

/* ------------------------------------------------------------ loading */

/* the stub for one missing import: mov eax, imm32 / jmp missing_called
 * (or soft_entry) */
struct missing {
    u8 code[12];
    const char *dll, *fn;
    u32 ord;
    u16 pop;                    /* soft stub: argument bytes to remove */
    u8 minus1;                  /* soft stub: fails with -1, not 0 */
    u8 told;                    /* soft stub: logged once */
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

/* A soft stub: a system function we do not have yet, whose arguments
 * tools/w32stubs.py knows (stubtab.c). It fails the call the way
 * Windows 98 fails the functions it only has as stubs (the Unicode and
 * NT-only ones): 0 or -1, ERROR_CALL_NOT_IMPLEMENTED. */
extern const u32 k32_stubtab[], k32_stubtab_n;

/* the entry's argument dwords and -1 flag (bits 0-5), bit 8 set; 0: none */
static u32 stub_word(const char *dll, const char *fn)
{
    u32 h = 0x811C9DC5u;
    const char *p = base_of(dll);
    for (; *p && *p != '.'; p++) {
        char c = *p >= 'a' && *p <= 'z' ? (char)(*p - 32) : *p;
        h = (h ^ (u8)c) * 0x01000193u;
    }
    h = (h ^ '!') * 0x01000193u;
    for (p = fn; *p; p++)
        h = (h ^ (u8)*p) * 0x01000193u;
    u32 lo = 0, hi = k32_stubtab_n;
    while (lo < hi) {
        u32 mid = (lo + hi) / 2, w = k32_stubtab[mid];
        if (w >> 6 == h >> 6)
            return (w & 0x3F) | 0x100;    /* bit 8: found */
        if (w >> 6 < h >> 6)
            lo = mid + 1;
        else
            hi = mid;
    }
    return 0;
}

static __attribute__((cdecl, used)) u32 soft_called(struct missing *ms)
{
    if (!ms->told) {
        ms->told = 1;
        note("W32RUN: %s!%s is not implemented: it fails as on Windows 98\r\n", ms->dll, ms->fn);
    }
    SetLastError(ERROR_CALL_NOT_IMPLEMENTED);
    return ms->minus1 ? 0xFFFFFFFFu : 0;
}

/* EAX = the struct missing; the caller's return address on the stack */
void soft_entry(void);
__asm__(".text\n"
        "_soft_entry:\n\t"
        "pushl %eax\n\t"
        "call _soft_called\n\t"
        "popl %ecx\n\t"
        "movzwl 24(%ecx), %ecx\n\t"
        "popl %edx\n\t"
        "addl %ecx, %esp\n\t"
        "xorl %ecx, %ecx\n\t"
        "jmp *%edx\n");
_Static_assert(__builtin_offsetof(struct missing, pop) == 24, "soft_entry reads pop at 24");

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
    ms->told = 0;
    u32 w = fn ? stub_word(dll, fn) : 0;
    ms->pop = (u16)((w & 0x1F) * 4);
    ms->minus1 = (u8)(w >> 5 & 1);
    ms->code[0] = 0xB8;                         /* mov eax, ms */
    *(u32 *)(ms->code + 1) = (u32)ms;
    ms->code[5] = 0xE9;                         /* jmp missing_called / soft_entry */
    *(u32 *)(ms->code + 6) = (w ? (u32)soft_entry : (u32)missing_called) - (u32)(ms->code + 10);
    ms->code[10] = ms->code[11] = 0xCC;
    return (u32)ms->code;
}

/* W98RW_APITRACE=1: every call a program's own modules make into a DLL
 * function is logged on the debug console (name and caller), through a
 * thunk per import: push thunk / call api_trace / jmp [target]. Data
 * imports (outside the DLL's code sections) are left alone. */
struct trace_thunk {
    u8 code[16];
    u32 target;
    const char *dll, *fn;
    u32 ord;
};

void __attribute__((used, cdecl)) api_trace_c(struct trace_thunk *t, u32 from)
{
    if (t->fn)
        dbg("api %s!%s from %x\n", t->dll, t->fn, from);
    else
        dbg("api %s!#%u from %x\n", t->dll, t->ord, from);
}

void api_trace(void);
__asm__(".text\n"
        "_api_trace:\n\t"
        "pushfl\n\t"
        "pushal\n\t"
        "pushl 44(%esp)\n\t"
        "pushl 44(%esp)\n\t"
        "call _api_trace_c\n\t"
        "addl $8, %esp\n\t"
        "popal\n\t"
        "popfl\n\t"
        "ret $4\n");

static int api_tracing(void)
{
    static int v = -1;
    if (v < 0) {
        char b[8];
        DWORD n = GetEnvironmentVariableA("W98RW_APITRACE", b, sizeof b);
        v = n && n < sizeof b && b[0] == '1';
    }
    return v;
}

/* Delphi packages (.DPL, .BPL) keep class VMTs and typed constants in
 * their code section and export them as data: a trace thunk in place of
 * such an import breaks the program, so they are never traced. */
static int is_package(struct module *t)
{
    unsigned n = strlen(t->name);
    return n > 4 && t->name[n - 4] == '.' && (t->name[n - 2] | 0x20) == 'p' && (t->name[n - 1] | 0x20) == 'l' &&
           ((t->name[n - 3] | 0x20) == 'd' || (t->name[n - 3] | 0x20) == 'b');
}

static int in_code(struct module *t, u32 a)
{
    if (is_package(t))
        return 0;
    IMAGE_NT_HEADERS32 *nt = nt_of(t->base);
    IMAGE_SECTION_HEADER *s = IMAGE_FIRST_SECTION(nt);
    for (u32 i = 0; i < nt->FileHeader.NumberOfSections; i++, s++)
        if (a - t->base >= s->VirtualAddress && a - t->base < s->VirtualAddress + s->Misc.VirtualSize)
            return (s->Characteristics & IMAGE_SCN_MEM_EXECUTE) != 0;
    return 0;
}

static u32 trace_thunk(struct module *t, u32 a, const char *fn, u32 ord)
{
    struct trace_thunk *k = HeapAlloc(GetProcessHeap(), 0, sizeof *k);
    if (!k)
        return a;
    k->target = a;
    k->dll = t->name;
    k->fn = fn;
    k->ord = ord;
    k->code[0] = 0x68;                          /* push k */
    *(u32 *)(k->code + 1) = (u32)k;
    k->code[5] = 0xE8;                          /* call api_trace */
    *(u32 *)(k->code + 6) = (u32)api_trace - (u32)(k->code + 10);
    k->code[10] = 0xFF;                         /* jmp [k->target] */
    k->code[11] = 0x25;
    *(u32 *)(k->code + 12) = (u32)&k->target;
    return (u32)k->code;
}

static int bind_imports(struct module *m, DWORD *err)
{
    IMAGE_NT_HEADERS32 *nt = nt_of(m->base);
    IMAGE_DATA_DIRECTORY *dd = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    int reusable = m->image_owner != NULL;
    if (!dd->VirtualAddress) {
        m->image_bound = reusable;
        return 1;
    }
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
        t->pinned = 1;
        /* The other process already filled this IAT. Still load the
         * dependencies here, but don't treat resolved addresses as RVAs
         * when OriginalFirstThunk is absent. */
        if (m->image_bound)
            continue;
        if (!t->shared)
            reusable = 0;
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
                if (fn) {
                    if (!stub_word(t->name, fn))     /* a soft stub logs when it is called */
                        note("W32RUN: %s: %s!%s is missing\r\n", m->name, t->name, fn);
                } else
                    note("W32RUN: %s: %s!#%u is missing\r\n", m->name, t->name, *ilt & 0xFFFF);
                if (lax)
                    a = missing_stub(m, t->name, fn, *ilt & 0xFFFF);
                if (!a) {
                    *err = ERROR_PROC_NOT_FOUND;
                    ok = 0;
                }
            } else if (!m->shared && api_tracing() && in_code(t, a))
                a = trace_thunk(t, a, fn, *ilt & 0xFFFF);
            if (a < SHARED_ARENA)
                reusable = 0;
            *iat = a;
        }
    }
    m->image_bound = reusable && ok;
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
    /* the header keeps the file's ImageBase, as on Windows 98: packed DLLs
     * (MechWarrior 2's ANET2.DLL) relocate their unpacked code by the
     * module handle minus this field, and do nothing when it is 0 */
}

/* ------------------------------------------- program files kept in memory
 *
 * A program that is started a second time is likely to be started again:
 * from that start on, what the loader reads of its file stays in shared
 * memory, and later starts read nothing from the disk. A copy is used only
 * while the file has the size and the time it had, and only for files
 * named by a full path. All copies together take at most 1/32 of the
 * memory; the one used longest ago goes first. Files on the kernel's own
 * drives are not kept: their pages come from the file when touched
 * (paged(), kernel/fmap.c), through the kernel's disk cache. */
#define IMG_SLOTS 4
struct img {
    char path[128];
    u32 size, time;             /* of the file: bytes, DOS date << 16 | time */
    u8 *data;                   /* NULL: seen once, nothing kept yet */
    u32 handle, seq;
};
static struct img imgs[IMG_SLOTS];
static u32 img_seq;

/* An open program file: the DOS handle, or the copy in memory */
struct src {
    int h;                      /* -1: closed, or mem is used */
    u32 dpos, pos, size;        /* where DOS is, where we read next */
    const u8 *mem;              /* the copy to read from */
    u8 *keep;                   /* the copy being made */
    u32 keep_h;
    struct img *im;
#ifdef K32_LOADER_TRACE
    /* Per open file: another load can run while DllMain sleeps.
     * Explicit f_read calls only. Page-ins and cache misses are counted
     * in the kernel, and a copy from s->mem does not read a file. */
    u32 trace, reads, bytes, read_pit;
#endif
};

static void img_drop(struct img *im)
{
    if (im->data)
        dpmi_free(im->handle);
    im->data = NULL;
}

/* room for a copy of size bytes: 0 if that is more than the cache may take */
static int img_room(struct img *im, u32 size)
{
    static u32 budget;
    if (!budget) {
        MEMORYSTATUS ms;
        GlobalMemoryStatus(&ms);
        budget = ms.dwTotalPhys / 32;
    }
    if (size > budget)
        return 0;
    for (;;) {
        u32 total = size;
        struct img *old = NULL;
        for (struct img *i = imgs; i < imgs + IMG_SLOTS; i++)
            if (i->data && i != im) {
                total += i->size;
                if (!old || i->seq < old->seq)
                    old = i;
            }
        if (total <= budget)
            return 1;
        img_drop(old);
    }
}

static int full_path(const char *p)
{
    if (!p[0] || p[1] != ':' || p[2] != '\\' || strlen(p) >= sizeof imgs[0].path)
        return 0;
    for (p += 2; *p; p++)
        if (*p == '/' || (*p == '\\' && (p[1] == '.' || p[1] == '\\')))
            return 0;
    return 1;
}

static void src_close(struct src *s, int ok)
{
    if (s->h >= 0)
        f_close(s->h);
    s->h = -1;
    if (s->keep) {
        if (ok && !s->im->data) {
            s->im->data = s->keep;
            s->im->handle = s->keep_h;
        } else
            dpmi_free(s->keep_h);
        s->keep = NULL;
    }
}

static int src_open(struct src *s, const char *path)
{
    memset(s, 0, sizeof *s);
#ifdef K32_LOADER_TRACE
    s->trace = !stricmp_(path, "C:\\WAITDLL.DLL");
#endif
    s->h = f_open(path);
    if (s->h < 0)
        return 0;
    if (s->h >= KH || !full_path(path))
        return 1;                   /* the kernel's file: its pages come from it (paged()) */
    u32 time, size;
    if (f_stat(s->h, &size, &time))
        return 1;
    s->size = size;
    s->dpos = s->h >= KH ? 0 : size;    /* DOS's is at the end now, the kernel's did not move */
    struct img *im = NULL, *old = imgs;
    for (struct img *i = imgs; i < imgs + IMG_SLOTS; i++) {
        if (!stricmp_(i->path, path))
            im = i;
        if (i->seq < old->seq)
            old = i;
    }
    if (im && (im->size != s->size || im->time != time)) {
        img_drop(im);           /* another file by now */
        old = im;
        im = NULL;
    }
    if (!im) {                  /* the first time: only remember it */
        img_drop(old);
        strcpy_(old->path, path);
        old->size = s->size;
        old->time = time;
        old->seq = ++img_seq;
        return 1;
    }
    im->seq = ++img_seq;
    s->im = im;
    if (im->data) {
        s->mem = im->data;
        f_close(s->h);
        s->h = -1;
    } else if (s->size && img_room(im, s->size)) {
        s->keep = shared_alloc(s->size, &s->keep_h);
    }
    return 1;
}

/* reads n bytes at s->pos to dst; returns bytes read */
static u32 src_read(struct src *s, void *dst, u32 n)
{
    if (s->mem) {
        u32 left = s->pos < s->size ? s->size - s->pos : 0;
        if (n > left)
            n = left;
        memcpy(dst, s->mem + s->pos, n);
        s->pos += n;
        return n;
    }
    if (s->dpos != s->pos && f_seek(s->h, s->pos))
        return 0;
#ifdef K32_LOADER_TRACE
    u32 start = s->trace ? (u32)k32_counts() : 0;
#endif
    u32 got = f_read(s->h, dst, n);
#ifdef K32_LOADER_TRACE
    if (s->trace) {
        s->read_pit += (u32)k32_counts() - start;
        s->reads++;
        s->bytes += got;
    }
#endif
    if (s->keep && s->pos + got <= s->size)
        memcpy(s->keep + s->pos, dst, got);
    s->pos += got;
    s->dpos = s->pos;
    return got;
}

/* The first 4096 bytes of the file being loaded, and the file CreateProcess
 * has looked at (pe_probe): it stays open with its headers read, so the
 * loader does not find and open it again. */
static u8 hdr0[4096];
static u8 *hdr = hdr0;
static u32 hdr_cap = sizeof hdr0;
static struct src probe = { .h = -1 };
static int probe_on;
static int probe_slow;              /* the disk was needed for it */
static u32 probe_n;
static char probe_path[MAX_PATH];

void pe_probe_end(void)
{
    if (probe_on)
        src_close(&probe, 0);
    probe_on = 0;
}

static int pe_headers(u32 n)
{
    IMAGE_DOS_HEADER *mz = (IMAGE_DOS_HEADER *)hdr;
    if (n < 512 || mz->e_magic != IMAGE_DOS_SIGNATURE || (u32)mz->e_lfanew > n - sizeof(IMAGE_NT_HEADERS32))
        return 0;
    IMAGE_NT_HEADERS32 *nt = (IMAGE_NT_HEADERS32 *)(hdr + mz->e_lfanew);
    return nt->Signature == IMAGE_NT_SIGNATURE;
}

/* Reads the start of the file into hdr: 4096 bytes, or up to the PE
 * headers and room for the section table when the DOS stub in front of
 * them is bigger (Dungeon Keeper's SETUP.EXE has its PE header at 2AB8h).
 * Returns the bytes in hdr. */
static u32 read_hdr(struct src *f)
{
    u32 n = src_read(f, hdr, hdr_cap);
    IMAGE_DOS_HEADER *mz = (IMAGE_DOS_HEADER *)hdr;
    if (n < sizeof *mz || mz->e_magic != IMAGE_DOS_SIGNATURE)
        return n;
    u32 o = (u32)mz->e_lfanew, need = o + 4096;
    if (o + sizeof(IMAGE_NT_HEADERS32) <= n || o < sizeof *mz || o > 0x100000 ||
        (f->size && o + sizeof(IMAGE_NT_HEADERS32) > f->size))
        return n;
    if (need > hdr_cap) {
        /* from the shared arena, not the process heap: that one would
         * take the address the program is about to be loaded at */
        u8 *b = HeapAlloc(W98RW_SharedHeap(), 0, need);
        if (!b)
            return n;
        if (hdr != hdr0)
            HeapFree(W98RW_SharedHeap(), 0, hdr);
        hdr = b;
        hdr_cap = need;
    }
    f->pos = 0;
    return src_read(f, hdr, need);
}

/* What path is: 0 no file, 1 a PE image (it stays open for the pe_load of
 * the same path that follows, or until pe_probe_end), 2 another file */
int pe_probe(const char *path)
{
    pe_probe_end();
    u32 t = k32_ms();
    if (strlen(path) >= sizeof probe_path || !src_open(&probe, path))
        return 0;
    probe_n = read_hdr(&probe);
    probe_slow = k32_ms() - t > 1;
    if (!pe_headers(probe_n)) {
        src_close(&probe, 0);
        return 2;
    }
    strcpy_(probe_path, path);
    probe_on = 1;
    return 1;
}

/* X:\DIR\NAME in plain upper-case ASCII without . and .. is what DOS
 * (INT 21h/60h) would make of it too */
static int canonical(const char *p)
{
    if (!((p[0] >= 'A' && p[0] <= 'Z') && p[1] == ':' && p[2] == '\\'))
        return 0;
    for (p += 2; *p; p++) {
        u8 c = (u8)*p;
        if (c >= 0x80 || c < 0x21 || c == '/' || c == '*' || c == '?' || (c >= 'a' && c <= 'z') ||
            (c == '\\' && (p[1] == '.' || p[1] == '\\' || !p[1])))
            return 0;
    }
    return 1;
}

/* The image's pages come from its file when first touched (kernel/fmap.c,
 * vendor API 306h): a file on one of the kernel's drives, with sections on
 * page boundaries. The headers' page and each section's pages are handed
 * to the kernel; pages past a section's data read as zero, as the loader
 * leaves them. 1 if that was done (else the loader reads the file). */
int pe_file_pages(void)
{
    static int on = -1;
    if (on < 0) {
        char v[8];
        DWORD k = GetEnvironmentVariableA("W98RW_FILEPAGES", v, sizeof v);
        on = !(k && k < sizeof v && (!stricmp_(v, "OFF") || !stricmp_(v, "0")));   /* docs/SETTINGS.md */
    }
    return on;
}

/* An image on a CD: only sections above CD_READ are paged. A smaller one
 * is read at once, as the seek would take as long as the data; so a program
 * needs its disc for less later on, and one whose disc is bad is refused
 * here. The same goes for the directories that the loader itself reads. */
#define CD_READ 0x40000u

static u32 sect_len(const IMAGE_SECTION_HEADER *x)
{
    return x->Misc.VirtualSize && x->SizeOfRawData > x->Misc.VirtualSize ? x->Misc.VirtualSize : x->SizeOfRawData;
}

static int on_cd(const struct src *f) { return f->h - KH >= 0x8000; }   /* IFSMgr's handles (kernel/ifsmgr.c) */

static int touch(u32 a, u32 n)
{
    for (u32 p = a & ~0xFFFu; p < a + n; p += 4096)
        if (IsBadReadPtr((void *)p, 1))
            return 0;
    return 1;
}

/* the directories the loader follows, of a paged image on a CD */
static int touch_dirs(u32 base, u32 size, IMAGE_NT_HEADERS32 *nt)
{
    static const u8 dirs[] = { IMAGE_DIRECTORY_ENTRY_EXPORT, IMAGE_DIRECTORY_ENTRY_IMPORT, IMAGE_DIRECTORY_ENTRY_TLS,
                               IMAGE_DIRECTORY_ENTRY_IAT };
    for (u32 i = 0; i < sizeof dirs; i++) {
        const IMAGE_DATA_DIRECTORY *d = &nt->OptionalHeader.DataDirectory[dirs[i]];
        if (dirs[i] < nt->OptionalHeader.NumberOfRvaAndSizes && d->VirtualAddress && d->VirtualAddress < size &&
            d->Size <= size - d->VirtualAddress && !touch(base + d->VirtualAddress, d->Size))
            return 0;
    }
    return 1;
}

static int paged(struct src *f, u32 base, u32 size, IMAGE_NT_HEADERS32 *nt, u32 hsize)
{
    if (!pe_file_pages() || f->h < KH || f->mem || nt->OptionalHeader.SectionAlignment < 4096 ||
        (nt->OptionalHeader.SectionAlignment & 0xFFF))
        return 0;
    IMAGE_SECTION_HEADER *s = IMAGE_FIRST_SECTION(nt);
    u32 n = nt->FileHeader.NumberOfSections;
    for (u32 i = 0; i < n; i++)
        if ((s[i].VirtualAddress & 0xFFF) || s[i].VirtualAddress < hsize || s[i].VirtualAddress >= size)
            return 0;
    int cd = on_cd(f);
    if (cd) {
        u32 big = 0;
        for (u32 i = 0; i < n; i++)
            big |= sect_len(&s[i]) > CD_READ;
        if (!big || base != nt->OptionalHeader.ImageBase)
            return 0;                       /* relocation touches every page */
    }
    u32 h = ((u32)f->h - KH) | 0x80000000u;
    for (u32 i = 0; i <= n; i++) {
        u32 va, len, pos, end = size;
        if (!i) {
            va = 0;
            pos = 0;
            len = hsize;
        } else {
            const IMAGE_SECTION_HEADER *x = &s[i - 1];
            va = x->VirtualAddress;
            pos = x->PointerToRawData;
            len = sect_len(x);
            if (cd && len <= CD_READ)
                continue;                   /* load_file reads it */
        }
        for (u32 j = 0; j < n; j++)         /* up to the next section */
            if (s[j].VirtualAddress > va && s[j].VirtualAddress < end)
                end = s[j].VirtualAddress;
        if (!len || (i && !pos) || (cd && !i))
            continue;                       /* no data: zero pages, as committed */
        if (len > end - va)
            len = end - va;
        u32 b = base + va, c = (len + 4095) / 4096, d = h, si = pos, di = len;
        if (k32_vcall(W98RW_FMAP_MAP, &b, &c, &d, &si, &di))
            return 0;                       /* the pages handed over so far stay the file's */
    }
    return cd ? 2 : 1;                      /* 2: load_file reads the headers and the small sections */
}

/* On Windows 98 a high DLL whose writable sections are all SHARED
 * relocates high. Its writable data survive until the last process
 * unloads it, but LoadLibrary, DllMain and FreeLibrary are per process.
 * See docs/cleanroom/win16-display.md. */
static int shared_data(IMAGE_NT_HEADERS32 *nt, u32 n)
{
    if (!(nt->FileHeader.Characteristics & IMAGE_FILE_DLL) || nt->OptionalHeader.ImageBase < 0x80000000u)
        return 0;
    IMAGE_SECTION_HEADER *s = IMAGE_FIRST_SECTION(nt);
    u32 off = (u8 *)s - hdr, count = nt->FileHeader.NumberOfSections;
    if (off > n || count > (n - off) / sizeof *s)
        return 0;
    int writable = 0;
    for (u32 i = 0; i < count; i++) {
        if (!(s[i].Characteristics & IMAGE_SCN_MEM_WRITE))
            continue;
        if (!(s[i].Characteristics & IMAGE_SCN_MEM_SHARED))
            return 0;
        writable = 1;
    }
    return writable;
}

/* Only these records, not the process's whole private module list,
 * are visible from another address space. */
static struct module *images;

static void image_link(struct module *m)
{
    m->image_owner = cur;
    m->image_next = images;
    images = m;
}

/* The global idle hooks, like the pages, go with the last mapping. */
static void release_image(struct module *m)
{
    if (m->image_owner) {
        struct module **p = &images;
        while (*p != m)
            p = &(*p)->image_next;
        *p = m->image_next;
        for (struct module *other = images; other; other = other->image_next)
            if (other->base == m->base)
                return;
    }
    idle_hooks_forget(m->base, m->size);
    dpmi_free(m->handle);
}

static struct module *load_file(const char *path, DWORD *err)
{
    struct src f;
    u32 n;
#ifdef K32_LOADER_TRACE
    /* WAITPROB loads its private DLL by absolute path. The PIT runs at
     * 1193182 Hz even on a 486 without a TSC. Time through mapping and
     * relocation, before binding imports or entering DllMain. */
    u32 start = !stricmp_(path, "C:\\WAITDLL.DLL") ? (u32)k32_counts() : 0;
#endif
    if (probe_on && !stricmp_(path, probe_path)) {
        f = probe;
        n = probe_n;
        probe_on = 0;
    } else {
        pe_probe_end();         /* its headers are about to be overwritten */
        if (!src_open(&f, path)) {
            *err = ERROR_FILE_NOT_FOUND;
            return NULL;
        }
        n = read_hdr(&f);
    }
    *err = ERROR_BAD_EXE_FORMAT;
    IMAGE_DOS_HEADER *mz = (IMAGE_DOS_HEADER *)hdr;
    IMAGE_NT_HEADERS32 *nt = (IMAGE_NT_HEADERS32 *)(hdr + mz->e_lfanew);
    if (!pe_headers(n) || nt->FileHeader.Machine != IMAGE_FILE_MACHINE_I386 ||
        nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC) {
        src_close(&f, 0);
        return NULL;
    }
    u32 size = nt->OptionalHeader.SizeOfImage, hsize = nt->OptionalHeader.SizeOfHeaders;
    int relocs = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC].VirtualAddress &&
                 !(nt->FileHeader.Characteristics & IMAGE_FILE_RELOCS_STRIPPED);
    u32 handle, want = nt->OptionalHeader.ImageBase;
    int image = (relocs || want >= SHARED_ARENA) && shared_data(nt, n);
    if (image) {
        for (struct module *v = images; v; v = v->image_next) {
            if (!v->image_bound || v->size != size || stricmp_(v->path, path))
                continue;
            struct module *m = HeapAlloc(W98RW_SharedHeap(), 0, sizeof *m);
            if (!m) {
                *err = ERROR_NOT_ENOUGH_MEMORY;
                src_close(&f, 0);
                return NULL;
            }
            *m = *v;
            m->name = base_of(m->path);
            m->path_at = m->path;
            m->attached = m->attach_seq = m->pinned = 0;
            m->refs = 1;
            image_link(m);
            m->next = cur->mods;
            cur->mods = m;
            src_close(&f, 0);
            return m;
        }
    }
    u32 base = image && want < SHARED_ARENA ? 0 : dpmi_alloc(want, size, &handle);
    if (!base && relocs)
        base = image ? (u32)shared_alloc(size, &handle) : dpmi_alloc(0, size, &handle);
    if (!base) {
        dbg("k32: %s: no memory at %x (%u bytes)\n", path, nt->OptionalHeader.ImageBase, size);
        *err = ERROR_NOT_ENOUGH_MEMORY;
        src_close(&f, 0);
        return NULL;
    }
    int pg = paged(&f, base, size, nt, hsize);
    if (pg != 1)
        memcpy((void *)base, hdr, hsize < n ? hsize : n);
    nt = nt_of(base);
    IMAGE_SECTION_HEADER *s = IMAGE_FIRST_SECTION(nt);
    for (u32 i = 0; pg != 1 && i < nt->FileHeader.NumberOfSections; i++, s++) {
        u32 len = sect_len(s);
        if (!len || !s->PointerToRawData || (pg && len > CD_READ))
            continue;
        f.pos = s->PointerToRawData;
        if (s->VirtualAddress + len > size || src_read(&f, (void *)(base + s->VirtualAddress), len) != len) {
            src_close(&f, 0);
            dpmi_free(handle);
            return NULL;
        }
    }
    if (pg == 2 && !touch_dirs(base, size, nt)) {
        src_close(&f, 0);
        dpmi_free(handle);
        return NULL;
    }
    src_close(&f, 1);
    if (base != nt->OptionalHeader.ImageBase)
        relocate(base, nt);
#ifdef K32_LOADER_TRACE
    if (f.trace) {
        u32 elapsed = (u32)k32_counts() - start;
        klog("LOADTRACE map tid=%u paged=%d reads=%u bytes=%u read_pit=%u map_pit=%u\r\n",
             k32_self()->tid, pg, f.reads, f.bytes, f.read_pit, elapsed);
    }
#endif
    int shared = base >= SHARED_ARENA && !image;
    struct module *m = HeapAlloc(shared || image ? W98RW_SharedHeap() : GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *m);
    if (!m) {
        dpmi_free(handle);
        *err = ERROR_NOT_ENOUGH_MEMORY;
        return NULL;
    }
    m->shared = shared;
    m->handle = handle;
    m->base = base;
    m->size = size;
    m->entry = nt->OptionalHeader.AddressOfEntryPoint ? base + nt->OptionalHeader.AddressOfEntryPoint : 0;
    m->is_dll = (nt->FileHeader.Characteristics & IMAGE_FILE_DLL) != 0;
    m->refs = 1;
    /* the full path, from DOS (INT 21h/60h) unless it is one already */
    struct rm r = { 0 };
    u32 pl = strlen(path);
    if (pl < sizeof m->path && canonical(path)) {
        strcpy_(m->path, path);
    } else {
        static char sh[260];
        if (lfn_short(path, sh, sizeof sh)) {
            const char *lb = base_of(path);
            if (strlen(lb) < sizeof m->lname)
                strcpy_(m->lname, lb);
            path = sh;
            pl = strlen(path);
        }
        memcpy(xb, path, pl + 1);
        r.eax = 0x6000;
        r.esi = xb_off(xb);
        r.edi = xb_off(xb + 256);
        if (!dos(&r) && strlen((char *)xb + 256) < sizeof m->path)
            strcpy_(m->path, (char *)xb + 256);
        else
            strcpy_(m->path, path);
    }
    m->name = base_of(m->path);
    m->path_at = m->path;
    if (image)
        image_link(m);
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

/* the directory part of path (up to and with its last '\\') is dir */
static int in_dir(const char *path, const char *dir)
{
    u32 n = (u32)(base_of(path) - path);
    if (!n || n != strlen(dir))
        return 0;
    for (u32 i = 0; i < n; i++) {
        char a = path[i], b = dir[i];
        if (a >= 'a' && a <= 'z')
            a -= 32;
        if (b >= 'a' && b <= 'z')
            b -= 32;
        if (a == '/')
            a = '\\';
        if (a != b)
            return 0;
    }
    return 1;
}

/* The i-th place where module name is looked for: 1 its path in p, 0 no
 * such place, -1 there are no more. exe: the program's path, or NULL.
 *
 * The program's folder, KERNEL32's (the Windows folder), the system
 * folder (where DirectX and what installers share sit, as in Windows),
 * the name as it is.
 * Our own DLLs in the Windows folder stand for the system folder's
 * copies of the same names, which installers put there: a program in
 * the system folder (REGSVR32) looks there last, and a DLL named by its
 * path in the system folder is ours when we have one
 * (docs/REGSVR32.md). */
#define PLACE_MAX 160
static int place(const char *name, const char *exe, int i, char *p)
{
    char sys[MAX_PATH];
    const char *bn = base_of(name), *win = (const char *)boot.k32path, *d = NULL;
    if (i > 3)
        return -1;
    if (i == 3) {
        if (strlen(name) >= PLACE_MAX)
            return 0;
        strcpy_(p, name);
        return 1;
    }
    if (bn != name && i != 1)
        return 0;
    UINT sn = i == 1 && bn == name ? 0 : GetSystemDirectoryA(sys, sizeof sys - 2);
    if (sn && sn < sizeof sys - 2) {
        sys[sn] = '\\';
        sys[sn + 1] = 0;
    } else
        sys[0] = 0;
    if (bn != name) {                   /* a path was given */
        const char *x = bn + strlen(bn);
        if (!(x - bn > 4 && !stricmp_(x - 4, ".EXE")) && sys[0] && in_dir(name, sys))
            d = win;
    } else if (i == 0) {
        d = exe && !(sys[0] && in_dir(exe, sys)) ? exe : NULL;
    } else {
        d = i == 1 ? win : sys;
    }
    if (!d || !d[0])
        return 0;
    u32 n = (u32)(base_of(d) - d);
    if (n + strlen(bn) + 1 > PLACE_MAX)
        return 0;
    memcpy(p, d, n);
    strcpy_(p + n, bn);
    return 1;
}

static struct module *find_and_load(const char *name, DWORD *err)
{
    char p[PLACE_MAX];
    for (int i = 0, k; (k = place(name, exe_mod ? exe_mod->path : NULL, i, p)) >= 0; i++) {
        if (!k && i < 3)
            continue;
        struct module *m = load_file(k ? p : name, err);
        if (m || *err != ERROR_FILE_NOT_FOUND)
            return m;
    }
    return NULL;
}

/* ------------------------------------------- the disk before the load
 *
 * The loader itself never lets others run while it waits for the disk:
 * half linked modules, the header buffer and the loader lock must not be
 * found by them. So what it is about to read (the headers, the imports,
 * the relocations and what they touch, of the module and of the modules
 * it imports) is brought into the kernel's disk cache first, before the
 * lock is taken and with nothing changed. Those reads may let others run
 * (KIO_MAYWAIT). They hold no handle, module or buffer but the caller's
 * stack, so a thread that ends meanwhile leaves nothing behind; whatever
 * changes meanwhile, the load looks at everything again. A failure here
 * is not one: the load finds out itself. */
#define AHEAD_CHUNK 0x8000
#define AHEAD_TABLES 0x4000             /* of the tables at once */
#define AHEAD_SEEN_MS 1000
#define AHEAD_DEPTH 4                   /* imports of imports of ... */
#define AHEAD_MOVED 0x40000             /* a relocated image: at most this much of it, and of its table */

/* n bytes from pos on into the cache, or n into buf (and 4 KiB into the
 * cache). *cold set if the disk was needed */
static u32 peek(const char *full, u32 pos, void *buf, u32 n, int *cold)
{
    u32 b = 6, c = n, d = pos, si = (u32)full, di = (u32)buf;
    if (k32_vcall(W98RW_FS_PATH | KIO_MAYWAIT, &b, &c, &d, &si, &di))
        return 0;
    *cold |= d;
    return c;
}

struct ahead {
    char full[KIO_PATH];                /* as the kernel wants it */
    int cold;                           /* some of it was not in the cache */
    u32 nsec, hsize;
    struct { u32 va, len, pos; } sec[16];
};

/* The file bytes from rva on: how many there are in its section, *pos where */
static u32 at_rva(const struct ahead *a, u32 rva, u32 *pos)
{
    for (u32 i = 0; i < a->nsec; i++)
        if (rva >= a->sec[i].va && rva - a->sec[i].va < a->sec[i].len) {
            *pos = a->sec[i].pos + rva - a->sec[i].va;
            return a->sec[i].len - (rva - a->sec[i].va);
        }
    if (rva < a->hsize) {
        *pos = rva;
        return a->hsize - rva;
    }
    return 0;
}

static void peek_all(struct ahead *a, u32 pos, u32 n)
{
    while (n) {
        u32 k = n < AHEAD_CHUNK ? n : AHEAD_CHUNK;
        if (peek(a->full, pos, NULL, k, &a->cold) < k)
            return;
        pos += k;
        n -= k;
    }
}

/* GDI32, in a call the program's own code made, before it holds or changes
 * anything: n bytes of a file from pos on come into the disk cache, others
 * may run meanwhile. Nothing while this process's loader is at work. */
EXPORT void WINAPI W98RW_FileAhead(const char *path, DWORD pos, DWORD n)
{
    struct ahead a;
    a.cold = 0;
    if (k32_have_vendor() && !cur->loader.OwningThread && kio_path(path, a.full))
        peek_all(&a, pos, n);
}

static void peek_rva(struct ahead *a, u32 rva, u32 n)
{
    u32 pos, have = at_rva(a, rva, &pos);
    if (have)
        peek_all(a, pos, n < have ? n : have);
}

static int range_free(u32 base, u32 size)
{
    MEMORY_BASIC_INFORMATION mi;
    return VirtualQuery((LPCVOID)base, &mi, sizeof mi) && mi.State == MEM_FREE && mi.RegionSize >= size;
}

/* The import table and the names after it, the addresses to bind and the
 * exports: mostly next to each other in the file, then one request */
static void peek_tables(struct ahead *a, const IMAGE_DATA_DIRECTORY *dir)
{
    static const u8 what[3] = { IMAGE_DIRECTORY_ENTRY_IMPORT, IMAGE_DIRECTORY_ENTRY_IAT, IMAGE_DIRECTORY_ENTRY_EXPORT };
    u32 at[3], pos;
    for (int i = 0; i < 3; i++)
        at[i] = dir[what[i]].VirtualAddress ? dir[what[i]].VirtualAddress & ~0xFFFu : ~0u;
    for (int k = 0; k < 3; k++) {
        u32 lo = at[0] < at[1] ? at[0] : at[1];
        lo = at[2] < lo ? at[2] : lo;
        if (lo == ~0u)
            return;
        if (at_rva(a, lo, &pos))
            peek_all(a, pos, AHEAD_TABLES);
        for (int i = 0; i < 3; i++)
            if (at[i] - lo < AHEAD_TABLES)
                at[i] = ~0u;
    }
}

/* one file: its headers and what the loader touches. 1 if it is a PE file,
 * *imports the RVA of its import table or 0 */
static __attribute__((noinline)) int ahead_file(struct ahead *a, const char *path, u32 *imports)
{
    u8 h[1024];
    if (!kio_path(path, a->full))
        return 0;
    a->cold = 0;
    if (peek(a->full, 0, h, sizeof h, &a->cold) != sizeof h)
        return 0;
    const IMAGE_DOS_HEADER *mz = (const IMAGE_DOS_HEADER *)h;
    const IMAGE_NT_HEADERS32 *nt = (const IMAGE_NT_HEADERS32 *)(h + mz->e_lfanew);
    if (mz->e_magic != IMAGE_DOS_SIGNATURE || (u32)mz->e_lfanew > sizeof h - sizeof *nt ||
        nt->Signature != IMAGE_NT_SIGNATURE || nt->FileHeader.Machine != IMAGE_FILE_MACHINE_I386)
        return 0;
    const IMAGE_OPTIONAL_HEADER32 *o = &nt->OptionalHeader;
    const IMAGE_SECTION_HEADER *s = IMAGE_FIRST_SECTION(nt);
    a->hsize = o->SizeOfHeaders;
    a->nsec = 0;
    for (u32 i = 0; i < nt->FileHeader.NumberOfSections && i < 16 && (const u8 *)(s + i + 1) <= h + sizeof h; i++) {
        if (!s[i].PointerToRawData || !s[i].SizeOfRawData)
            continue;
        a->sec[a->nsec].va = s[i].VirtualAddress;
        a->sec[a->nsec].len = s[i].SizeOfRawData;
        a->sec[a->nsec++].pos = s[i].PointerToRawData;
    }
    const IMAGE_DATA_DIRECTORY *dir = o->DataDirectory, *rel = &dir[IMAGE_DIRECTORY_ENTRY_BASERELOC];
    *imports = dir[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    if (rel->VirtualAddress && !range_free(o->ImageBase, o->SizeOfImage)) {
        peek_rva(a, rel->VirtualAddress, rel->Size < AHEAD_MOVED ? rel->Size : AHEAD_MOVED);
        u32 left = AHEAD_MOVED;
        for (u32 i = 0; i < a->nsec && left; i++) {
            u32 n = a->sec[i].len < left ? a->sec[i].len : left;
            peek_all(a, a->sec[i].pos, n);
            left -= n;
        }
    }
    peek_tables(a, dir);
    if (o->AddressOfEntryPoint && o->ImageBase >= SHARED_ARENA)     /* its DllMain's faults do not wait */
        peek_rva(a, o->AddressOfEntryPoint & ~0xFFFu, AHEAD_CHUNK);
    return 1;
}

static void ahead_name(const char *name, const char *exe, int depth, int cold)
{
    struct ahead a;
    u32 imports = 0;
    char p[PLACE_MAX];
    int found = 0;
    for (int i = 0, k; !found && (k = place(name, exe, i, p)) >= 0; i++)
        found = k && ahead_file(&a, p, &imports);
    /* All in the cache: so is what it imports, most likely (what is
     * started or loaded again and again must not pay for looking). cold: a
     * program whose headers CreateProcess has just had to read. */
    if (!found || !imports || !(a.cold | cold) || depth >= AHEAD_DEPTH)
        return;
    IMAGE_IMPORT_DESCRIPTOR d[8];
    for (u32 i = 0; i < 64; i++) {
        u32 pos;
        if (!(i % 8)) {
            u32 n = at_rva(&a, imports + i * sizeof *d, &pos);
            memset(d, 0, sizeof d);
            if (n)
                peek(a.full, pos, d, n < sizeof d ? n : sizeof d, &a.cold);
        }
        if (!d[i % 8].Name)
            return;
        char dll[64];
        u32 n = at_rva(&a, d[i % 8].Name, &pos), l = 0;
        n = n ? peek(a.full, pos, dll, n < sizeof dll ? n : sizeof dll, &a.cold) : 0;
        while (l < n && dll[l])
            l++;
        if (l && l < n && !mod_by_name(dll))
            ahead_name(dll, exe, depth + 1, 0);
    }
}

/* name is about to be loaded by a caller who may let others run (exe: the
 * program's path). Nothing if the loader is at work: this process's
 * modules may be half linked then, and its lock would be held meanwhile. */
void pe_ahead(const char *name, const char *exe)
{
    char n[PLACE_MAX];
    if (!k32_have_vendor() || !pe_file_pages() || cur->loader.OwningThread || strlen(name) + 5 > sizeof n ||
        mod_by_name(name))
        return;
    /* looked at a moment ago (a program that loads and frees a DLL again
     * and again): still in the cache; if not, the load reads it itself */
    static struct { u32 hash, at; } seen[4];
    static u32 turn;
    u32 hash = 5381, now = k32_ms();
    for (const char *p = name; *p; p++)
        hash = hash * 33 + (u8)*p;
    for (int i = 0; i < 4; i++)
        if (seen[i].hash == hash && now - seen[i].at < AHEAD_SEEN_MS)
            return;
    strcpy_(n, name);
    const char *dot = base_of(n);
    while (*dot && *dot != '.')
        dot++;
    if (!*dot)
        strcpy_(n + strlen(n), ".DLL");
    ahead_name(n, exe, 0, probe_on && probe_slow && !stricmp_(name, probe_path));
    u32 k = turn++ & 3;
    seen[k].hash = hash;
    seen[k].at = k32_ms();
}

typedef BOOL (WINAPI *dllmain_t)(HINSTANCE, DWORD, LPVOID);

/* DllMain's lpReserved on attach is non-NULL for the DLLs a program loads
 * when it starts and NULL for LoadLibrary. Programs depend on it: Diablo's
 * STORM.DLL builds a second key table over its MPQ one when it is NULL. */
#define ATTACH_RESERVED ((LPVOID)(u32)(cur->static_load != 0))

/* A shared DLL is attached once while any process uses it: when the last
 * one ends it is detached (GDI32 gives the screen back), and attached again
 * when a process needs it later.
 *
 * A process that finds a shared DLL already loaded uses the shared DLLs
 * it imports too, first, as a fresh load would: otherwise they could have
 * been detached by the end of their last user while the DLL itself stays
 * loaded. COMCTL32 was: the process that last used it ended, its classes
 * went, and the next LoadLibrary("SHELL32") (which imports it) found
 * SHELL32 loaded and attached nothing, so SysAnimate32 was missing for
 * every later program (Wine's comctl32 animate test in a full run).
 *
 * A DLL this process uses past the room in its list is counted for good:
 * it stays attached, rather than being detached under the process. */
static int use_shared_depth(struct module *m, DWORD *err, int depth)
{
    if (m == k32_mod)
        return 1;
    for (u32 i = 0; i < cur->nuses; i++)
        if (cur->uses[i] == m)
            return 1;
    if (depth > 32)                     /* a cycle while the list is full */
        return 1;
    if (cur->nuses < sizeof cur->uses / sizeof cur->uses[0])
        cur->uses[cur->nuses++] = m;
    else if (m->users > 0x40000000)
        return 1;                       /* counted for good already */
    else
        m->users += 0x40000000;         /* never reaches 0 again */
    m->users++;
    dbg_dll_load(m);
    IMAGE_NT_HEADERS32 *nt = nt_of(m->base);
    IMAGE_DATA_DIRECTORY *dd = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (dd->VirtualAddress)
        for (IMAGE_IMPORT_DESCRIPTOR *d = (IMAGE_IMPORT_DESCRIPTOR *)(m->base + dd->VirtualAddress); d->Name; d++) {
            struct module *t = mod_by_name((const char *)(m->base + d->Name));
            if (t && t->shared && t != m && !use_shared_depth(t, err, depth + 1))
                return 0;
        }
    if (!m->attached && m->is_dll && m->entry) {
        if (!((dllmain_t)m->entry)((HINSTANCE)m->base, DLL_PROCESS_ATTACH, ATTACH_RESERVED)) {
            *err = ERROR_DLL_INIT_FAILED;
            return 0;
        }
        m->attached = 1;
    }
    return 1;
}

static int use_shared(struct module *m, DWORD *err)
{
    return use_shared_depth(m, err, 0);
}

void pe_release_shared(struct proc *p)
{
    /* ended before its loader took the open file (pe_ahead waits) */
    if (probe_on && !stricmp_(probe_path, p->path))
        pe_probe_end();
    while (p->nuses) {
        struct module *m = p->uses[--p->nuses];
        if (--m->users <= 0 && m->attached && m->entry) {
            m->users = 0;
            m->attached = 0;
            ((dllmain_t)m->entry)((HINSTANCE)m->base, DLL_PROCESS_DETACH, NULL);
        }
    }
    /* Private DllMain notifications have already run on normal exit.
     * A terminated process may not even have its address space here. */
    for (struct module *m = images, *next; m; m = next) {
        next = m->image_next;
        if (m->image_owner == p) {
            release_image(m);
            HeapFree(W98RW_SharedHeap(), 0, m);
        }
    }
}

/* this process no longer uses shared module m */
static void unuse_shared(struct module *m)
{
    for (u32 i = 0; i < cur->nuses; i++)
        if (cur->uses[i] == m) {
            cur->uses[i] = cur->uses[--cur->nuses];
            if (m->users)
                m->users--;
            dbg_dll_unload(m);
            return;
        }
}

/* m leaves the module lists and its memory is freed */
static void mod_drop(struct module *m)
{
    for (struct module **pp = m->shared ? &shared_mods : &cur->mods; *pp; pp = &(*pp)->next)
        if (*pp == m) {
            *pp = m->next;
            break;
        }
    if (m->shared)
        unuse_shared(m);
    else
        dbg_dll_unload(m);
    if (exe_mod == m)
        exe_mod = NULL;
    dbg("k32: %s unloaded\n", m->name);
    release_image(m);
    HeapFree(m->shared || m->image_owner ? W98RW_SharedHeap() : GetProcessHeap(), 0, m);
}

static void mod_detach(struct module *m)
{
    if (m->attached && m->is_dll && m->entry) {
        m->attached = 0;
#ifdef K32_LOADER_TRACE
        int trace = !stricmp_(m->path, "C:\\WAITDLL.DLL");
        u32 start = trace ? (u32)k32_counts() : 0;
#endif
        ((dllmain_t)m->entry)((HINSTANCE)m->base, DLL_PROCESS_DETACH, NULL);
#ifdef K32_LOADER_TRACE
        if (trace)
            klog("LOADTRACE detach tid=%u callback_pit=%u\r\n", k32_self()->tid, (u32)k32_counts() - start);
#endif
    }
}

/* A load has failed: every module that came with it (the ones newer than
 * the list heads were before it) is detached and dropped, the newest
 * first, so nothing half loaded stays to be found by the next
 * LoadLibrary of the same name. */
static void load_undo(struct module *own_was, struct module *shared_was)
{
    while (cur->mods && cur->mods != own_was) {
        mod_detach(cur->mods);
        mod_drop(cur->mods);
    }
    /* shared ones only if no other process has taken any of them
     * meanwhile: one that stays may import the others */
    for (struct module *m = shared_mods; m && m != shared_was; m = m->next) {
        int ours = 0;
        for (u32 i = 0; i < cur->nuses; i++)
            ours |= cur->uses[i] == m;
        if (m->users > (ours ? 1 : 0))
            return;
    }
    for (struct module *m = shared_mods, *next; m && m != shared_was; m = next) {
        next = m->next;
        mod_detach(m);
        mod_drop(m);
    }
}

/* FreeLibrary on a DLL of the process that only LoadLibrary holds */
int pe_unload(struct module *m)
{
    if (m->shared || !m->is_dll || m->pinned || m == exe_mod)
        return 0;
    if (--m->refs > 0)
        return 0;
    mod_detach(m);
    mod_drop(m);
    return 1;
}

struct module *pe_load(const char *name, DWORD *err)
{
    /* trailing blanks are no part of a file name (DOS drops them): the
     * module "KERNEL32   " is KERNEL32, not another copy of its file */
    char trimmed[MAX_PATH];
    u32 len = strlen(name);
    if (len && name[len - 1] == ' ' && len < sizeof trimmed) {
        while (len && name[len - 1] == ' ')
            len--;
        memcpy(trimmed, name, len);
        trimmed[len] = 0;
        name = trimmed;
    }
    struct module *m = mod_by_name(name);
    if (m) {
        if (m->shared && !use_shared(m, err)) {
            unuse_shared(m);
            return NULL;
        }
        m->refs++;
        return m;
    }
    struct module *own_was = cur->mods, *shared_was = shared_mods;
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
    if (!exe_mod && !m->is_dll) {
        if (!exe_tls_template(m)) {
            *err = ERROR_BAD_EXE_FORMAT;
            load_undo(own_was, shared_was);
            return NULL;
        }
        exe_mod = m;
        const IMAGE_OPTIONAL_HEADER32 *oh = &nt_of(m->base)->OptionalHeader;
        cur->version = MAKELONG(oh->MinorSubsystemVersion, oh->MajorSubsystemVersion);
        cur->console = oh->Subsystem == IMAGE_SUBSYSTEM_WINDOWS_CUI;
        dbg_process_start(m);           /* a debugger hears of the process first */
    } else if (!m->shared) {
        dbg_dll_load(m);                /* shared ones when the process takes them (use_shared) */
    }
    if (!bind_imports(m, err)) {
        if (!*err || *err == ERROR_FILE_NOT_FOUND)
            *err = ERROR_DLL_NOT_FOUND;
        load_undo(own_was, shared_was);
        return NULL;
    }
    if (m->shared) {
        if (!use_shared(m, err)) {
            dbg("k32: %s: DllMain failed\n", m->name);
            load_undo(own_was, shared_was);
            return NULL;
        }
    } else if (m->is_dll && m->entry) {
#ifdef K32_LOADER_TRACE
        int trace = !stricmp_(m->path, "C:\\WAITDLL.DLL");
        u32 start = trace ? (u32)k32_counts() : 0;
#endif
        if (!((dllmain_t)m->entry)((HINSTANCE)m->base, DLL_PROCESS_ATTACH, ATTACH_RESERVED)) {
            dbg("k32: %s: DllMain failed\n", m->name);
            *err = ERROR_DLL_INIT_FAILED;
            load_undo(own_was, shared_was);
            return NULL;
        }
#ifdef K32_LOADER_TRACE
        if (trace)
            klog("LOADTRACE attach tid=%u callback_pit=%u\r\n", k32_self()->tid, (u32)k32_counts() - start);
#endif
        m->attached = 1;
        static u32 seq;
        m->attach_seq = ++seq;
    }
    return m;
}

/* Private hardware modules have no DllMain, import only KERNEL32 and
 * return a table of callbacks into shared code. A failed probe must give
 * its pages back immediately. FreeLibrary keeps ordinary shared DLLs. */
EXPORT const void *WINAPI W98RW_LoadDriver(const char *file, const char *entry,
                                         const void *host, void *request)
{
    typedef const void *(__cdecl *init_fn)(const void *, void *);
    char path[MAX_PATH];
    DWORD err = 0;
    const char *win = (const char *)boot.k32path;
    u32 n = (u32)(base_of(win) - win);
    if (!n || n + sizeof "DRIVERS\\" + strlen(file) > sizeof path)
        return NULL;
    memcpy(path, win, n);
    strcpy_(path + n, "DRIVERS\\");
    strcpy_(path + n + sizeof "DRIVERS\\" - 1, file);

    EnterCriticalSection(&cur->loader);
    const void *result = NULL;
    struct module *m = mod_by_name(path);
    int fresh = !m;
    if (fresh)
        m = load_file(path, &err);
    if (m && m->shared && m->is_dll && !m->entry && !stricmp_(m->path, path) &&
        (!fresh || bind_imports(m, &err))) {
        init_fn init = (init_fn)pe_export(m, entry, 0);
        if (init)
            result = init(host, request);
    }
    if (fresh && m && !result)
        mod_drop(m);
    LeaveCriticalSection(&cur->loader);
    return result;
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
    self.path_at = self.path;
    self.shared = 1;
    self.next = shared_mods;
    shared_mods = k32_mod = &self;
}
