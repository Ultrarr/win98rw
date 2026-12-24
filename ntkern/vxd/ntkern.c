/* SPDX-License-Identifier: GPL-2.0-or-later
 * NTKERN.VXD: the WDM layer's VxD (docs/WDM.md). The kernel loads it
 * through VXDLDR only when a device has a WDM driver (kernel/ntk.c) and
 * sends it W98RW_NTK_START with the kernel's interface table and the
 * devices, or earlier, with W98RW_NTK_SERVICES, when a VxD links to
 * NTKERN's VxD services (below). It is a loader of PE images for ring 0: it maps NTOSKRNL.EXE
 * and HAL.DLL, the kernel-mode API our WDM layer is made of, and the
 * drivers (.SYS) and their export drivers, relocates them, binds their
 * imports and hands over to NTOSKRNL, which starts the drivers.
 *
 * Images live in physically contiguous kernel memory (the kernel maps all
 * memory at 0xC0000000). They can only be read while the system starts,
 * through DOS (kernel/vmm.c), so every driver is loaded at boot. Names
 * are looked for in SYSTEM32\DRIVERS, SYSTEM and the Windows directory.
 * The PE format is Microsoft's published Portable Executable
 * specification. Our design. */
#include <stdint.h>
#include <stddef.h>
#include "../../kernel/ntkapi.h"
#include "ntkern.h"

typedef uint8_t u8;
typedef uint16_t u16;
typedef unsigned int u32;

const struct ntk_kapi *k;
uint32_t ntkern_result;

#include "../../w32/lib/memfn.h"        /* memcpy, memset, memmove, strlen */

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

static int ieq(const char *a, const char *b)
{
    while (*a && lower(*a) == lower(*b))
        a++, b++;
    return lower(*a) == lower(*b);
}

static void cat(char *d, u32 cap, const char *s)
{
    u32 n = strlen(d);
    while (*s && n + 1 < cap)
        d[n++] = *s++;
    d[n] = 0;
}

static const char *base_name(const char *p)
{
    const char *b = p;
    for (; *p; p++)
        if (*p == '\\' || *p == '/' || *p == ':')
            b = p + 1;
    return b;
}

/* ------------------------------------------------------------ PE format */

#define MZ 0x5A4D
#define PE 0x00004550
#define DIR_EXPORT 0
#define DIR_IMPORT 1
#define DIR_RELOC 5
#define REL_HIGHLOW 3
#define REL_ABSOLUTE 0

struct pe_file { u16 machine, nsect; u32 time, symptr, nsym; u16 optsize, chars; };
struct pe_dir { u32 rva, size; };
struct pe_opt {
    u16 magic; u8 lmaj, lmin; u32 code, idata, udata, entry, bcode, bdata, base, salign, falign;
    u16 osmaj, osmin, imaj, imin, smaj, smin; u32 win32ver, isize, hsize, csum; u16 subsys, dllchars;
    u32 sres, scommit, hres, hcommit, lflags, ndirs;
    struct pe_dir dir[16];
};
struct pe_sect { char name[8]; u32 vsize, va, rawsize, rawptr, relptr, lineptr; u16 nrel, nline; u32 chars; };
struct pe_exp { u32 chars, time; u16 maj, min; u32 name, base, nfunc, nname, funcs, names, ords; };
struct pe_imp { u32 lookup, time, chain, name, iat; };

static struct ntk_module *modules;

static struct pe_opt *opt_of(u32 base)
{
    u32 pe = base + *(u32 *)(base + 0x3C);
    return (struct pe_opt *)(pe + 4 + sizeof(struct pe_file));
}

struct ntk_module *ntk_find_module(const char *name)
{
    for (struct ntk_module *m = modules; m; m = m->next)
        if (ieq(m->name, base_name(name)))
            return m;
    return NULL;
}

struct ntk_module *ntk_module_at(uint32_t addr)
{
    for (struct ntk_module *m = modules; m; m = m->next)
        if (addr >= m->base && addr - m->base < m->size)
            return m;
    return NULL;
}

struct ntk_module *ntk_modules(void) { return modules; }

