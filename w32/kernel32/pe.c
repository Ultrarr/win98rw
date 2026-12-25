/* KERNEL32.DLL for win98rw: the PE loader (programs and DLLs).
 *
 * A module goes to its image base when that range is free, otherwise
 * anywhere with its base relocations applied. Imports are bound by name
 * or ordinal. Which file a name stands for: "names" below.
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

/* a name without an extension gets .DLL */
static void add_dll(char *n)
{
    const char *dot = path_base(n);
    while (*dot && *dot != '.')
        dot++;
    if (!*dot)
        strcpy_(n + strlen(n), ".DLL");
}

struct module *mod_first(void)
{
    return cur->mods ? cur->mods : shared_mods;
}

struct module *mod_next(struct module *m)
{
    return m->next ? m->next : m->shared ? NULL : shared_mods;
}

/* --------------------------------------------------------------- names
 *
 * As Windows 98 SE does it (docs/testing/win32.md, "DLLs of the same name"):
 * - A path names one file. It is that module if this very file is loaded,
 *   and is loaded otherwise, whatever else has the same name.
 * - A name without a path is the module of that name which the process
 *   loaded last, else a system DLL that any process has loaded, else what
 *   place() finds.
 * The imports of our own system DLLs, and what they ask for themselves, are
 * system DLLs first: one copy of them serves all processes. */

static int is_named(const struct module *m, const char *b)
{
    return name_match(m->name, b) || (m->lname[0] && name_match(m->lname, b));
}

static u32 load_seq;

/* the place of the shared module m in cur->uses, -1: not there */
static int use_of(const struct module *m)
{
    int i = (int)cur->nuses;
    while (--i >= 0 && cur->uses[i] != m) { }
    return i;
}

/* where the records of m and what belongs to it are */
static HANDLE mod_heap(const struct module *m)
{
    return m->shared || m->image_owner ? W98RW_SharedHeap() : GetProcessHeap();
}

/* The references of the process to m, and of these the imports. NULL: not
 * counted, m stays (KERNEL32, a DLL past the room in cur->uses). */
static int *refs_of(struct module *m, int **imp)
{
    if (!m->shared) {
        *imp = &m->imp;
        return &m->refs;
    }
    int i = use_of(m);
    if (i < 0)
        return NULL;
    *imp = &cur->use[i].imp;
    return &cur->use[i].refs;
}

/* a reference less, but at least so many are left */
static void drop_ref(struct module *m, int left)
{
    int *imp, *refs = refs_of(m, &imp);
    if (refs && *refs > left)
        --*refs;
}

/* the reference just taken is an import */
static void to_import(struct module *m)
{
    int *imp;
    if (refs_of(m, &imp))
        ++*imp;
}

struct module *mod_by_name(const char *name)
{
    const char *b = path_base(name);
    struct module *m = cur->mods;       /* the newest is the first */
    while (m && !is_named(m, b))
        m = m->next;
    u32 seq = m ? m->seq : 0;
    for (u32 i = 0; i < cur->nuses; i++)
        if (cur->use[i].refs && cur->use[i].seq > seq && is_named(cur->uses[i], b)) {
            m = cur->uses[i];
            seq = cur->use[i].seq;
        }
    return m ? m : k32_mod && is_named(k32_mod, b) ? k32_mod : NULL;
}

struct module *mod_shared(const char *name)
{
    const char *b = path_base(name);
    for (struct module *m = shared_mods; m; m = m->next)
        if (m->sys && is_named(m, b))
            return m;
    return NULL;
}

/* the module a name without a path stands for. ours: for one of our own
 * system DLLs, never a program's DLL while there may be a system one */
static struct module *loaded(const char *b, int ours)
{
    struct module *m = ours ? mod_shared(b) : mod_by_name(b);
    if (!ours)
        return m ? m : mod_shared(b);
    for (struct module *o = m ? NULL : cur->mods; o && !m; o = o->next)
        if (o->sys && is_named(o, b))
            m = o;
    return m;
}

/* whose code is at at: 2 one of our own system DLLs, 1 another DLL of the
 * system folder, 0 a program's (struct module's sys) */
int pe_sys_code(u32 at)
{
    if (at < 0x60000000u || at >= SHARED_ARENA)     /* below the bases of our DLLs; the shared arena */
        return at >= SHARED_ARENA ? 2 : 0;
    for (struct module *m = cur->mods; m; m = m->next)
        if (at - m->base < m->size)
            return m->sys;
    return 0;
}

/* every part of the path is an 8.3 name */
static int all_83(const char *p)
{
    u32 n = 0, dot = 0;
    for (; *p; p++) {
        if (*p == '\\' || *p == ':')
            n = dot = 0;
        else if (*p == '.') {
            if (dot++)
                return 0;
            n = 0;
        } else if (*p == ' ' || ++n > (dot ? 3u : 8u))
            return 0;
    }
    return 1;
}

/* The loaded module of the file full (a full path): this process's; with
 * any also those it has freed and the shared ones of other processes */
