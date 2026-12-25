/* NE (16-bit Windows) module loader: segments into LDT selectors,
 * relocations, imports from our built-in modules or other NE files, the
 * entry table, prologues of exported functions, resources and LibMain.
 * Specification: docs/cleanroom/win16-display.md, section 2.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "w16.h"

struct w16mod w16_mods[W16_MAXMOD];

/* NE header fields (offsets from the "NE" signature) */
#define NE_ENTTAB 0x04
#define NE_FLAGS 0x0C
#define NE_AUTODATA 0x0E
#define NE_HEAP 0x10
#define NE_STACK 0x12
#define NE_CSIP 0x14
#define NE_NSEG 0x1C
#define NE_NMOD 0x1E
#define NE_SEGTAB 0x22
#define NE_RSRCTAB 0x24
#define NE_RESNAMES 0x26
#define NE_MODREF 0x28
#define NE_IMPNAMES 0x2A
#define NE_ALIGN 0x32

#define NEF_DLL 0x8000
#define SEGF_DATA 0x0001
#define SEGF_RELOC 0x0100
#define SEGF_USE32 0x2000

static u16 rd16(const u8 *p) { return (u16)(p[0] | p[1] << 8); }
static u32 rd32(const u8 *p) { return rd16(p) | (u32)rd16(p + 2) << 16; }
static void put16_(u8 *p, u16 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }

static const u8 *hdr(struct w16mod *m, u32 off) { return m->image + m->ne + off; }
static u16 h16(struct w16mod *m, u32 off) { return rd16(hdr(m, off)); }

void upcase(char *s)
{
    for (; *s; s++)
        if (*s >= 'a' && *s <= 'z')
            *s = (char)(*s - 32);
}

static void upname(char *d, const u8 *s, int n, int max)
{
    strncpy_(d, (const char *)s, (unsigned)(n < max ? n + 1 : max));
    upcase(d);
}

/* a module by name; the calling process's own program first, since two
 * running programs may both be called SETUP */
struct w16mod *w16_find(const char *name)
{
    struct w16mod *own = w16_task_mod();
    if (own && !stricmp_(own->name, name))
        return own;
    for (int i = 0; i < W16_MAXMOD; i++)
        if (w16_mods[i].name[0] && !stricmp_(w16_mods[i].name, name))
            return &w16_mods[i];
    return 0;
}

/* the module loaded from a file of this name, with its extension */
struct w16mod *w16_find_file(const char *file)
{
    for (int i = 0; i < W16_MAXMOD; i++)
        if (w16_mods[i].name[0] && !stricmp_(path_base(w16_mods[i].path), file) && *file)
            return &w16_mods[i];
    return 0;
}

struct w16mod *w16_by_handle(u16 h)
{
    if (!h)
        return 0;
    for (int i = 0; i < W16_MAXMOD; i++)
        if (w16_mods[i].name[0] && (w16_mods[i].hmod == h || w16_ds_of(&w16_mods[i]) == h))
            return &w16_mods[i];
    return 0;
}

/* the module one of whose segments sel is */
struct w16mod *w16_by_sel(u16 sel)
{
    for (int i = 0; i < W16_MAXMOD; i++)
        if (w16_mods[i].name[0] && !w16_mods[i].builtin)
            for (int k = 0; k < w16_mods[i].nseg; k++)
                if ((w16_mods[i].seg[k].sel | 3) == (sel | 3))
                    return &w16_mods[i];
    return 0;
}

struct w16mod *w16_of_inst(u16 h)
{
    struct w16mod *m = w16_by_handle(h);
    return m ? m : w16_by_sel(h);
}

static struct w16mod *slot(void)
{
    for (int i = 0; i < W16_MAXMOD; i++)
        if (!w16_mods[i].name[0])
            return &w16_mods[i];
    w16_log("no room for another module (%u loaded)", W16_MAXMOD);
    return 0;
}

/* the file in SYSTEM of a module that Windows 98 always has loaded, else 0.
 * Ours holds a version and no code (tools/mksysne.py). */
static const char *core_file(const char *mod)
{
    static const char *const files[][2] = { { "KERNEL", "KRNL386.EXE" }, { "USER", "USER.EXE" }, { "GDI", "GDI.EXE" } };
    for (u32 i = 0; i < COUNT(files); i++)
        if (!strcmp_(mod, files[i][0]))
            return files[i][1];
    return 0;
}