/* The address of an export by name (or ordinal, for name < 65536);
 * forwarders "DLL.Name" are followed. 0 if there is none. */
uint32_t ntk_export(struct ntk_module *m, const char *name)
{
    struct pe_opt *o = opt_of(m->base);
    if (o->ndirs <= DIR_EXPORT || !o->dir[DIR_EXPORT].rva)
        return 0;
    u32 er = o->dir[DIR_EXPORT].rva, es = o->dir[DIR_EXPORT].size;
    const struct pe_exp *e = (const struct pe_exp *)(m->base + er);
    const u32 *funcs = (const u32 *)(m->base + e->funcs);
    const u32 *names = (const u32 *)(m->base + e->names);
    const u16 *ords = (const u16 *)(m->base + e->ords);
    u32 idx = ~0u;
    if ((uintptr_t)name < 0x10000) {
        idx = (u32)(uintptr_t)name - e->base;
    } else {
        u32 lo = 0, hi = e->nname;          /* the names are sorted */
        while (lo < hi) {
            u32 mid = (lo + hi) / 2;
            const char *a = (const char *)(m->base + names[mid]), *b = name;
            while (*a && *a == *b)
                a++, b++;
            int c = (u8)*a - (u8)*b;
            if (!c) {
                idx = ords[mid];
                break;
            }
            if (c < 0)
                lo = mid + 1;
            else
                hi = mid;
        }
    }
    if (idx >= e->nfunc || !funcs[idx])
        return 0;
    u32 rva = funcs[idx];
    if (rva >= er && rva < er + es) {       /* a forwarder: "MODULE.Name" */
        const char *f = (const char *)(m->base + rva);
        char mod[32];
        u32 i = 0;
        while (f[i] && f[i] != '.' && i < sizeof mod - 5) {
            mod[i] = f[i];
            i++;
        }
        mod[i] = 0;
        if (f[i] != '.')
            return 0;
        static const char *const exts[] = { ".DLL", ".SYS", ".EXE" };
        struct ntk_module *t = NULL;
        for (u32 x = 0; x < 3 && !t; x++) {
            mod[i] = 0;
            cat(mod, sizeof mod, exts[x]);
            t = ntk_find_module(mod);
        }
        return t && t != m ? ntk_export(t, f + i + 1) : 0;
    }
    return m->base + rva;
}

/* Reads a file from the driver directories. */
static u32 read_image(const char *name, u32 *len)
{
    static const char *const dirs[] = { "SYSTEM32\\DRIVERS\\", "SYSTEM\\", "" };
    char path[160];
    if (base_name(name) != name) {
        u32 a = k->load_file(name, len);
        if (a)
            return a;
        name = base_name(name);
    }
    for (u32 i = 0; i < 3; i++) {
        path[0] = 0;
        cat(path, sizeof path, k->windir());
        cat(path, sizeof path, dirs[i]);
        cat(path, sizeof path, name);
        u32 a = k->load_file(path, len);
        if (a) {
            k->log("ntkern: %s\n", path);
            return a;
        }
    }
    return 0;
}