static struct module *mod_by_path(const char *full, int any)
{
    char sh[260];                       /* the modules' own paths are 8.3 */
    if (!all_83(full) && lfn_short(full, sh, sizeof sh))
        full = sh;
    for (struct module *m = cur->mods; m; m = m->next)
        if (!stricmp_(m->path, full))
            return m;
    for (u32 i = 0; i < cur->nuses; i++)
        if ((cur->use[i].refs || any) && !stricmp_(cur->uses[i]->path, full))
            return cur->uses[i];
    if (k32_mod && !stricmp_(k32_mod->path, full))
        return k32_mod;
    for (struct module *m = any ? shared_mods : NULL; m; m = m->next)
        if (!stricmp_(m->path, full))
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
    if (k == KIO_SHARED)
        return -2;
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

/* The first four characters at s as a number that sorts as they do. Not
 * across the end of a page: what is there may not be ours. */
static inline __attribute__((always_inline)) int first4(const char *s, u32 *v)
{
    if (((u32)s & 0xFFF) > 0xFFC)
        return 0;
    __asm__("bswap %0" : "=r"(*v) : "0"(*(const u32 *)s));
    return 1;
}

/* the place of name among the n sorted names of the exports, ~0: not there */
static __attribute__((optimize("O2"))) u32 find_name(u32 base, const u32 *names, u32 n, const char *name)
{
    u32 lo = 0, hi = n, key = 0, v;
    int keyed = name[0] && name[1] && name[2] && name[3];   /* else what follows the 0 would count */
    for (int i = 0; keyed && i < 4; i++)
        key = key << 8 | (u8)name[i];
    while (lo < hi) {
        u32 mid = (lo + hi) / 2;
        const char *b = (const char *)(base + names[mid]), *a = name;
        if (keyed && first4(b, &v)) {       /* a program start looks up hundreds */
            if (v != key) {
                if (key < v) hi = mid; else lo = mid + 1;
                continue;
            }
            a += 4, b += 4;
        }
        while (*a && *a == *b)
            a++, b++;
        if (*a == *b)
            return mid;
        if ((u8)*a < (u8)*b) hi = mid; else lo = mid + 1;
    }
    return ~0u;
}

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
        u32 at = find_name(m->base, names, ed->NumberOfNames, name);
        if (at != ~0u)
            idx = ords[at];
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
        struct module *t = pe_load_as(dll, &err, m->shared || m->sys == 2, NULL);
        if (t) {
            t->pinned = 1;              /* and visible: one reference stays */
            drop_ref(t, 1);
        }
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
    const char *p = path_base(dll);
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


/* dir: where the program's own DLLs are looked for */
static int bind_imports(struct module *m, DWORD *err, const char *dir)
{
    IMAGE_NT_HEADERS32 *nt = nt_of(m->base);
    IMAGE_DATA_DIRECTORY *dd = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    int reusable = m->image_owner != NULL;
    if (!dd->VirtualAddress) {
        m->image_bound = reusable;
        return 1;
    }
    int ok = 1;                         /* report every missing import */
    int lax = !env_is("W98RW_IMPORTS", "strict");
    IMAGE_IMPORT_DESCRIPTOR *first = (IMAGE_IMPORT_DESCRIPTOR *)(m->base + dd->VirtualAddress);
    u32 n = 0;
    if (!m->shared) {                   /* what goes when this module does */
        while (first[n].Name)
            n++;
        m->deps = n ? HeapAlloc(mod_heap(m), HEAP_ZERO_MEMORY, n * sizeof *m->deps) : NULL;
        m->ndeps = m->deps ? n : 0;
    }
    for (IMAGE_IMPORT_DESCRIPTOR *d = first; d->Name; d++) {
        const char *dll = (const char *)(m->base + d->Name);
        struct module *t = pe_load_as(dll, err, m->shared || m->sys == 2, dir);
        if (!t) {
            note("W32RUN: %s needs %s (error %u)\r\n", m->name, dll, (unsigned)*err);
            return 0;
        }
        /* a shared DLL's imports are counted when a process starts to use
         * it (use_shared), a DLL that imports from itself holds nothing */
        if (m->shared || t == m)
            drop_ref(t, 0);
        else {
            to_import(t);
            if ((u32)(d - first) < m->ndeps)
                m->deps[d - first] = t;
        }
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
            const char *fn = *ilt & IMAGE_ORDINAL_FLAG32 ? NULL : (const char *)(m->base + *ilt + 2);
            u32 a = pe_export(t, fn, *ilt & 0xFFFF);
            if (!a) {
                if (fn) {
                    if (!stub_word(t->name, fn))     /* a soft stub logs when it is called */
                        note("W32RUN: %s: %s!%s is missing\r\n", m->name, t->name, fn);
                } else
                    note("W32RUN: %s: %s!#%u is missing\r\n", m->name, t->name, *ilt & 0xFFFF);
                /* a DLL of a system DLL's name, loaded by its path, gets
                 * its own imports of that name from itself: Windows 98
                 * refuses it so */
                if (t == m) {
                    *err = ERROR_GEN_FAILURE;
                    return 0;
                }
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
    s->dpos = size;                     /* DOS's is at the end now */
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
        return probe.h == -2 && strlen(path) < sizeof probe_path ? 3 : 0;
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

/* CreateProcess's reads ahead (pe_look_ahead) went to the disk for the file
 * that pe_probe has found in the cache */
void pe_probe_cold(void) { probe_slow = 1; }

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
    if (on < 0)                         /* docs/SETTINGS.md */
        on = !env_is("W98RW_FILEPAGES", "OFF") && !env_is("W98RW_FILEPAGES", "0");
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
    u32 h = (u32)f->h - KH, by = kio_reader(h);
    int cd = (by & W98RW_INFO_CD) != 0;
    if (cd) {
        u32 big = 0;
        for (u32 i = 0; i < n; i++)
            big |= sect_len(&s[i]) > CD_READ;
        if (!big || base != nt->OptionalHeader.ImageBase)
            return 0;                       /* relocation touches every page */
    }
    h |= 0x80000000u;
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
        /* A VxD's file system reads all of it now: at a later touch it may
         * be at work itself. The pages still hold the file, as others do. */
        if ((by & W98RW_INFO_FSD) && !touch(base + va, len))
            return 0;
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

/* The image h (shared writable sections) stays when its last process ends,
 * with its data, for a 16-bit DLL that has loaded it: that one stays too and
 * counts on what it has set up there. On Windows 98 SE the process that
 * loaded the display driver never ends. A module of nobody's holds it. */
EXPORT void WINAPI W98RW_KeepImage(HMODULE h)
{
    static struct proc nobody;
    struct module *mine = NULL;
    for (struct module *m = images; m; m = m->image_next)
        if (m->base == (u32)h) {
            if (m->image_owner == &nobody)
                return;
            mine = m;
        }
    struct module *k = mine && mine->image_bound ? HeapAlloc(W98RW_SharedHeap(), 0, sizeof *k) : NULL;
    if (!k)
        return;
    *k = *mine;
    k->ndeps = 0;
    k->deps = NULL;
    image_link(k);
    k->image_owner = &nobody;
}

/* The full path of an existing file, from DOS (INT 21h/60h) unless it is
 * one already; its long name into lname if DOS has another. */
static void full_path_of(const char *path, char out[128], char lname[48])
{
    lname[0] = 0;
    u32 pl = strlen(path);
    if (pl < 128 && canonical(path) && all_83(path)) {
        strcpy_(out, path);
        return;
    }
    static char sh[260];
    struct rm r = { 0 };
    if (lfn_short(path, sh, sizeof sh)) {
        const char *lb = path_base(path);
        if (strlen(lb) < 48)
            strcpy_(lname, lb);
        path = sh;
        pl = strlen(path);
    }
    memcpy(xb, path, pl + 1);
    r.eax = 0x6000;
    r.esi = xb_off(xb);
    r.edi = xb_off(xb + 256);
    if (!dos(&r) && strlen((char *)xb + 256) < 128)
        path = (char *)xb + 256;
    else if (pl >= 128)
        pl = 127;
    u32 n = strlen(path);
    if (n > 127)
        n = 127;
    memcpy(out, path, n);
    out[n] = 0;
}

static int in_dir(const char *path, const char *dir);

/* its folder: 2 the Windows folder (our own DLLs), 1 the system folder, 0 another */
static u8 in_windows(const char *path)
{
    char d[MAX_PATH];
    const char *win = (const char *)boot.k32path;
    u32 n = (u32)(path_base(win) - win);
    memcpy(d, win, n);
    d[n] = 0;
    if (in_dir(path, d))
        return 2;
    n = GetSystemDirectoryA(d, sizeof d - 1);
    if (!n || n >= sizeof d - 1)
        return 0;
    d[n] = '\\';
    d[n + 1] = 0;
    return in_dir(path, d);
}

/* The module of the file path. *fresh: it was mapped now and has no
 * imports yet; else that file is a module already. */
static struct module *load_file(const char *path, DWORD *err, int *fresh)
{
    static char full[128], lname[48];
    struct src f;
    *fresh = 0;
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
            *err = f.h == -2 ? ERROR_SHARING_VIOLATION : ERROR_FILE_NOT_FOUND;
            return NULL;
        }
        n = read_hdr(&f);
    }
    full_path_of(path, full, lname);
    struct module *m = mod_by_path(full, 1);
    if (m) {
        src_close(&f, 0);
        return m;
    }
    *fresh = 1;
    *err = ERROR_BAD_EXE_FORMAT;
    IMAGE_DOS_HEADER *mz = (IMAGE_DOS_HEADER *)hdr;
    IMAGE_NT_HEADERS32 *nt = (IMAGE_NT_HEADERS32 *)(hdr + mz->e_lfanew);
    if (!pe_headers(n) || nt->FileHeader.Machine != IMAGE_FILE_MACHINE_I386 ||
        nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC)
        goto bad;
    u32 size = nt->OptionalHeader.SizeOfImage, hsize = nt->OptionalHeader.SizeOfHeaders;
    int relocs = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC].VirtualAddress &&
                 !(nt->FileHeader.Characteristics & IMAGE_FILE_RELOCS_STRIPPED);
    u32 handle, want = nt->OptionalHeader.ImageBase;
    int image = (relocs || want >= SHARED_ARENA) && shared_data(nt, n);
    if (image) {
        for (struct module *v = images; v; v = v->image_next) {
            if (!v->image_bound || v->size != size || stricmp_(v->path, full))
                continue;
            m = HeapAlloc(W98RW_SharedHeap(), 0, sizeof *m);
            if (!m)
                goto no_memory;
            *m = *v;
            m->name = path_base(m->path);
            m->path_at = m->path;
            m->attached = m->attach_seq = m->pinned = m->drop = m->imp = 0;
            m->refs = 1;
            m->ndeps = 0;
            m->deps = NULL;
            m->seq = ++load_seq;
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
        goto no_memory;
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
        if (s->VirtualAddress + len > size || src_read(&f, (void *)(base + s->VirtualAddress), len) != len)
            goto bad_pages;
    }
    if (pg == 2 && !touch_dirs(base, size, nt))
        goto bad_pages;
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
    m = HeapAlloc(shared || image ? W98RW_SharedHeap() : GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *m);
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
    strcpy_(m->path, full);
    strcpy_(m->lname, lname);
    m->sys = in_windows(full);
    m->seq = ++load_seq;
    m->name = path_base(m->path);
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
    dbg("k32: %s at %x, %u bytes\n", m->path, base, size);
    return m;
bad_pages:
    dpmi_free(handle);
bad:
    src_close(&f, 0);
    return NULL;
no_memory:
    *err = ERROR_NOT_ENOUGH_MEMORY;
    goto bad;
}

/* the directory part of path (up to and with its last '\\') is dir */
static int in_dir(const char *path, const char *dir)
{
    u32 n = (u32)(path_base(path) - path);
    if (!n || n != strlen(dir))
        return 0;
    for (u32 i = 0; i < n; i++) {
        char a = path[i] == '/' ? '\\' : upper(path[i]);
        if (a != upper(dir[i]))
            return 0;
    }
    return 1;
}

/* The names every program gets from the Windows or the system folder, also
 * when it has its own copy: Windows 98 SE's KnownDLLs (its registry, all of
 * them *.DLL but WINSPOOL.DRV). Others, DDRAW, DSOUND, MSVCRT or WSOCK32
 * among them, are the program's own if it has them. */
static int known_dll(const char *b)
{
    static const char names[] =
        "ADVAPI32\0CHOOSUSR\0COMCTL32\0COMDLG32\0CRTDLL\0DIGSIG\0GDI32\0KERNEL32\0LINKINFO\0LZ32\0"
        "MFC30\0MFC40\0MFCANS32\0MFCUIA32\0MPR\0MPRSERV\0MSAB32\0MSNET32\0MSNP32\0MSPWL32\0MSSHRUI\0"
        "MSVCRT20\0MSVCRT40\0NETAPI32\0NETBIOS\0NTDLL\0NWAB32\0NWNET32\0NWNP32\0OLE32\0OLEAUT32\0"
        "OLECLI32\0OLEDLG\0OLESVR32\0OLETHK32\0RASAPI32\0RICHED32\0RPCRT4\0RSABASE\0SHELL32\0"
        "SHLWAPI\0SHSCRAP\0SVRAPI\0SYNCUI\0TAPI32\0UMDM32\0URL\0USER32\0VERSION\0WININET\0WINMM\0"
        "WINNT\0WINTRUST\0WOW32\0";
    for (const char *k = names; *k; k += strlen(k) + 1)
        if ((*b | 0x20) == (*k | 0x20) && name_match(k, b))
            return 1;
    return !stricmp_(b, "WINSPOOL.DRV");
}

/* a name to look for */
struct want {
    const char *name;
    const char *exe;                    /* the program's path or NULL: its folder comes first */
    int first;                          /* the Windows and the system folder come before that */
};

/* The i-th place where w's name is looked for: 1 its path in p, 0 no
 * such place, -1 there are no more.
 *
 * A name without a path, as in Windows 98 SE: the program's folder, the
 * current one, the system's; PATH is the last (find_and_load). Two things
 * are ours: the Windows folder, where our own DLLs are, comes before the
 * system folder, where installers put copies of the same names, and a
 * program in the system folder (REGSVR32), or one whose current folder it
 * is, does not get those copies first (docs/REGSVR32.md).
 *
 * With a path only that file, except that a DLL named in the system folder
 * is ours when we have one. */
#define PLACE_MAX 160
static int place(const struct want *w, int i, char *p)
{
    char sys[MAX_PATH], cwd[100];
    const char *bn = path_base(w->name), *win = (const char *)boot.k32path, *d = NULL;
    if (i > 3)
        return -1;
    UINT sn = GetSystemDirectoryA(sys, sizeof sys - 2);
    if (sn && sn < sizeof sys - 2) {
        sys[sn] = '\\';
        sys[sn + 1] = 0;
    } else
        sys[0] = 0;
    if (bn != w->name) {
        const char *x = bn + strlen(bn);
        if (i == 0) {
            if (x - bn > 4 && !stricmp_(x - 4, ".EXE"))
                return 0;
            d = sys[0] && in_dir(w->name, sys) ? win : NULL;
        } else if (i == 1 && strlen(w->name) < PLACE_MAX) {
            strcpy_(p, w->name);
            return 1;
        }
    } else {
        int at = w->first ? i ^ 2 : i;  /* 0 program, 1 current, 2 Windows, 3 system */
        if (at == 0) {
            d = w->exe && !(sys[0] && in_dir(w->exe, sys)) ? w->exe : NULL;
        } else if (at == 1) {
            if (!cur->cwd[0]) {
                cwd_sync();
                if (!cur->cwd[0])
                    cwd_read(cur);
            }
            u32 l = strlen(cur->cwd);
            if (!l || l + 2 > sizeof cwd)
                return 0;
            memcpy(cwd, cur->cwd, l + 1);
            if (cwd[l - 1] != '\\') {
                cwd[l] = '\\';
                cwd[l + 1] = 0;
            }
            if (!(sys[0] && in_dir(sys, cwd)) && !in_dir(win, cwd) && !(w->exe && in_dir(w->exe, cwd)))
                d = cwd;
        } else
            d = at == 2 ? win : sys;
    }
    if (!d || !d[0])
        return 0;
    u32 n = (u32)(path_base(d) - d);
    if (n + strlen(bn) + 1 > PLACE_MAX)
        return 0;
    memcpy(p, d, n);
    strcpy_(p + n, bn);
    if (all_83(p))                      /* then it is DOS's own form of it (canonical) */
        for (; *p; p++)
            *p = upper(*p);
    return 1;
}

static struct module *find_and_load(const struct want *w, DWORD *err, int *fresh)
{
    char p[PLACE_MAX];
    *err = ERROR_FILE_NOT_FOUND;
    for (int i = 0, k; (k = place(w, i, p)) >= 0; i++) {
        struct module *m = k ? load_file(p, err, fresh) : NULL;
        if (m || *err != ERROR_FILE_NOT_FOUND)
            return m;
    }
    if (path_base(w->name) != w->name)    /* longer than place() has room for */
        return strlen(w->name) < PLACE_MAX ? NULL : load_file(w->name, err, fresh);
    static char path[1024], found[MAX_PATH];
    DWORD n = GetEnvironmentVariableA("PATH", path, sizeof path);
    n = n && n < sizeof path ? SearchPathA(path, w->name, NULL, sizeof found, found, NULL) : 0;
    return n && n < sizeof found ? load_file(found, err, fresh) : NULL;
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

#define COLD 1u                         /* the disk was needed */
#define ON_CD 2u                        /* the file is on a CD */

/* n bytes from pos on into the cache, or n into buf (and 4 KiB into the
 * cache). COLD and ON_CD are added to *cold */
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
    int cold;                           /* COLD: some of it was not in the cache; ON_CD */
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

/* GDI32 and others (w32/lib/ahead.h), in a call the program's own code made, before it holds or changes
 * anything: n bytes of a file from pos on come into the disk cache, others
 * may run meanwhile. Nothing while this process's loader is at work. */
EXPORT void WINAPI W98RW_FileAhead(const char *path, DWORD pos, DWORD n)
{
    struct ahead a;
    a.cold = 0;
    if (k32_have_vendor() && !cur->loader.OwningThread && kio_path(path, a.full))
        peek_all(&a, pos, n);
}

/* What pe_probe reads of path, brought into the cache: 0 no such file, 1 it was
 * all there, 2 the disk was needed. Others may run meanwhile. */
int pe_look_ahead(const char *path)
{
    char full[KIO_PATH];
    int cold = 0;
    if (!k32_have_vendor() || cur->loader.OwningThread || !kio_path(path, full) ||
        !peek(full, 0, NULL, sizeof hdr0, &cold))
        return 0;
    return cold & COLD ? 2 : 1;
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

/* Of an image on a CD the loader reads the sections up to CD_READ at once,
 * and all of them if none is larger or it has to be moved (paged()) */
static void peek_cd(struct ahead *a, int whole)
{
    MEMORYSTATUS ms;
    GlobalMemoryStatus(&ms);
    u32 big = 0, left = ms.dwTotalPhys / 32;    /* the cache (kernel/bcache.c) */
    left = left < 0x20000 ? 0x20000 : left > 0x200000 ? 0x200000 : left;
    left -= left / 4;                   /* our choice: the rest stays for others */
    for (u32 i = 0; i < a->nsec; i++)
        big |= a->sec[i].len > CD_READ;
    for (u32 i = 0; i < a->nsec && left; i++) {
        u32 n = a->sec[i].len < left ? a->sec[i].len : left;
        if (big && !whole && a->sec[i].len > CD_READ)
            continue;
        peek_all(a, a->sec[i].pos, n);
        left -= n;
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
    if (ROOM_WANTED(o->SizeOfImage) && o->SizeOfImage < 0x80000000u)
        make_room(o->SizeOfImage);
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
    int moved = rel->VirtualAddress && !range_free(o->ImageBase, o->SizeOfImage);
    if (a->cold & ON_CD) {
        peek_cd(a, moved);
    } else if (moved) {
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

static void ahead_name(const char *name, const char *exe, int ours, int depth, int cold)
{
    struct ahead a;
    u32 imports = 0;
    char p[PLACE_MAX];
    int found = 0;
    struct want w = { name, exe, ours || known_dll(name) };
    for (int i = 0, k; !found && (k = place(&w, i, p)) >= 0; i++)
        found = k && ahead_file(&a, p, &imports);
    /* All in the cache: so is what it imports, most likely (what is
     * started or loaded again and again must not pay for looking). cold: a
     * program whose headers CreateProcess has just had to read. */
    if (!found || !imports || !((a.cold & COLD) | cold) || depth >= AHEAD_DEPTH)
        return;
    IMAGE_IMPORT_DESCRIPTOR d[8];
    ours = in_windows(p) == 2;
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
        if (l && l < n && !loaded(dll, ours))
            ahead_name(dll, exe, ours, depth + 1, 0);
    }
}

/* name is about to be loaded by a caller who may let others run (exe: the
 * program's path, or that of the DLL whose folder is searched instead). Nothing if the loader is at work: this process's
 * modules may be half linked then, and its lock would be held meanwhile. */
void pe_ahead(const char *name, const char *exe)
{
    char n[PLACE_MAX];
    if (!k32_have_vendor() || !pe_file_pages() || cur->loader.OwningThread || strlen(name) + 5 > sizeof n ||
        (path_base(name) == name ? loaded(name, 0) : canonical(name) && all_83(name) ? mod_by_path(name, 1) : NULL))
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
    add_dll(n);
    ahead_name(n, exe, 0, 0, probe_on && probe_slow && !stricmp_(name, probe_path));
    u32 k = turn++ & 3;
    seen[k].hash = hash;
    seen[k].at = k32_ms();
}

/* OLE32: what a LoadLibraryEx of name with LOAD_WITH_ALTERED_SEARCH_PATH
 * will read, as LoadLibrary does it for itself; the same conditions as W98RW_FileAhead's */
EXPORT void WINAPI W98RW_LoadAhead(const char *name)
{
    if (!cur->static_load)
        pe_ahead(name, path_base(name) != name ? name : exe_mod ? exe_mod->path : NULL);
}

typedef BOOL (WINAPI *dllmain_t)(HINSTANCE, DWORD, LPVOID);

/* DllMain's lpReserved on attach is non-NULL for the DLLs a program loads
 * when it starts and NULL for LoadLibrary. Programs depend on it: Diablo's
 * STORM.DLL builds a second key table over its MPQ one when it is NULL. */
static BOOL call_dllmain(struct module *m, DWORD why)
{
#ifdef K32_LOADER_TRACE
    int trace = !stricmp_(m->path, "C:\\WAITDLL.DLL");
    u32 start = trace ? (u32)k32_counts() : 0;
#endif
    BOOL ok = ((dllmain_t)m->entry)((HINSTANCE)m->base, why,
                                    why == DLL_PROCESS_ATTACH && cur->static_load ? (LPVOID)1 : NULL);
#ifdef K32_LOADER_TRACE
    if (trace)
        klog("LOADTRACE %s tid=%u callback_pit=%u\r\n", why == DLL_PROCESS_ATTACH ? "attach" : "detach",
             k32_self()->tid, (u32)k32_counts() - start);
#endif
    return ok;
}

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
 * depth > 0: it is an import of another shared DLL. FreeLibrary takes
 * references back, but the DLL stays attached till the process ends.
 *
 * A DLL this process uses past the room in its list is counted for good:
 * it stays attached, rather than being detached under the process. */
static int use_shared_depth(struct module *m, DWORD *err, int depth)
{
    if (m == k32_mod)
        return 1;
    int at = use_of(m);
    if (at >= 0) {
        struct use *u = &cur->use[at];
        if (!u->refs)                   /* freed: it was still attached */
            u->seq = ++load_seq;
        u->refs++;
        u->imp += depth > 0;
        return 1;
    }
    if (depth > 32)                     /* a cycle while the list is full */
        return 1;
    if (cur->nuses < sizeof cur->uses / sizeof cur->uses[0]) {
        cur->use[cur->nuses] = (struct use){ ++load_seq, 1, depth > 0 };
        cur->uses[cur->nuses++] = m;
    } else if (m->users > 0x40000000)
        return 1;                       /* counted for good already */
    else
        m->users += 0x40000000;         /* never reaches 0 again */
    m->users++;
    dbg_dll_load(m);
    IMAGE_NT_HEADERS32 *nt = nt_of(m->base);
    IMAGE_DATA_DIRECTORY *dd = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (dd->VirtualAddress)
        for (IMAGE_IMPORT_DESCRIPTOR *d = (IMAGE_IMPORT_DESCRIPTOR *)(m->base + dd->VirtualAddress); d->Name; d++) {
            struct module *t = loaded((const char *)(m->base + d->Name), 1);
            if (t && t->shared && t != m && !use_shared_depth(t, err, depth + 1))
                return 0;
        }
    if (!m->attached && m->is_dll && m->entry) {
        if (!call_dllmain(m, DLL_PROCESS_ATTACH)) {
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
            call_dllmain(m, DLL_PROCESS_DETACH);
        }
    }
    /* Private DllMain notifications have already run on normal exit.
     * A terminated process may not even have its address space here. */
    for (struct module *m = images, *next; m; m = next) {
        next = m->image_next;
        if (m->image_owner == p) {
            release_image(m);
            if (m->deps)
                HeapFree(W98RW_SharedHeap(), 0, m->deps);
            HeapFree(W98RW_SharedHeap(), 0, m);
        }
    }
}

/* this process no longer uses shared module m */
static void unuse_shared(struct module *m)
{
    int i = use_of(m);
    if (i < 0)
        return;
    cur->uses[i] = cur->uses[--cur->nuses];
    cur->use[i] = cur->use[cur->nuses];
    if (m->users)
        m->users--;
    dbg_dll_unload(m);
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
    for (struct module *o = cur->mods; o; o = o->next)
        for (u32 i = 0; i < o->ndeps; i++)
            if (o->deps[i] == m)
                o->deps[i] = NULL;
    if (m->deps)
        HeapFree(mod_heap(m), 0, m->deps);
    HeapFree(mod_heap(m), 0, m);
}

static void mod_detach(struct module *m)
{
    if (m->attached && m->is_dll && m->entry) {
        m->attached = 0;
        cur->detaching++;
        call_dllmain(m, DLL_PROCESS_DETACH);
        cur->detaching--;
    }
}

/* The process has unloaded the module at base: USER32 drops the window
 * classes it registered, as on Windows 98 SE. */
static void user_module_end(u32 base)
{
    for (struct module *m = shared_mods; m; m = m->next)
        if (!stricmp_(m->name, "USER32.DLL")) {
            u32 fn = pe_export(m, "W98RW_UserModuleEnd", 0);
            if (fn)
                ((void (WINAPI *)(HINSTANCE))fn)((HINSTANCE)base);
            return;
        }
}

/* Nothing holds m any more, a module of the process's own: it is detached
 * and goes, then what only its imports held. */
static void mod_free(struct module *m)
{
    mod_detach(m);
    for (u32 i = m->ndeps; i; i--) {
        struct module *t = m->deps[i - 1];
        int *imp, *refs = t ? refs_of(t, &imp) : NULL;
        m->deps[i - 1] = NULL;
        if (!refs)
            continue;
        if (*imp)
            --*imp;
        if (*refs && !--*refs && !t->shared && !t->pinned)
            mod_free(t);
    }
    u32 base = m->base;
    mod_drop(m);
    user_module_end(base);
}

/* what lost its last reference while a DLL was being detached */
static void drop_freed(void)
{
    struct module *m = cur->detaching ? NULL : cur->mods;
    while (m) {
        int *imp, drop = m->drop && !*refs_of(m, &imp);
        m->drop = 0;
        if (drop) {
            mod_free(m);
            m = cur->mods;              /* the list has changed */
        } else
            m = m->next;
    }
}

/* A load has failed: nothing half loaded stays to be found by the next
 * LoadLibrary of the same name. A shared module stays if another process
 * has taken it meanwhile. */
static void load_undo(struct module *m)
{
    int *imp;
    if (!m->shared) {
        mod_free(m);
        drop_freed();
    } else if (m->users <= (refs_of(m, &imp) ? 1 : 0)) {
        mod_detach(m);
        mod_drop(m);
    }
}

/* The process's references: what its imports hold stays, whatever the
 * program does (Windows 98 SE lets it take that away too, and it crashes).
 * FALSE: it has none. Also when a DLL frees its last one of another DLL
 * while it is detached itself: that DLL stays callable until the detach is
 * over, and until the end when the process ends, as on Windows 98 SE
 * (ATI's Direct3D driver frees its helpers there, and the 16-bit driver
 * calls them once more when the mode is restored). */
BOOL pe_free(struct module *m)
{
    int *imp, *refs = refs_of(m, &imp);
    if (!refs)                          /* not one of its own, or not counted */
        return m == k32_mod || cur->nuses == sizeof cur->uses / sizeof cur->uses[0];
    if (!*refs)
        return FALSE;
    if (m == exe_mod || *refs <= *imp || (m->pinned && *refs == 1))
        return TRUE;
    if (!--*refs) {
        if (!m->shared && cur->detaching) {
            m->drop = 1;
            return FALSE;
        }
        if (!m->shared) {
            mod_free(m);
            drop_freed();
        } else
            user_module_end(m->base);
    }
    return TRUE;
}

/* GetModuleHandle of a name. sys: for code of a system DLL (pe_sys_code),
 * which also sees what only other processes have loaded. */
struct module *pe_find(const char *name, int sys)
{
    const char *b = path_base(name);
    char n[PLACE_MAX];
    if (b == name) {
        struct module *m = sys == 2 ? loaded(b, 1) : NULL;
        if (!m)
            m = sys ? loaded(b, 0) : mod_by_name(b);
        /* a driver of the machine (W98RW_LoadDriver) is no process's own */
        for (struct module *d = m ? NULL : shared_mods; d && !m; d = d->next)
            if (d->driver && is_named(d, b))
                m = d;
        return m;
    }
    /* else a full path, as it stands */
    if (name[1] != ':' || name[2] != '\\' || strlen(name) + 5 > sizeof n)
        return NULL;
    strcpy_(n, name);
    add_dll(n);
    struct want w = { n, NULL, 0 };
    char p[PLACE_MAX];
    struct module *m = place(&w, 0, p) ? mod_by_path(p, 0) : NULL;
    return m ? m : mod_by_path(n, 0);
}

/* The module name stands for, a reference taken: one that is loaded, or
 * else *fresh, its file mapped and nothing more done. */
static __attribute__((noinline)) struct module *load_find(const char *name, DWORD *err, int ours, const char *dir,
                                                          int *fresh)
{
    /* trailing blanks are no part of a file name (DOS drops them): the
     * module "KERNEL32   " is KERNEL32, not another copy of its file */
    char n[MAX_PATH + 4], full[MAX_PATH + 4];
    u32 len = strlen(name);
    *fresh = 0;
    *err = ERROR_FILE_NOT_FOUND;
    while (len && name[len - 1] == ' ')
        len--;
    if (!len || len >= MAX_PATH)
        return NULL;
    memcpy(n, name, len);
    n[len] = 0;
    const char *b = path_base(n), *want = n, *dot = b;
    if (!*b)
        return NULL;
    if (b != n) {
        u32 l = GetFullPathNameA(n, MAX_PATH, full, NULL);
        if (!l || l >= MAX_PATH)
            return NULL;
        /* it takes a dot at the end away, which says "no extension" */
        while (*dot && *dot != '.')
            dot++;
        if (n[len - 1] == '.' && full[l - 1] != '.')
            strcpy_(full + l, ".");
        want = full;
    }
    char *end = (char *)want + strlen(want);
    int open = end[-1] == '.';          /* "NAME.": the file NAME, or NAME.DLL without one */
    if (open)
        *--end = 0;
    else
        add_dll((char *)want);
    for (;;) {
        struct module *m = open || want == full ? NULL : loaded(want, ours);
        if (!m) {
            struct want w = { want, dir ? dir : exe_mod ? exe_mod->path : NULL, want == n && (ours || known_dll(want)) };
            m = find_and_load(&w, err, fresh);
        }
        if (m && !*fresh) {
            if (!m->shared)
                m->refs++;
            else if (!use_shared(m, err)) {
                unuse_shared(m);
                return NULL;
            }
        }
        if (m || !open || *err != ERROR_FILE_NOT_FOUND)
            return m;
        strcpy_(end, ".DLL");
        open = 0;
    }
}

/* ours: for one of our own system DLLs. dir: a path whose folder is
 * searched in place of the program's, or NULL. */
struct module *pe_load_as(const char *name, DWORD *err, int ours, const char *dir)
{
    int fresh;
    struct module *m = load_find(name, err, ours, dir, &fresh);
    if (!m || !fresh)
        return m;
    if (!exe_mod && !m->is_dll) {
        if (!exe_tls_template(m)) {
            *err = ERROR_BAD_EXE_FORMAT;
            load_undo(m);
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
    if (!bind_imports(m, err, dir)) {
        if (!*err || *err == ERROR_FILE_NOT_FOUND)
            *err = ERROR_DLL_NOT_FOUND;
        load_undo(m);
        return NULL;
    }
    if (m->shared) {
        if (!use_shared(m, err)) {
            dbg("k32: %s: DllMain failed\n", m->name);
            load_undo(m);
            return NULL;
        }
    } else if (m->is_dll && m->entry) {
        if (!call_dllmain(m, DLL_PROCESS_ATTACH)) {
            dbg("k32: %s: DllMain failed\n", m->name);
            *err = ERROR_DLL_INIT_FAILED;
            load_undo(m);
            return NULL;
        }
        m->attached = 1;
        static u32 seq;
        m->attach_seq = ++seq;
    }
    return m;
}

struct module *pe_load(const char *name, DWORD *err)
{
    return pe_load_as(name, err, 0, NULL);
}

static int driver_path(const char *file, char path[MAX_PATH])
{
    const char *win = (const char *)boot.k32path;
    u32 n = (u32)(path_base(win) - win);
    if (!n || n + sizeof "DRIVERS\\" + strlen(file) > MAX_PATH)
        return 0;
    memcpy(path, win, n);
    strcpy_(path + n, "DRIVERS\\");
    strcpy_(path + n + sizeof "DRIVERS\\" - 1, file);
    return 1;
}

/* the file W98RW_LoadDriver will read, into the disk cache; the same
 * conditions as W98RW_FileAhead's */
EXPORT void WINAPI W98RW_DriverAhead(const char *file)
{
    char path[MAX_PATH];
    if (driver_path(file, path) && !mod_by_path(path, 1))
        W98RW_FileAhead(path, 0, AHEAD_CHUNK);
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
    if (!driver_path(file, path))
        return NULL;

    EnterCriticalSection(&cur->loader);
    const void *result = NULL;
    struct module *m = mod_by_path(path, 1);
    int fresh = 0;
    if (!m)
        m = load_file(path, &err, &fresh);
    if (m && m->shared && m->is_dll && !m->entry && !stricmp_(m->path, path) &&
        (!fresh || bind_imports(m, &err, NULL))) {
        init_fn init = (init_fn)pe_export(m, entry, 0);
        if (init)
            result = init(host, request);
        m->driver = 1;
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
    self.name = path_base(self.path);
    self.path_at = self.path;
    self.shared = 1;
    self.sys = 2;
    self.next = shared_mods;
    shared_mods = k32_mod = &self;
}