/* a loaded module of that name, or one of ours */
static struct w16mod *builtin_mod(const char *name)
{
    struct w16mod *m = w16_find(name);
    if (m)
        return m;
    const struct w16builtin *b = w16_builtin(name);
    if (!b || !(m = slot()))
        return 0;
    memset(m, 0, sizeof *m);
    strncpy_(m->name, b->name, sizeof m->name);
    m->builtin = 1;
    m->bi = b;
    strncpy_(m->path, b->name, sizeof m->path);
    const char *file = core_file(b->name);
    if (file) {                 /* what GetModuleFileName gives */
        UINT n = GetSystemDirectoryA(m->path, sizeof m->path - 16);
        snprintf_(m->path + n, sizeof m->path - n, "%s%s", n && m->path[n - 1] == '\\' ? "" : "\\", file);
    }
    m->flags = NEF_DLL;
    /* a module handle that is a valid selector: a small data segment */
    void *db = mem_alloc(64);
    m->hmod = w16_sel_new((u32)db, 63, 0);
    return m;
}

/* ------------------------------------------------------- entry points */

/* entry ordinal -> (segment number, offset, flags); 0 if none */
static int entry(struct w16mod *m, u16 ord, u16 *segno, u16 *off, u8 *flags)
{
    const u8 *p = hdr(m, h16(m, NE_ENTTAB));
    const u8 *end = m->image + m->imagelen;
    u16 n = 1;
    while (p < end && p[0]) {
        u8 cnt = p[0], type = p[1];
        p += 2;
        if (!type) {                /* unused ordinals */
            n += cnt;
            continue;
        }
        for (u8 i = 0; i < cnt; i++, n++) {
            if (type == 0xFF) {     /* moveable: flags, INT 3Fh, seg, off */
                if (n == ord) {
                    *flags = p[0];
                    *segno = p[3];
                    *off = rd16(p + 4);
                    return 1;
                }
                p += 6;
            } else {                /* fixed (type = segment) or constant */
                if (n == ord) {
                    *flags = p[0];
                    *segno = type;
                    *off = rd16(p + 1);
                    return 1;
                }
                p += 3;
            }
        }
    }
    return 0;
}

segptr w16_proc(struct w16mod *m, u16 ord)
{
    if (m->builtin) {
        for (int i = 0; i < m->bi->n; i++)
            if (m->bi->e[i].ord == ord) {
                if (!m->bi->e[i].fn) {
                    u32 c = m->bi->e[i].constant;
                    return c & W16_SEG ? w16_const_sel((c & 0xFFFF) << 4) : (u16)c;
                }
                return SEGPTR(w16_thunk_sel(), w16_stub(m->bi, i));
            }
        /* one of the module's entries that we lack: a stub that says so */
        const struct w16known *k = w16_known_ord(m->name, ord);
        u16 st = k ? w16_unimpl(m->bi->name, k) : 0;
        return st ? SEGPTR(w16_thunk_sel(), st) : 0;
    }
    u16 segno, off;
    u8 fl;
    if (!entry(m, ord, &segno, &off, &fl))
        return 0;
    if (segno == 0xFE)              /* a constant */
        return off;
    if (!segno || segno > m->nseg)
        return 0;
    return SEGPTR(m->seg[segno - 1].sel, off);
}

/* the ordinal of a name in the resident or non-resident names */
static u16 name_ord(struct w16mod *m, const char *name)
{
    char want[64], have[64];
    upname(want, (const u8 *)name, (int)strlen(name), sizeof want);
    for (int tab = 0; tab < 2; tab++) {
        const u8 *p;
        if (!tab) {
            p = hdr(m, h16(m, NE_RESNAMES));
        } else {
            u32 off = rd32(hdr(m, 0x2C));
            if (!off || off >= m->imagelen)
                break;
            p = m->image + off;
        }
        p += 1 + p[0] + 2;          /* the module name or description */
        while (p < m->image + m->imagelen && p[0]) {
            upname(have, p + 1, p[0], sizeof have);
            u16 ord = rd16(p + 1 + p[0]);
            if (!stricmp_(have, want))
                return ord;
            p += 1 + p[0] + 2;
        }
    }
    return 0;
}