static int map_image(struct ntk_module *m, u32 file, u32 len)
{
    if (len < 0x40 || *(u16 *)file != MZ)
        return 0;
    u32 peo = *(u32 *)(file + 0x3C);
    if (peo > len - 0x100 || *(u32 *)(file + peo) != PE)
        return 0;
    const struct pe_file *fh = (const struct pe_file *)(file + peo + 4);
    const struct pe_opt *o = (const struct pe_opt *)(fh + 1);
    if (fh->machine != 0x14C || o->magic != 0x10B)
        return 0;
    u32 size = (o->isize + 4095) & ~4095u, phys;
    u32 base = k->pages(size / 4096, 0, 1, &phys);
    if (!base)
        return 0;
    m->base = base;
    m->size = size;
    memcpy((void *)base, (const void *)file, o->hsize < len ? o->hsize : len);
    const struct pe_sect *s = (const struct pe_sect *)((const u8 *)o + fh->optsize);
    for (u32 i = 0; i < fh->nsect; i++, s++) {
        if (s->va >= size)
            continue;
        u32 n = s->rawsize < s->vsize || !s->vsize ? s->rawsize : s->vsize;
        if (s->rawptr > len || n > len - s->rawptr || n > size - s->va)
            n = 0;
        memcpy((void *)(base + s->va), (const void *)(file + s->rawptr), n);
    }
    /* relocations */
    u32 delta = base - o->base;
    struct pe_opt *mo = opt_of(base);
    if (delta && mo->ndirs > DIR_RELOC && mo->dir[DIR_RELOC].rva) {
        u32 p = base + mo->dir[DIR_RELOC].rva, end = p + mo->dir[DIR_RELOC].size;
        while (p + 8 <= end) {
            u32 page = *(u32 *)p, bsize = *(u32 *)(p + 4);
            if (bsize < 8)
                break;
            for (u32 q = p + 8; q + 2 <= p + bsize; q += 2) {
                u16 e = *(u16 *)q;
                if (e >> 12 == REL_HIGHLOW)
                    *(u32 *)(base + page + (e & 0xFFF)) += delta;
                else if (e >> 12 != REL_ABSOLUTE) {
                    k->log("ntkern: %s: relocation type %u\n", m->name, e >> 12);
                    return 0;
                }
            }
            p += bsize;
        }
    } else if (delta && (fh->chars & 1)) {      /* IMAGE_FILE_RELOCS_STRIPPED */
        k->log("ntkern: %s has no relocations\n", m->name);
        return 0;
    }
    mo->base = base;
    m->entry = mo->entry ? base + mo->entry : 0;
    return 1;
}

static int bind_imports(struct ntk_module *m);

/* the import table, which ends with a nameless entry; NULL without one */
static struct pe_imp *imports_of(struct ntk_module *m)
{
    struct pe_opt *o = opt_of(m->base);
    return o->ndirs > DIR_IMPORT && o->dir[DIR_IMPORT].rva ? (struct pe_imp *)(m->base + o->dir[DIR_IMPORT].rva) : NULL;
}

static void drop(struct ntk_module *m)
{
    if (m->base)
        k->pages_free(m->base, m->size / 4096);
    k->free(m);
}

/* m, the newest load that is not done, found an import missing: it goes, and
 * so do the modules loaded for it, which are those before it in the list.
 * Nothing in them has run yet. The older modules they import lose a
 * reference each. */
static void undo_load(struct ntk_module *m)
{
    struct ntk_module *rest = m->next, *x, *next;
    for (x = modules; x != rest; x = x->next) {
        for (struct pe_imp *d = imports_of(x); d && d->name; d++) {
            struct ntk_module *t = ntk_find_module((const char *)(x->base + d->name));
            if (t)
                t->refs--;
        }
    }
    for (x = modules, modules = rest; x != rest; x = next) {    /* m is the last of them */
        next = x->next;
        k->log("ntkern: %s unloaded: %s did not load\n", x->name, m->name);
        drop(x);
    }
}

/* struct ntk_loader's unload */
static void ntk_unload(struct ntk_module *m, int (*may_go)(struct ntk_module *))
{
    if ((m->refs && --m->refs) || !may_go(m))
        return;
    for (struct ntk_module **p = &modules; *p; p = &(*p)->next)
        if (*p == m) {
            *p = m->next;
            break;
        }
    for (struct pe_imp *d = imports_of(m); d && d->name; d++) {
        struct ntk_module *t = ntk_find_module((const char *)(m->base + d->name));
        if (t)
            ntk_unload(t, may_go);
    }
    k->log("ntkern: %s unloaded\n", m->name);
    drop(m);
}

/* Loads a module and what it imports (once; a second load counts). */
struct ntk_module *ntk_load(const char *name)
{
    struct ntk_module *m = ntk_find_module(name);
    if (m) {
        m->refs++;
        return m;
    }
    u32 len, file = read_image(name, &len);
    if (!file) {
        k->log("ntkern: %s not found\n", name);
        return NULL;
    }
    m = k->alloc(sizeof *m, 1);
    if (!m) {
        k->pages_free(file, (len + 4095) / 4096);
        return NULL;
    }
    const char *b = base_name(name);
    for (u32 i = 0; i < sizeof m->name - 1 && b[i]; i++)
        m->name[i] = (char)(b[i] >= 'a' && b[i] <= 'z' ? b[i] - 32 : b[i]);
    m->refs = 1;
    int ok = map_image(m, file, len);
    k->pages_free(file, (len + 4095) / 4096);
    if (!ok) {
        k->log("ntkern: %s is not a 32-bit PE image\n", name);
        drop(m);
        return NULL;
    }
    m->next = modules;          /* first: a module importing it back finds it */
    modules = m;
    if (!bind_imports(m)) {
        undo_load(m);
        return NULL;
    }
    k->log("ntkern: %s at %p, %u KiB\n", m->name, m->base, m->size / 1024);
    return m;
}

static int bind_imports(struct ntk_module *m)
{
    int ok = 1;
    for (struct pe_imp *d = imports_of(m); d && d->name; d++) {
        const char *dll = (const char *)(m->base + d->name);
        struct ntk_module *t = ntk_load(dll);
        if (!t) {
            k->log("ntkern: %s needs %s\n", m->name, dll);
            ok = 0;
            continue;
        }
        u32 *iat = (u32 *)(m->base + d->iat);
        const u32 *look = (const u32 *)(m->base + (d->lookup ? d->lookup : d->iat));
        for (; *look; look++, iat++) {
            const char *nm = (*look & 0x80000000u) ? (const char *)(uintptr_t)(*look & 0xFFFF)
                                                   : (const char *)(m->base + *look + 2);
            u32 a = ntk_export(t, nm);
            if (!a) {
                if ((uintptr_t)nm < 0x10000)
                    k->log("ntkern: %s: %s has no ordinal %u\n", m->name, t->name, (u32)(uintptr_t)nm);
                else
                    k->log("ntkern: %s: %s has no %s\n", m->name, t->name, nm);
                ok = 0;
                continue;
            }
            *iat = a;
        }
    }
    return ok;
}

/* -------------------------------------------------- services for VxDs */

/* NTKERN's VxD services (ddb.asm has the table; docs/WDM.md, "Services
 * for VxDs"). The kernel loads us for them while the system starts when a
 * VxD links to them, even without a WDM device: then NTOSKRNL.EXE is not
 * there, nothing has a file or a device object, and the file services
 * answer as for a name or a handle that does not exist. Once NTOSKRNL
 * runs (W98RW_NTK_START) they go to W98NtkVxdService. */
#define STATUS_SUCCESS 0u
#define STATUS_UNSUCCESSFUL 0xC0000001u
#define STATUS_INVALID_HANDLE 0xC0000008u
#define STATUS_INVALID_PARAMETER 0xC000000Du
#define STATUS_OBJECT_NAME_NOT_FOUND 0xC0000034u
#define STATUS_NOT_SUPPORTED 0xC00000BBu

#define SC __attribute__((stdcall, used))
#define CC __attribute__((cdecl, used))

static u32 (*nt_service)(u32 n, const u32 *args);    /* NTOSKRNL's W98NtkVxdService */

static void said(u32 n, const char *name)
{
    static u32 seen;
    if (!(seen >> n & 1) && k)
        k->log("ntkern: %s from a VxD%s\n", name, nt_service ? "" : " (no WDM layer running)");
    seen |= 1u << n;
}

static u32 nt(u32 n, const char *name, const u32 *a, u32 none)
{
    said(n, name);
    return nt_service ? nt_service(n, a) : none;
}

u32 SC ntk_create_file(u32 h, u32 acc, u32 oa, u32 iosb, u32 size, u32 attrs, u32 share, u32 disp,
                       u32 opts, u32 ea, u32 ealen)
{
    const u32 a[11] = { h, acc, oa, iosb, size, attrs, share, disp, opts, ea, ealen };
    return nt(1, "_NtKernCreateFile", a, STATUS_OBJECT_NAME_NOT_FOUND);
}

u32 SC ntk_close(u32 h)
{
    return nt(2, "_NtKernClose", &h, STATUS_INVALID_HANDLE);
}