segptr w16_proc_name(struct w16mod *m, const char *name)
{
    if (m->builtin) {
        for (int i = 0; i < m->bi->n; i++)
            if (!stricmp_(m->bi->e[i].name, name))
                return w16_proc(m, m->bi->e[i].ord);
        const struct w16known *k = w16_known_name(m->name, name);
        return k ? w16_proc(m, k->ord) : 0;
    }
    u16 ord = name_ord(m, name);
    return ord ? w16_proc(m, ord) : 0;
}

/* ---------------------------------------------------------- relocations */

/* the module that entry i of the reference table was loaded as. Its own
 * name may be another one: MGAPDX64.DRV imports MGALLX64, and
 * MGALLX64.DLL calls itself MGAX64 */
static struct w16mod *modref(struct w16mod *m, u16 i)
{
    return i && i <= h16(m, NE_NMOD) ? m->imp[i - 1] : 0;
}

static int reloc_segment(struct w16mod *m, int s)
{
    struct w16seg *sg = &m->seg[s];
    const u8 *st = hdr(m, h16(m, NE_SEGTAB) + 8 * s);
    u32 foff = (u32)rd16(st) << h16(m, NE_ALIGN);
    u32 flen = rd16(st + 2) ? rd16(st + 2) : 0x10000;
    const u8 *r = m->image + foff + flen;
    if (r + 2 > m->image + m->imagelen)
        return -1;
    u16 n = rd16(r);
    u8 *mem = (u8 *)sg->lin;
    r += 2;
    for (u16 i = 0; i < n; i++, r += 8) {
        u8 stype = r[0], ftype = r[1];
        u16 src = rd16(r + 2), a = rd16(r + 4), b = rd16(r + 6);
        segptr target = 0;
        int ok = 1;
        switch (ftype & 3) {
        case 0:                     /* internal reference */
            if (a == 0xFF) {
                target = w16_proc(m, b);
            } else if (a && a <= m->nseg) {
                target = SEGPTR(m->seg[a - 1].sel, b);
            } else {
                ok = 0;
            }
            break;
        case 1: case 2: {           /* imported by ordinal or by name */
            struct w16mod *im = modref(m, a);
            if (!im) {
                ok = 0;
                break;
            }
            if ((ftype & 3) == 1) {
                target = w16_proc(im, b);
            } else {
                char nm[64];
                const u8 *p = hdr(m, h16(m, NE_IMPNAMES) + b);
                upname(nm, p + 1, p[0], sizeof nm);
                target = w16_proc_name(im, nm);
            }
            if (!target) {
                w16_log("%s: %s.%u not provided", m->name, im->name, b);
                target = 0;
            }
            break;
        }
        case 3:                     /* OS fixup (FPU emulation): nothing */
            continue;
        }
        if (!ok) {
            w16_log("%s: bad relocation %x %x %x", m->name, ftype, a, b);
            continue;
        }
        /* Windows 98 SE applies a 16:32 pointer (11) as a 16:16 pointer
         * and a 32-bit offset (13) as a 16-bit offset, in USE32 and
         * 16-bit segments alike: the words after them stay as they are
         * (docs/cleanroom/win16-display.md, "NE fixups of types 11 and
         * 13"). ATIR3.DRV calls GlobalAlloc through such a slot with a
         * 16:16 call from its USE32 segment. */
        u8 kind = stype & 0x0F;
        /* Type 9 has no defined layout; Windows 98 SE loads such a
         * module and leaves the slot untouched, for every fixup kind
         * (same section). ATIR3.DRV has one, importing DIBENG.8. */
        if (kind == 9)
            continue;
        if (kind == 11 || kind == 13)
            kind -= 8;
        /* The chain itself needs a word, even at a byte fixup. */
        u32 width = 2;
        if (kind == 3)
            width = 4;
        else if (kind == 0 && (ftype & 4))
            width = 1;
        u16 off = src;
        for (int guard = 0; guard < 0x8000; guard++) {
            if ((u32)off + width > sg->size)
                break;
            u16 next = (ftype & 4) ? 0xFFFF : rd16(mem + off);
            u32 v = (ftype & 4) ? rd16(mem + off) : 0;
            switch (kind) {
            case 0:                 /* low byte */
                mem[off] = (u8)(v + OFFOF(target));
                break;
            case 2:                 /* selector */
                put16_(mem + off, SELOF(target) ? SELOF(target) : OFFOF(target));
                break;
            case 3:                 /* 16:16 pointer */
                put16_(mem + off + 2, SELOF(target));
                /* fall through */
            case 5:                 /* offset */
                put16_(mem + off, (u16)(OFFOF(target) + v));
                break;
            default:
                w16_log("%s: relocation type %u (fixup %x, %s.%u, seg %d at %x)", m->name, stype, ftype, (ftype & 3) == 1 && modref(m, a) ? modref(m, a)->name : "?", b, s + 1, off);
            }
            if (next == 0xFFFF)
                break;
            off = next;
        }
    }
    return 0;
}

/* exported functions of a DLL that start with MOV AX,DS / NOP or
 * PUSH DS / POP AX / NOP get MOV AX,<automatic data segment> */
static void patch_prologues(struct w16mod *m)
{
    u16 ds = w16_ds_of(m);
    if (!ds)
        return;
    for (u16 ord = 1; ord < 0x1000; ord++) {
        u16 segno, off;
        u8 fl;
        if (!entry(m, ord, &segno, &off, &fl)) {
            if (ord > 1024)
                break;
            continue;
        }
        if (!(fl & 1) || !segno || segno > m->nseg || (m->seg[segno - 1].flags & SEGF_DATA))
            continue;
        u8 *c = (u8 *)m->seg[segno - 1].lin + off;
        if ((u32)off + 3 > m->seg[segno - 1].size)
            continue;
        if ((c[0] == 0x8C && c[1] == 0xD8 && c[2] == 0x90) ||
            (c[0] == 0x1E && c[1] == 0x58 && c[2] == 0x90)) {
            c[0] = 0xB8;
            put16_(c + 1, ds);
        }
    }
}

/* ------------------------------------------------------------ resources */

static int seq(const u8 *p, const char *s)
{
    char t[256];
    strncpy_(t, (const char *)p + 1, p[0] + 1u);
    return !stricmp_(t, s);
}

/* type and name: an integer id (selector 0) or a string ("#n" too) */
static int rmatch(const u8 *tab, u16 id, segptr want)
{
    if (!SELOF(want))
        return id == (0x8000 | OFFOF(want));
    const char *s = w16_lin(want);
    if (s[0] == '#') {
        u16 v = 0;
        for (s++; *s >= '0' && *s <= '9'; s++)
            v = (u16)(v * 10 + (*s - '0'));
        return id == (0x8000 | v);
    }
    return !(id & 0x8000) && seq(tab + id, s);
}

int w16_resource(struct w16mod *m, segptr type, segptr name, u32 *off, u32 *len)
{
    if (m->builtin || !h16(m, NE_RSRCTAB) || h16(m, NE_RSRCTAB) == h16(m, NE_RESNAMES))
        return 0;
    const u8 *tab = hdr(m, h16(m, NE_RSRCTAB));
    u16 shift = rd16(tab);
    const u8 *p = tab + 2;
    while (rd16(p)) {
        u16 tid = rd16(p), cnt = rd16(p + 2);
        const u8 *e = p + 8;
        if (rmatch(tab, tid, type))
            for (u16 i = 0; i < cnt; i++, e += 12)
                if (rmatch(tab, rd16(e + 6), name)) {
                    *off = (u32)rd16(e) << shift;
                    *len = (u32)rd16(e + 2) << shift;
                    return 1;
                }
        p += 8 + 12 * cnt;
    }
    return 0;
}

/* ---------------------------------------------------------------- load */

HANDLE w16_open_read(const char *path)
{
    return CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, 0, OPEN_EXISTING, 0, 0);
}

u8 *w16_read_all(HANDLE h, u32 max, u32 *len)
{
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    u32 n = *len = GetFileSize(h, 0);
    u8 *b = n <= max ? mem_alloc_raw(n + 16) : 0;
    DWORD got = 0;
    if (b && (!ReadFile(h, b, n, &got, 0) || got != n)) {
        mem_free(b);
        b = 0;
    }
    if (b)
        memset(b + n, 0, 16);
    CloseHandle(h);
    return b;
}