u32 SC ntk_read_file(u32 h, u32 ev, u32 apc, u32 ctx, u32 iosb, u32 buf, u32 len, u32 off, u32 key)
{
    const u32 a[9] = { h, ev, apc, ctx, iosb, buf, len, off, key };
    return nt(3, "_NtKernReadFile", a, STATUS_INVALID_HANDLE);
}

u32 SC ntk_write_file(u32 h, u32 ev, u32 apc, u32 ctx, u32 iosb, u32 buf, u32 len, u32 off, u32 key)
{
    const u32 a[9] = { h, ev, apc, ctx, iosb, buf, len, off, key };
    return nt(4, "_NtKernWriteFile", a, STATUS_INVALID_HANDLE);
}

u32 SC ntk_ioctl(u32 h, u32 ev, u32 apc, u32 ctx, u32 iosb, u32 code, u32 in, u32 nin, u32 out, u32 nout)
{
    const u32 a[10] = { h, ev, apc, ctx, iosb, code, in, nin, out, nout };
    return nt(5, "_NtKernDeviceIoControl", a, STATUS_INVALID_HANDLE);
}

u32 SC ntk_internal_ioctl(u32 h, u32 ev, u32 apc, u32 ctx, u32 iosb, u32 code, u32 in, u32 nin, u32 out, u32 nout)
{
    const u32 a[10] = { h, ev, apc, ctx, iosb, code, in, nin, out, nout };
    return nt(14, "_NtKernInternalDeviceIoControl", a, STATUS_INVALID_HANDLE);
}

u32 SC ntk_cancel_io(u32 h, u32 iosb)
{
    const u32 a[2] = { h, iosb };
    return nt(12, "_NtKernCancelIoFile", a, STATUS_INVALID_HANDLE);
}

/* files are only read while the system starts, and only NTOSKRNL loads
 * drivers */
u32 SC ntk_load_driver(u32 path)
{
    return nt(7, "_NtKernLoadDriver", &path, STATUS_NOT_SUPPORTED);
}

/* Without NTOSKRNL there is no worker thread: the item runs now, in the
 * caller (our choice). A WORK_QUEUE_ITEM is a LIST_ENTRY, then the
 * routine (stdcall, one argument) and its argument. */
u32 SC ntk_queue_work_item(u32 item, u32 type)
{
    const u32 a[2] = { item, type };
    said(8, "_NtKernQueueWorkItem");
    if (nt_service)
        return nt_service(8, a);
    if (!item || !((u32 *)item)[2])
        return STATUS_INVALID_PARAMETER;
    ((void (__attribute__((stdcall)) *)(u32))((u32 *)item)[2])(((u32 *)item)[3]);
    return STATUS_SUCCESS;
}

/* the CONFIGMG device node of a physical device object (our PDOs are
 * NTOSKRNL's), 0 if it is not one */
u32 CC ntk_pdo_to_devnode(u32 pdo)
{
    return nt(9, "_NtKernPhysicalDeviceObjectToDevNode", &pdo, 0);
}

/* MEMORY_CACHING_TYPE: MmNonCached 0, MmCached 1, MmWriteCombined 2,
 * MmHardwareCoherentCached 3, MmNonCachedUnordered 4, MmUSWCCached 5.
 * Write combining needs a free variable MTRR (the kernel's); the default
 * types need nothing. */
u32 SC ntk_set_cache_type(u32 lo, u32 hi, u32 len, u32 type)
{
    said(10, "_NtKernSetPhysicalCacheTypeRange");
    if (hi || !len || len - 1 > ~lo || type > 5)
        return STATUS_INVALID_PARAMETER;
    if (type == 2 || type == 5)
        return k && k->cache_range(lo, len, 1) ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL;
    if (type == 0 || type == 1 || type == 3 || type == 4)
        return STATUS_SUCCESS;          /* device memory is uncached, RAM write-back */
    return STATUS_NOT_SUPPORTED;
}

/* VMM threads and VPICD handles do not stand behind NTOSKRNL's worker
 * thread and interrupt objects here: 0, "none" (our choice) */
u32 CC ntk_get_worker_thread(u32 type)
{
    (void)type;
    said(6, "_NtKernGetWorkerThread");
    return 0;
}