/* the directory of path, with a trailing backslash */
static void dirof(char *d, const char *path, int max)
{
    strncpy_(d, path, (unsigned)max);
    *(char *)path_base(d) = 0;
}

/* Last lookup for a bare DLL name, shared with KERNEL.LoadLibrary. */
struct w16mod *w16_load_system(const char *name)
{
    char path[MAX_PATH];
    UINT n = GetSystemDirectoryA(path, sizeof path);
    if (!n || n >= sizeof path)
        return 0;
    if (path[n - 1] != '\\')
        path[n++] = '\\';
    if (strlen(name) >= sizeof path - n)
        return 0;
    strncpy_(path + n, name, sizeof path - n);
    return w16_load(path);
}

static struct w16mod *load_import(const char *name, const char *dir)
{
    struct w16mod *m = builtin_mod(name);     /* loaded or ours */
    if (m)
        return m;
    char path[160];
    static const char *const ext[] = { "DLL", "DRV" };
    for (int i = 0; i < 2; i++) {
        snprintf_(path, sizeof path, "%s%s.%s", dir, name, ext[i]);
        if (w16_exists(path))
            return w16_load(path);
    }
    /* The NE module table supplies a name without an extension. */
    if (path_base(name) != name)
        return 0;
    snprintf_(path, sizeof path, "%s.DLL", name);
    return w16_load_system(path);
}

/* a module by name (loaded or built in, as LoadLibrary takes "KERNEL"),
 * or else a file to load */
struct w16mod *w16_open(const char *path)
{
    for (const char *p = path; *p; p++)
        if (*p == '.' || *p == '\\' || *p == '/' || *p == ':')
            return w16_load(path);
    struct w16mod *m = builtin_mod(path);
    return m ? m : w16_load(path);
}

static void release(struct w16mod *m)
{
    if (m->seg) {
        for (int s = 0; s < m->nseg; s++) {
            w16_sel_free(m->seg[s].sel);
            mem_free((void *)m->seg[s].lin);
        }
        mem_free(m->seg);
    }
    mem_free(m->imp);
    mem_free(m->image);
    memset(m, 0, sizeof *m);
}

/* the program of a task whose process has ended; the modules it imported
 * stay loaded */
void w16_unload_task(struct w16mod *m)
{
    for (int s = 0; s < m->nseg; s++)
        w16_class_drop(m->seg[s].sel);
    w16_res_drop(m);
    w16_sel_free(m->hmod);
    release(m);
}

/* DllEntryPoint(reason, instance, DS, heap size, 0, 0) of a DLL for
 * Windows 4.0 */
static void dll_entry(struct w16mod *m, u16 reason)
{
    segptr dep = (m->flags & NEF_DLL) && h16(m, 0x3E) >= 0x400 ? w16_proc_name(m, "DllEntryPoint") : 0;
    if (!dep)
        return;
    struct w16regs r;
    memset(&r, 0, sizeof r);
    r.ds = w16_ds_of(m);
    u16 inst = r.ds ? r.ds : m->hmod;
    u16 a[8] = { 0, reason, inst, r.ds, h16(m, NE_HEAP), 0, 0, 0 };
    w16_call(dep, &r, a, 8);
    if (w16_trace)
        w16_log("%s: DllEntryPoint returned %x", m->name, r.eax & 0xFFFF);
}

/* a DLL nobody else has loaded or imports goes: DllEntryPoint gets
 * DLL_PROCESS_DETACH, WEP gets WEP_FREE_DLL */
void w16_unload_dll(struct w16mod *m)
{
    dll_entry(m, 0);
    segptr wep = w16_proc_name(m, "WEP");
    if (wep) {
        struct w16regs r;
        memset(&r, 0, sizeof r);
        r.ds = w16_ds_of(m);
        u16 a[1] = { 0 };
        w16_call(wep, &r, a, 1);
    }
    w16_unload_task(m);
}

static struct w16mod *load(const char *path, int task);
u32 w16_loads;

struct w16mod *w16_load(const char *path) { return load(path, 0); }