u32 CC ntk_vpicd_handle(u32 intobj)
{
    (void)intobj;
    said(13, "_NtKernGetVPICDHandleFromInterruptObj");
    return 0;
}

/* its arguments are not documented in our sources: 0, not loaded */
u32 CC ntk_win9x_load_driver(void)
{
    said(11, "_NtKernWin9XLoadDriver");
    return 0;
}

/* ------------------------------------------------------------- control */

#define SYS_DYNAMIC_DEVICE_INIT 0x1B
#define SYS_DYNAMIC_DEVICE_EXIT 0x1C

static const struct ntk_loader loader = {
    .load = ntk_load,
    .find = ntk_find_module,
    .at = ntk_module_at,
    .first = ntk_modules,
    .unload = ntk_unload,
    .export = ntk_export,
};

static int services(const struct ntk_kapi *api)
{
    if (api->version != NTK_API_VERSION || api->size < sizeof(struct ntk_kapi))
        return 1;
    k = api;
    return 0;
}

static int start(const struct ntk_kapi *api, const struct ntk_devs *devs)
{
    if (services(api))
        return 1;
    struct ntk_module *nt = ntk_load("NTOSKRNL.EXE");
    if (!nt)
        return 1;
    u32 init = ntk_export(nt, "W98NtkInit");
    if (!init) {
        k->log("ntkern: NTOSKRNL.EXE has no W98NtkInit\n");
        return 1;
    }
    ntkern_result = ((u32 (*)(const struct ntk_kapi *, const struct ntk_loader *, const struct ntk_devs *))init)(
                        api, &loader, devs);
    nt_service = (u32 (*)(u32, const u32 *))ntk_export(nt, "W98NtkVxdService");
    return ntkern_result ? 0 : 1;
}

/* A GART miniport (kernel/gart.c): it imports PCI.DLL, NTOSKRNL.EXE and
 * HAL.DLL. NTOSKRNL needs only the kernel's table for what a miniport
 * calls (W98NtkAttach); it starts no devices here. */
static int gart(const struct ntk_kapi *api, struct ntk_gart *g)
{
    if (services(api))
        return 1;
    struct ntk_module *nt = ntk_load("NTOSKRNL.EXE");
    u32 attach = nt ? ntk_export(nt, "W98NtkAttach") : 0;
    if (!attach) {
        k->log("ntkern: NTOSKRNL.EXE has no W98NtkAttach\n");
        return 1;
    }
    ((void (*)(const struct ntk_kapi *, const struct ntk_loader *))attach)(api, &loader);
    struct ntk_module *m = ntk_load(g->path);
    if (!m)
        return 1;
    static const char *const names[] = { "DriverEntry", "PCIMP_GARTInit", "PCIMP_GARTExit", "PCIMP_GARTReset",
                                         "PCIMP_GARTReserve", "PCIMP_GARTMap", "PCIMP_GARTFlush",
                                         "PCIMP_GARTUnMap", "PCIMP_GARTFree" };
    unsigned *out[] = { &g->entry, &g->init, &g->exit, &g->reset, &g->reserve, &g->map, &g->flush, &g->unmap, &g->free_ };
    for (u32 i = 0; i < sizeof names / sizeof *names; i++)
        *out[i] = ntk_export(m, names[i]);
    return 0;
}

int ntkern_control(u32 msg, u32 ebx, u32 edx, u32 esi, u32 edi)
{
    (void)ebx; (void)edi;
    ntkern_result = 0;
    switch (msg) {
    case SYS_DYNAMIC_DEVICE_INIT:
        return 0;
    case SYS_DYNAMIC_DEVICE_EXIT:
        return 1;               /* drivers stay: we cannot be unloaded */
    case W98RW_NTK_START:
        return start((const struct ntk_kapi *)edx, (const struct ntk_devs *)esi);
    case W98RW_NTK_SERVICES:
        return services((const struct ntk_kapi *)edx);
    case W98RW_NTK_GART:
        return gart((const struct ntk_kapi *)edx, (struct ntk_gart *)esi);
    }
    return 0;
}