/* a program to run: its own copy of the module, even if one of that name
 * is loaded. Every InstallShield 3 SETUP.EXE is called SETUP: with the
 * loaded one a second setup ran the first one's data and path */
struct w16mod *w16_load_task(const char *path) { return load(path, 1); }

static struct w16mod *load(const char *path, int task)
{
    u32 len = 0;
    u8 *img = w16_read_all(w16_open_read(path), 0x7FFFFFFF, &len);
    if (!img || len < 0x40 || img[0] != 'M' || img[1] != 'Z') {
        w16_log("%s: not found or not an executable", path);
        mem_free(img);
        return 0;
    }
    u32 ne = rd32(img + 0x3C);
    if (ne > len - 0x40 || img[ne] != 'N' || img[ne + 1] != 'E') {
        w16_log("%s: not an NE module", path);
        mem_free(img);
        return 0;
    }
    struct w16mod tmp;
    memset(&tmp, 0, sizeof tmp);
    tmp.image = img;
    tmp.imagelen = len;
    tmp.ne = ne;
    u32 names = h16(&tmp, NE_RESNAMES);
    if (names >= len - ne || img[ne + names] >= len - ne - names) {
        mem_free(img);
        return 0;
    }
    const u8 *rn = hdr(&tmp, names);
    upname(tmp.name, rn + 1, rn[0], sizeof tmp.name);
    struct w16mod *m = !task && core_file(tmp.name) ? builtin_mod(tmp.name) : w16_find(tmp.name);
    if (m && (!task || (tmp.image[ne + NE_FLAGS + 1] & (NEF_DLL >> 8)))) {
        m->refs++;
        mem_free(img);
        return m;
    }
    if (!(m = slot())) {
        mem_free(img);
        return 0;
    }
    *m = tmp;
    w16_loads++;
    /* the full path, as Windows keeps it for GetModuleFileName: programs
     * take their source directory from it (an InstallShield 3 SETUP.EXE
     * started as KEEPER\WINSETUP\ENGLISH\SETUP.EXE from D:\ passes it on
     * to its 32-bit engine, which wrote it to Dungeon Keeper's KEEPER.CFG) */
    char full[MAX_PATH];
    DWORD fl = GetFullPathNameA(path, sizeof full, full, NULL);
    strncpy_(m->path, fl && fl < sizeof full && fl < sizeof m->path ? full : path, sizeof m->path);
    m->flags = h16(m, NE_FLAGS);
    m->nseg = h16(m, NE_NSEG);
    m->autods = h16(m, NE_AUTODATA);
    m->refs = 1;
    /* NE entry points use byte segment numbers. Allocate only the
     * descriptors this module needs (ATI2I9AG.DLL has 72). */
    u32 tab = h16(m, NE_SEGTAB);
    u16 align = h16(m, NE_ALIGN);
    if (m->nseg > 255 || m->autods > m->nseg || tab + 8u * m->nseg > len - ne || align >= 32) {
        w16_log("%s: invalid segment table (%u segments)", m->name, m->nseg);
        goto fail;
    }
    if (m->nseg && !(m->seg = mem_alloc(m->nseg * sizeof *m->seg)))
        goto fail;
    if (w16_trace)
        w16_log("loading %s (%s), %u segments", m->name, path, m->nseg);

    /* segments */
    for (int s = 0; s < m->nseg; s++) {
        const u8 *st = hdr(m, tab + 8 * s);
        if (rd16(st) > (len >> align))
            goto fail;
        u32 foff = (u32)rd16(st) << align;
        u32 flen = rd16(st) ? (rd16(st + 2) ? rd16(st + 2) : 0x10000) : 0;
        u32 size = rd16(st + 6) ? rd16(st + 6) : 0x10000;
        struct w16seg *sg = &m->seg[s];
        sg->flags = rd16(st + 4);
        if (size < flen)
            size = flen;
        if (s + 1 == m->autods) {
            sg->heap = size;
            sg->heaplen = h16(m, NE_HEAP);
            size += h16(m, NE_HEAP) + h16(m, NE_STACK);
        }
        if (size > 0x10000 || !size)
            size = 0x10000;
        /* Keep fixup bounds and the initial SP at the logical size.
         * Windows 98 exposes the padded allocation through LSL and
         * GlobalSize. An EXE's automatic data also has 1 KiB extra. */
        sg->size = size;
        u32 alloc = size;
        if (s + 1 == m->autods && !(m->flags & NEF_DLL))
            alloc = size > 0xFC00 ? 0x10000 : size + 0x400;
        alloc = (alloc + 2 + 31) & ~31u;
        sg->lin = (u32)mem_alloc(alloc);
        if (!sg->lin || flen > len - foff)
            goto fail;
        memcpy((void *)sg->lin, img + foff, flen);
        /* NE segment flag 2000h: a USE32 segment (Windows 98's ATI drivers have them) */
        sg->sel = w16_sel_new(sg->lin, alloc - 1, (sg->flags & SEGF_DATA ? 0 : 1) | (sg->flags & SEGF_USE32 ? 2 : 0));
        if (!sg->sel)
            goto fail;
        if (w16_trace)
            w16_log("  segment %u: %s%s, %x bytes, selector %x", s + 1, sg->flags & SEGF_USE32 ? "32-bit " : "",
                    sg->flags & SEGF_DATA ? "data" : "code", alloc, sg->sel);
    }
    /* module handle: a selector over the NE header */
    m->hmod = w16_sel_new((u32)img + ne, 0xFF, 0);
    if (!m->hmod)
        goto fail;

    /* imported modules */
    char dir[128];
    dirof(dir, path, sizeof dir);
    if (h16(m, NE_NMOD) && !(m->imp = mem_alloc(h16(m, NE_NMOD) * sizeof *m->imp))) {
        w16_sel_free(m->hmod);
        goto fail;
    }
    for (u16 i = 1; i <= h16(m, NE_NMOD); i++) {
        char name[9];
        u16 off = rd16(hdr(m, h16(m, NE_MODREF) + 2 * (i - 1)));
        const u8 *p = hdr(m, h16(m, NE_IMPNAMES) + off);
        upname(name, p + 1, p[0], sizeof name);
        if (!(m->imp[i - 1] = load_import(name, dir)))
            w16_log("%s: imported module %s not found", m->name, name);
    }
    for (int s = 0; s < m->nseg; s++)
        if (m->seg[s].flags & SEGF_RELOC)
            reloc_segment(m, s);
    mem_free(m->imp);
    m->imp = 0;
    patch_prologues(m);                 /* an EXE too: one instance per process (task16.c) */

    /* LibMain: DI = instance, DS = data, CX = heap size, ES:SI = the
     * command line, an empty one (a C start-up code reads it) */
    u16 ip = h16(m, NE_CSIP), cs = h16(m, NE_CSIP + 2);
    if ((m->flags & NEF_DLL) && cs && cs <= m->nseg) {
        struct w16regs r;
        memset(&r, 0, sizeof r);
        r.ds = w16_ds_of(m);
        r.edi = r.ds ? r.ds : m->hmod;
        r.ecx = h16(m, NE_HEAP);
        static const char nocmd[4];
        static u16 nocmd_sel;
        if (!nocmd_sel)
            nocmd_sel = w16_sel_new((u32)nocmd, sizeof nocmd - 1, 0);
        r.es = nocmd_sel;
        w16_call(SEGPTR(m->seg[cs - 1].sel, ip), &r, 0, 0);
        if (w16_trace)
            w16_log("%s: LibMain returned %x", m->name, r.eax & 0xFFFF);
        if (!(r.eax & 0xFFFF)) {
            /* as on Windows 98, LoadLibrary fails and the module goes:
             * a second load runs LibMain again instead of handing out a
             * module that refused to start */
            w16_log("%s: LibMain failed", m->name);
            w16_sel_free(m->hmod);
            goto fail;
        }
    }

    /* a DLL for Windows 4.0 also gets DllEntryPoint(DLL_PROCESS_ATTACH,
     * instance, DS, heap size, 0, 0) after LibMain: the 16-bit half of a
     * flat thunk calls ThunkConnect16 there */
    dll_entry(m, 1);
    return m;

fail:
    /* Do not leave a partial module for a second LoadLibrary to find
     * (after running out of selectors, or a LibMain that failed; the
     * modules it imported stay loaded). */
    release(m);
    return 0;
}
