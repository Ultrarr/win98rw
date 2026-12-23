/* The built-in KERNEL module: the Win16 KERNEL entry points that drivers
 * import, by their documented ordinals, on top of DPMI and our KERNEL32
 * and ADVAPI32. Specification: docs/cleanroom/win16-display.md, section 4.
 * Pascal arguments: the last one is at offset 0 of the frame's args.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "w16.h"
#include <tlhelp32.h>

#define A(f, o) arg_w(f, o)
#define D(f, o) arg_d(f, o)
#define P(f, o) ((char *)w16_lin(arg_d(f, o)))

/* ---------------------------------------------------------- constants */

static u16 csel[16];            /* selectors for paragraphs 0000h..F000h */
static u16 sel_0040;

u16 w16_const_sel(u32 lin)
{
    u32 seg = lin >> 4;
    if (seg == 0x40) {
        if (!sel_0040)
            sel_0040 = w16_sel_new(0x400, 0xFFFF, 0);
        return sel_0040;
    }
    u32 i = seg >> 12;
    if (seg & 0xFFF)
        return w16_sel_new(lin, 0xFFFF, 0);
    if (!csel[i])
        csel[i] = w16_sel_new(lin, 0xFFFF, 0);
    return csel[i];
}

void w16_kernel_init(void) { }

/* --------------------------------------------------------- global heap */

#define MAXGLOBAL 256
static struct { u16 sel, tiles; u32 lin, size; u8 discardable, locks; } glob[MAXGLOBAL];

/* Windows 98 returns an even handle and a selector one higher, also
 * for fixed blocks. Keep selectors internally, including resources. */
static u16 ghandle(u16 sel) { return sel & ~1u; }

static u16 galloc(u32 size, u16 flags)
{
    /* A selector indexes at most 8192 entries in the LDT. */
    if (size >= 8192u * 65536u)
        return 0;
    size = (size + 31) & ~31u;
    u32 alloc = (size + 0xFFF) & ~0xFFFu;
    /* For a discarded block reserve a single selector. mem_alloc(0)
     * gives it one private byte. GlobalLock must not expose it. */
    void *p = mem_alloc(alloc);
    if (!p)
        return 0;
    if (flags & GMEM_ZEROINIT)
        memset(p, 0, size);
    for (int i = 0; i < MAXGLOBAL; i++)
        if (!glob[i].sel) {
            u32 n = size ? (size + 0xFFFF) >> 16 : 1;
            u16 sel = n > 1 ? w16_sel_tiles((u32)p, size, n) : w16_sel_new((u32)p, size ? size - 1 : 0, 0);
            if (!sel)
                break;
            glob[i].tiles = (u16)n;
            glob[i].sel = sel;
            glob[i].lin = (u32)p;
            glob[i].size = size;
            glob[i].discardable = !!(flags & GMEM_DISCARDABLE);
            glob[i].locks = 0;
            return glob[i].sel;
        }
    mem_free(p);
    return 0;
}

static int gfind(u16 sel)
{
    for (int i = 0; i < MAXGLOBAL; i++)
        if (glob[i].sel && glob[i].sel == (sel | 1))
            return i;
    return -1;
}

/* for the DDE messages (dde16.c): a global block with a copy of n bytes,
 * a block's memory and size, and its release */
u16 w16_gcopy(const void *p, u32 n)
{
    u16 s = galloc(n ? n : 1, 0);
    int i = gfind(s);
    if (i < 0)
        return 0;
    if (p && n)
        memcpy((void *)glob[i].lin, p, n);
    return ghandle(s);
}

void *w16_gmem(u16 h, u32 *size)
{
    int i = gfind(h);
    if (i < 0 || !glob[i].size)
        return 0;
    if (size)
        *size = glob[i].size;
    return (void *)glob[i].lin;
}

void w16_gfree(u16 h)
{
    int i = gfind(h);
    if (i < 0)
        return;
    for (u32 t = 0; t < glob[i].tiles; t++)
        w16_sel_free((u16)(glob[i].sel + 8 * t));
    mem_free((void *)glob[i].lin);
    glob[i].sel = 0;
}

static u32 GlobalAlloc16(struct w16frame *f)      /* (flags, size) */
{
    u16 flags = A(f, 4), h = ghandle(galloc(D(f, 0), flags));
    if (w16_trace)
        w16_log("GlobalAlloc(%x, %x) -> %x", flags, D(f, 0), h);
    /* DX as Windows 98 SE leaves it (VDSPROBE): the flags, with
     * GMEM_MOVEABLE for a shared (DDESHARE) block, which is moveable */
    return h ? (u32)(flags | (flags & GMEM_DDESHARE ? GMEM_MOVEABLE : 0)) << 16 | h : 0;
}

static u32 GlobalReAlloc16(struct w16frame *f)    /* (h, size, flags) */
{
    int i = gfind(A(f, 6));
    u32 size = D(f, 2);
    u16 flags = A(f, 0);
    if (i < 0)
        return 0;
    /* GMEM_MODIFY leaves the storage and the existing lock count alone. */
    if (flags & GMEM_MODIFY) {
        if (glob[i].size)
            glob[i].discardable = !!(flags & GMEM_DISCARDABLE);
        return ghandle(glob[i].sel);
    }
    if (!size)
        return 0;
    u16 n = galloc(size, flags);
    int j = gfind(n);
    if (j < 0)
        return 0;
    size = glob[j].size;
    memcpy((void *)glob[j].lin, (void *)glob[i].lin, glob[i].size < size ? glob[i].size : size);
    u32 tiles = glob[i].tiles;
    u16 old = glob[i].sel;
    mem_free((void *)glob[i].lin);
    if (glob[j].tiles > tiles) {
        /* A larger run may need a new handle. */
        glob[j].discardable = glob[i].discardable;
        glob[j].locks = glob[i].locks;
        for (u32 t = 0; t < tiles; t++)
            w16_sel_free((u16)(old + 8 * t));
        glob[i].sel = 0;
        return ghandle(n);
    }
    /* Keep the first selector when shrinking, releasing any tail. */
    while (tiles > glob[j].tiles)
        w16_sel_free((u16)(old + 8 * --tiles));
    glob[i].tiles = glob[j].tiles;
    for (u32 t = 0; t < tiles; t++)
        w16_sel_set((u16)(old + 8 * t), glob[j].lin + (t << 16), size - (t << 16) - 1);
    glob[i].lin = glob[j].lin;
    glob[i].size = size;
    for (u32 t = 0; t < tiles; t++)
        w16_sel_free((u16)(glob[j].sel + 8 * t));
    glob[j].sel = 0;
    return ghandle(old);
}

/* the selectors GlobalDOSAlloc gave out: GlobalFree releases their DOS
 * memory as GlobalDOSFree does, as on Windows 98 SE (DOSPROBE). The
 * Yamaha DS-XG driver takes hundreds of DOS blocks when its MIDI side
 * starts and gives back all but one with GlobalFree. */
static u8 dos_sels[8192 / 8];
static int dos_sel(u16 sel) { return sel && dos_sels[sel >> 6] & (1u << ((sel >> 3) & 7)); }
static void dos_mark(u16 sel, int on)
{
    if (on)
        dos_sels[sel >> 6] |= (u8)(1u << ((sel >> 3) & 7));
    else
        dos_sels[sel >> 6] &= (u8)~(1u << ((sel >> 3) & 7));
}

static u32 GlobalFree16(struct w16frame *f)
{
    int i = gfind(A(f, 0));
    if (i < 0 && dos_sel(A(f, 0))) {
        u16 sel = A(f, 0);
        if (w16_dos_free(sel))
            return sel;
        dos_mark(sel, 0);
        return 0;
    }
    if (i < 0)
        return A(f, 0);
    for (u32 t = 0; t < glob[i].tiles; t++)
        w16_sel_free((u16)(glob[i].sel + 8 * t));
    mem_free((void *)glob[i].lin);
    glob[i].sel = 0;
    return 0;
}

/* Windows 98 SE counts GlobalWire on every allocated block, but
 * GlobalLock only on discardable ones. The low byte wraps at 256. */
static u32 global_lock(u16 h, int wire)
{
    int i = gfind(h);
    if (i >= 0) {
        if (!glob[i].size)
            return 0;
        if (wire || glob[i].discardable)
            glob[i].locks++;
        return SEGPTR(glob[i].sel, 0);
    }
    if (h && !(h & 1) && w16_by_sel(h))
        return SEGPTR(h | 1, 0);
    return SEGPTR(h, 0);
}
static u32 GlobalLock16(struct w16frame *f) { return global_lock(A(f, 0), 0); }
static u32 GlobalUnlock16(struct w16frame *f)
{
    int i = gfind(A(f, 0));
    if (i < 0 || !glob[i].discardable || !glob[i].locks)
        return 0;
    return --glob[i].locks;
}
static u32 GlobalSize16(struct w16frame *f)
{
    u16 h = A(f, 0);
    int i = gfind(h);
    return i >= 0 ? glob[i].size : h ? w16_sel_limit(h) + 1 : 0;
}
static u32 GlobalHandle16(struct w16frame *f)
{
    u16 sel = A(f, 0);
    if (!sel || sel == 0xFFFF)
        return 0;
    if (gfind(sel) >= 0 || w16_by_sel(sel))
        return SEGPTR(sel | 1, ghandle(sel));
    return SEGPTR(sel, sel);
}

/* LockSegment and UnlockSegment take -1 for the caller's data segment.
 * Our segments stay in place. Both calls return the even handle. */
static u32 segment_handle(struct w16frame *f)
{
    u16 sel = A(f, 0);
    return ghandle(sel == 0xFFFF ? (u16)f->ds : sel);
}
static u32 ret_arg0(struct w16frame *f) { return A(f, 0); }
static u32 ret_one(struct w16frame *f) { (void)f; return 1; }
static u32 ret_zero(struct w16frame *f) { (void)f; return 0; }

/* ------------------------------------------------------------ selectors */

static u32 FreeSelector16(struct w16frame *f) { w16_sel_free(A(f, 0)); return 0; }

static u32 AllocCStoDSAlias16(struct w16frame *f)
{
    u16 s = A(f, 0);
    return w16_sel_new(w16_sel_base(s), w16_sel_limit(s), w16_sel_rights(s) & 0x4000 ? 2 : 0);
}

static u32 AllocDStoCSAlias16(struct w16frame *f)
{
    u16 s = A(f, 0);
    return w16_sel_new(w16_sel_base(s), w16_sel_limit(s), 1 | (w16_sel_rights(s) & 0x4000 ? 2 : 0));
}

static int set_rights(u16 sel, u32 rights)
{
    u32 ax = 0x0009, bx = sel, cx = rights, cf;
    __asm__ volatile("int $0x31\n setc %b0\n movzbl %b0, %0"
                     : "=a"(cf), "+b"(bx), "+c"(cx) : "a"(ax) : "memory", "cc", "edx");
    return cf ? -1 : 0;
}

static u32 AllocSelector16(struct w16frame *f)
{
    u16 s = A(f, 0);
    /* AllocSelector(0) reserves a slot. LSL and LAR fail until the
     * caller supplies a type, for example with PrestoChangoSelector. */
    u16 sel = s ? w16_sel_new(w16_sel_base(s), w16_sel_limit(s), 0) : w16_sel_new(0, 0, 0);
    if (sel && set_rights(sel, s ? w16_sel_rights(s) : 0)) {
        w16_sel_free(sel);
        return 0;
    }
    if (w16_trace)
        w16_log("AllocSelector(%x) -> %x", s, sel);
    return (f->edx & 0xFFFF) << 16 | sel;      /* DX left alone, as in Windows 98 SE */
}

/* (src, dst): dst gets src's base and limit, code <-> data swapped. As
 * Windows 98 SE does (VDSPROBE): ES comes back 0, DX is left alone, and
 * a source of 0 leaves dst with base 0 and limit 0 and returns 0 (DX 0) */
static u32 PrestoChangoSelector16(struct w16frame *f)
{
    u16 dst = A(f, 0), src = A(f, 2);
    if (w16_trace)
        w16_log("PrestoChangoSelector(%x, %x)", src, dst);
    f->es = 0;
    if (!(src & ~3u)) {
        w16_sel_set(dst, 0, 0);
        return 0;
    }
    int code = (w16_sel_rights(src) & 0x08) != 0;
    set_rights(dst, code ? 0xF3 : 0xFB);
    w16_sel_set(dst, w16_sel_base(src), w16_sel_limit(src));
    return (f->edx & 0xFFFF) << 16 | dst;
}

static u32 GetSelectorBase16(struct w16frame *f)
{
    u32 b = w16_sel_base(A(f, 0));
    if (w16_trace)
        w16_log("GetSelectorBase(%x) -> %x, limit %x", A(f, 0), b, w16_sel_limit(A(f, 0)));
    return b;
}
static u32 GetSelectorLimit16(struct w16frame *f) { return w16_sel_limit(A(f, 0)); }

static u32 SetSelectorBase16(struct w16frame *f)  /* (sel, base) */
{
    u16 s = A(f, 4);
    if (w16_trace)
        w16_log("SetSelectorBase(%x, %x)", s, D(f, 0));
    return w16_sel_set(s, D(f, 0), w16_sel_limit(s)) ? 0 : s;
}

static u32 SetSelectorLimit16(struct w16frame *f) /* (sel, limit) */
{
    u16 s = A(f, 4);
    if (w16_trace)
        w16_log("SetSelectorLimit(%x, %x)", s, D(f, 0));
    w16_sel_set(s, w16_sel_base(s), D(f, 0));
    return f->edx << 16;               /* Windows 98 SE clears AX and preserves DX */
}

/* (sel, op, rights): op 0 reads, 1 sets the type/flags (low byte access,
 * high byte G/D/AVL nibble as DPMI 0009h takes them) */
static u32 SelectorAccessRights16(struct w16frame *f)
{
    u16 sel = A(f, 4), op = A(f, 2), rights = A(f, 0);
    if (op) {
        set_rights(sel, (rights & 0xD0FF) | 0x60);
        return 0;
    }
    return w16_sel_rights(sel);
}

/* DOS memory: DX = paragraph, AX = selector. The size is rounded up to
 * 32 bytes, as GlobalSize shows it on Windows 98 SE (1000 -> 1024). */
static u32 GlobalDOSAlloc16(struct w16frame *f)
{
    u32 size = D(f, 0), ax = 0x0100, bx = ((size + 31) & ~31u) >> 4, dx = 0, cf;
    if (size > 0xFFFE0)
        return 0;
    __asm__ volatile("int $0x31\n setc %b0\n movzbl %b0, %0"
                     : "=c"(cf), "+a"(ax), "+b"(bx), "=d"(dx) :: "memory", "cc");
    if (cf)
        return 0;
    dos_mark((u16)dx, 1);
    return ((ax & 0xFFFF) << 16) | (dx & 0xFFFF);
}

/* 0 when freed, else the selector (Windows 98). A caller that still has
 * the selector in DS or ES gets 0 there on return, as after FreeSelector. */
static u32 GlobalDOSFree16(struct w16frame *f)
{
    u16 sel = A(f, 0);
    if (w16_dos_free(sel))
        return sel;
    dos_mark(sel, 0);
    return 0;
}

/* -------------------------------------------------------------- modules */

u16 w16_mod_handle(struct w16mod *m) { return m->autods ? m->seg[m->autods - 1].sel : m->hmod; }
#define mod_handle w16_mod_handle

static u32 GetModuleHandle16(struct w16frame *f)  /* (name) */
{
    segptr p = D(f, 0);
    if (!SELOF(p)) {
        struct w16mod *m = w16_by_handle(OFFOF(p));
        return m ? m->hmod : 0;
    }
    char name[16];
    const char *s = w16_lin(p);
    int n = 0, start = 0;
    for (int i = 0; s[i]; i++)
        if (s[i] == '\\' || s[i] == ':')
            start = i + 1;
    for (int i = start; s[i] && s[i] != '.' && n < 15; i++)
        name[n++] = s[i];
    name[n] = 0;
    struct w16mod *m = w16_find(name);
    if (!m && w16_builtin(name))    /* ours are always loaded */
        m = w16_open(name);
    /* MGAXDD.DRV asks for "mgapdx64.drv", whose module is called DISPLAY */
    if (!m && s[start])
        m = w16_find_file(s + start);
    if (w16_trace)
        w16_log("GetModuleHandle(%x \"%s\") -> %x", p, s, m ? m->hmod : 0);
    return m ? m->hmod : 0;
}

static u32 GetModuleFileName16(struct w16frame *f)    /* (h, buf, n) */
{
    struct w16mod *m = w16_by_handle(A(f, 6));
    char *b = P(f, 2);
    u16 n = A(f, 0);
    if (!m || !b || !n)
        return 0;
    strncpy_(b, m->builtin ? m->name : m->path, n);
    return (u32)strlen(b);
}

static u32 GetProcAddress16(struct w16frame *f)   /* (h, name) */
{
    struct w16mod *m = w16_by_handle(A(f, 4));
    segptr p = D(f, 0);
    u32 r = !m ? 0 : !SELOF(p) ? w16_proc(m, OFFOF(p)) : w16_proc_name(m, w16_lin(p));
    if (w16_trace) {
        if (SELOF(p))
            w16_log("GetProcAddress(%x, %s) -> %x", A(f, 4), w16_lin(p), r);
        else
            w16_log("GetProcAddress(%x, #%d) -> %x", A(f, 4), OFFOF(p), r);
    }
    return r;
}

/* LoadLibrary(name): a name without a directory is looked for as given,
 * then next to the calling module, then in the system directory */
struct w16mod *w16_load_lib(const char *name, u16 caller_cs)
{
    struct w16mod *m = 0;
    int bare = 1;
    for (const char *p = name; *p; p++)
        if (*p == '\\' || *p == '/' || *p == ':')
            bare = 0;
    if (bare) {                     /* "WIN87EM.DLL": a module loaded or built in */
        char mod[9];
        int i = 0;
        while (name[i] && name[i] != '.' && i < 8) {
            mod[i] = (char)(name[i] >= 'a' && name[i] <= 'z' ? name[i] - 32 : name[i]);
            i++;
        }
        mod[i] = 0;
        if (!name[i] || name[i] == '.')
            if (w16_find(mod) || w16_builtin(mod))
                m = w16_open(mod);
    }
    if (!m)
        m = w16_load(name);
    char path[160];
    struct w16mod *caller = bare && !m ? w16_by_sel(caller_cs) : 0;
    if (caller) {
        strncpy_(path, caller->path, sizeof path - 16);
        int cut = 0;
        for (int i = 0; path[i]; i++)
            if (path[i] == '\\' || path[i] == '/' || path[i] == ':')
                cut = i + 1;
        path[cut] = 0;
        if (cut && strlen(path) + strlen(name) < sizeof path) {
            strncpy_(path + cut, name, sizeof path - (unsigned)cut);
            m = w16_load(path);
        }
    }
    if (!m && bare)
        m = w16_load_system(name);
    return m;
}

static u32 LoadLibrary16(struct w16frame *f)
{
    const char *name = P(f, 0);
    struct w16mod *m = name ? w16_load_lib(name, f->cs) : 0;
    return m ? mod_handle(m) : 2;
}

/* ------------------------------------------------------------ resources */

#define MAXRES 64
static struct { struct w16mod *m; u32 off, len; u16 sel; } res[MAXRES];

static u32 FindResource16(struct w16frame *f)     /* (h, name, type) */
{
    struct w16mod *m = w16_by_handle(A(f, 8));
    u32 off, len;
    if (!m || !w16_resource(m, D(f, 0), D(f, 4), &off, &len))
        return 0;
    for (int i = 0; i < MAXRES; i++)
        if (res[i].m == m && res[i].off == off)
            return (u32)i + 1;
    for (int i = 0; i < MAXRES; i++)
        if (!res[i].m) {
            res[i].m = m;
            res[i].off = off;
            res[i].len = len;
            return (u32)i + 1;
        }
    return 0;
}

static u32 LoadResource16(struct w16frame *f)     /* (h, hres) */
{
    u16 i = A(f, 0);
    if (!i || i > MAXRES || !res[i - 1].m)
        return 0;
    i--;
    if (!res[i].sel) {
        res[i].sel = galloc(res[i].len, 0);
        int g = gfind(res[i].sel);
        if (g < 0)
            return 0;
        memcpy((void *)glob[g].lin, res[i].m->image + res[i].off, res[i].len);
    }
    return res[i].sel;
}

void w16_res_drop(struct w16mod *m)
{
    for (int i = 0; i < MAXRES; i++)
        if (res[i].m == m) {
            if (res[i].sel)
                w16_gfree(res[i].sel);
            memset(&res[i], 0, sizeof res[i]);
        }
}

static u32 SizeofResource16(struct w16frame *f)   /* (h, hres) */
{
    u16 i = A(f, 0);
    return i && i <= MAXRES && res[i - 1].m ? res[i - 1].len : 0;
}

/* AccessResource(h, hres): the module's file, open for reading, at the
 * resource; the caller closes it. Delphi 1 loads its forms this way. */
static u32 AccessResource16(struct w16frame *f)
{
    u16 i = A(f, 0);
    if (!i || i > MAXRES || !res[i - 1].m)
        return 0xFFFF;
    HANDLE h = CreateFileA(res[i - 1].m->path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE)
        SetFilePointer(h, (LONG)res[i - 1].off, NULL, FILE_BEGIN);
    return w16_file_new(h);
}

/* -------------------------------------------------------------- strings */

static u32 lstrcpy16(struct w16frame *f)          /* (dst, src) */
{
    char *d = P(f, 4), *s = P(f, 0);
    if (d && s)
        while ((*d++ = *s++)) { }
    return D(f, 4);
}

static u32 lstrcat16(struct w16frame *f)
{
    char *d = P(f, 4), *s = P(f, 0);
    if (d && s) {
        while (*d) d++;
        while ((*d++ = *s++)) { }
    }
    return D(f, 4);
}

static u32 lstrlen16(struct w16frame *f) { char *s = P(f, 0); return s ? (u32)strlen(s) : 0; }

static u32 OutputDebugString16(struct w16frame *f)
{
    char *s = P(f, 0);
    if (s) {
        char b[128];
        int n = 0;
        for (; *s && n < 126; s++)
            if (*s != '\r' && *s != '\n')
                b[n++] = *s;
        b[n] = 0;
        if (n)
            w16_log("debug: %s", b);
    }
    return 0;
}

/* --------------------------------------------------- profiles, registry */

static u32 GetPrivateProfileInt16(struct w16frame *f)     /* (app, key, def, file) */
{
    u32 r = (u16)GetPrivateProfileIntA(P(f, 10), P(f, 6), (s16)A(f, 4), P(f, 0));
    if (w16_trace)
        w16_log("GetPrivateProfileInt([%s] %s, %d, %s) -> %d", P(f, 10) ? P(f, 10) : "", P(f, 6) ? P(f, 6) : "",
                (s16)A(f, 4), P(f, 0) ? P(f, 0) : "", (int)r);
    return r;
}

static u32 GetPrivateProfileString16(struct w16frame *f)  /* (app, key, def, buf, n, file) */
{
    return GetPrivateProfileStringA(P(f, 18), P(f, 14), P(f, 10), P(f, 6), A(f, 4), P(f, 0));
}

static u32 WritePrivateProfileString16(struct w16frame *f) /* (app, key, s, file) */
{
    if (w16_trace)
        w16_log("WritePrivateProfileString([%s] %s=%s, %s)", P(f, 12) ? P(f, 12) : "", P(f, 8) ? P(f, 8) : "",
                P(f, 4) ? P(f, 4) : "", P(f, 0) ? P(f, 0) : "");
    return WritePrivateProfileStringA(P(f, 12), P(f, 8), P(f, 4), P(f, 0));
}

static u32 GetProfileInt16(struct w16frame *f)            /* (app, key, def) */
{
    u32 r = (u16)GetProfileIntA(P(f, 6), P(f, 2), (s16)A(f, 0));
    if (w16_trace)
        w16_log("GetProfileInt([%s] %s, %d) -> %d", P(f, 6) ? P(f, 6) : "", P(f, 2) ? P(f, 2) : "", (s16)A(f, 0), (int)r);
    return r;
}

static u32 GetProfileString16(struct w16frame *f)         /* (app, key, def, buf, n) */
{
    return GetProfileStringA(P(f, 14), P(f, 10), P(f, 6), P(f, 2), A(f, 0));
}

static u32 GetWindowsDirectory16(struct w16frame *f) { return GetWindowsDirectoryA(P(f, 2), A(f, 0)); }
static u32 GetSystemDirectory16(struct w16frame *f) { return GetSystemDirectoryA(P(f, 2), A(f, 0)); }

/* A mini-VDD may rebase a data selector onto pages it shares with the
 * driver in the system arena. The registry accepts only client buffers.
 * Stage names there, with the same bound as kernel/regapi.c's ustr.
 * Win16 calls are serialized. No registry entry below takes two names. */
static const char *reg_name(segptr p)
{
    static char name[1024];
    const char *s = w16_lin(p);
    if ((u32)s < 0xC0000000u)
        return s;
    u32 limit = w16_sel_limit(SELOF(p));
    for (u32 i = 0; i < sizeof name && OFFOF(p) + i <= limit; i++)
        if (!(name[i] = s[i]))
            return name;
    return s;                       /* let the registry reject it */
}

/* handles are 32-bit on both sides; the predefined keys are the same */
static u32 RegOpenKey16(struct w16frame *f)       /* (hkey, sub, phkey) */
{
    HKEY k = 0;
    LONG r = RegOpenKeyA((HKEY)D(f, 8), reg_name(D(f, 4)), &k);
    if (r == ERROR_FILE_NOT_FOUND)
        r = ERROR_CANTOPEN;
    if (P(f, 0))
        *(u32 *)P(f, 0) = (u32)k;
    if (w16_trace)
        w16_log("RegOpenKey(%x, %s) -> %d, %x", D(f, 8), P(f, 4) ? P(f, 4) : "", (int)r, (u32)k);
    return (u32)r;
}

static u32 RegCreateKey16(struct w16frame *f)
{
    HKEY k = 0;
    LONG r = RegCreateKeyA((HKEY)D(f, 8), reg_name(D(f, 4)), &k);
    if (P(f, 0))
        *(u32 *)P(f, 0) = (u32)k;
    if (w16_trace)
        w16_log("RegCreateKey(%x, %s) -> %d, %x", D(f, 8), P(f, 4) ? P(f, 4) : "", (int)r, (u32)k);
    return (u32)r;
}

static u32 RegCloseKey16(struct w16frame *f)
{
    if (w16_trace)
        w16_log("RegCloseKey(%x)", D(f, 0));
    return (u32)RegCloseKey((HKEY)D(f, 0));
}

static u32 RegQueryValue16(struct w16frame *f)    /* (hkey, sub, buf, pcb) */
{
    /* data goes through our own buffer: only what the value holds is
     * written back, whatever *pcb claims (see RegEnumKey16) */
    static char data[4096];
    u32 *pcb = (u32 *)P(f, 0);
    LONG cb = sizeof data;
    LONG r = RegQueryValueA((HKEY)D(f, 12), reg_name(D(f, 8)), data, &cb);
    if (!r && P(f, 4)) {
        if (!pcb || (u32)cb > *pcb)
            r = 234;                /* ERROR_MORE_DATA */
        else
            memcpy(P(f, 4), data, (u32)cb);
    }
    if (pcb)
        *pcb = (u32)cb;
    return (u32)r;
}

static u32 RegQueryValueEx16(struct w16frame *f)  /* (hkey, name, res, ptype, data, pcb) */
{
    static BYTE data[4096];
    u32 *pcb = (u32 *)P(f, 0);
    BYTE *out = (BYTE *)P(f, 4);
    DWORD cb = sizeof data, type = 0;
    /* Pass the caller's capacity through the staging buffer. Dynamic
     * device keys and stored values differ on short reads. */
    if (out && pcb && *pcb < cb)
        cb = *pcb;
    LONG r = RegQueryValueExA((HKEY)D(f, 20), reg_name(D(f, 16)), 0, &type, out ? data : NULL, &cb);
    /* Win16 distinguishes an absent value from a failed key open.
     * Clear the type but leave the caller's length and data alone. */
    if (r == ERROR_FILE_NOT_FOUND) {
        if (P(f, 8))
            *(u32 *)P(f, 8) = REG_NONE;
        r = ERROR_CANTREAD;
    }
    if (!r && out) {
        if (!pcb || cb > *pcb)
            r = 234;                /* ERROR_MORE_DATA */
        else
            memcpy(out, data, cb);
    }
    if (w16_trace)
        w16_log("RegQueryValueEx(%x, %s) -> %d", D(f, 20), P(f, 16) ? P(f, 16) : "", (int)r);
    if (!r || r == 234) {
        if (P(f, 8))
            *(u32 *)P(f, 8) = type;
        if (pcb)
            *pcb = cb;
    }
    return (u32)r;
}

static u32 RegSetValueEx16(struct w16frame *f)    /* (hkey, name, res, type, data, cb) */
{
    if (w16_trace)
        w16_log("RegSetValueEx(%x, %s, type %d, %d bytes%s%s)", D(f, 20), P(f, 16) ? P(f, 16) : "", D(f, 8), D(f, 0),
                D(f, 8) == 1 ? ": " : "", D(f, 8) == 1 && P(f, 4) ? P(f, 4) : "");
    if (w16_trace && D(f, 8) == 4 && P(f, 4))
        w16_log("  = %x", *(u32 *)P(f, 4));
    segptr p = D(f, 4);
    const BYTE *data = w16_lin(p);
    u32 cb = D(f, 0);
    BYTE *copy = NULL;
    if ((u32)data >= 0xC0000000u && cb) {
        u32 limit = w16_sel_limit(SELOF(p));
        if (OFFOF(p) > limit || cb - 1 > limit - OFFOF(p))
            return ERROR_INVALID_PARAMETER;
        copy = HeapAlloc(GetProcessHeap(), 0, cb);
        if (!copy)
            return ERROR_NOT_ENOUGH_MEMORY;
        memcpy(copy, data, cb);
        data = copy;
    }
    LONG r = RegSetValueExA((HKEY)D(f, 20), reg_name(D(f, 16)), 0, D(f, 8), data, cb);
    if (copy)
        HeapFree(GetProcessHeap(), 0, copy);
    return (u32)r;
}

static u32 RegEnumKey16(struct w16frame *f)       /* (hkey, index, buf, cb) */
{
    /* through our own buffer: a driver may pass cb larger than what is
     * left of its stack segment, and only the name is written back */
    char name[260];
    char *buf = P(f, 4);
    u32 cb = D(f, 0);
    u32 r = (u32)RegEnumKeyA((HKEY)D(f, 12), D(f, 8), name, sizeof name);
    if (!r) {
        u32 n = (u32)strlen(name) + 1;
        if (!buf || n > cb)
            r = 234;                /* ERROR_MORE_DATA */
        else
            memcpy(buf, name, n);
    }
    if (w16_trace)
        w16_log("RegEnumKey(%x, %u) -> %d %s", D(f, 12), D(f, 8), (int)r, r ? "" : name);
    return r;
}

static u32 RegDeleteKey16(struct w16frame *f)
{
    LONG r = RegDeleteKeyA((HKEY)D(f, 4), reg_name(D(f, 0)));
    if (w16_trace)
        w16_log("RegDeleteKey(%x, %s) -> %d", D(f, 4), P(f, 0) ? P(f, 0) : "", (int)r);
    return (u32)r;
}

static u32 RegDeleteValue16(struct w16frame *f)
{
    LONG r = RegDeleteValueA((HKEY)D(f, 4), reg_name(D(f, 0)));
    if (w16_trace)
        w16_log("RegDeleteValue(%x, %s) -> %d", D(f, 4), P(f, 0) ? P(f, 0) : "", (int)r);
    return (u32)r;
}
static u32 RegFlushKey16(struct w16frame *f) { return (u32)RegFlushKey((HKEY)D(f, 0)); }

static u32 RegSetValue16(struct w16frame *f)      /* (hkey, sub, type, data, cb) */
{
    return (u32)RegSetValueA((HKEY)D(f, 16), reg_name(D(f, 12)), D(f, 8), P(f, 4), D(f, 0));
}

/* (hkey, index, name, pcbname, reserved, ptype, data, pcbdata) */
static u32 RegEnumValue16(struct w16frame *f)
{
    static char name[260];
    static BYTE data[4096];
    u32 *pcn = (u32 *)P(f, 16), *pcd = (u32 *)P(f, 0);
    DWORD cn = sizeof name, cd = sizeof data, type = 0;
    LONG r = RegEnumValueA((HKEY)D(f, 28), D(f, 24), name, &cn, 0, &type, data, &cd);
    if (!r) {
        if (!P(f, 20) || !pcn || cn + 1 > *pcn || (P(f, 4) && (!pcd || cd > *pcd)))
            r = 234;                /* ERROR_MORE_DATA */
        else {
            memcpy(P(f, 20), name, cn + 1);
            if (P(f, 4))
                memcpy(P(f, 4), data, cd);
        }
    }
    if (w16_trace)
        w16_log("RegEnumValue(%x, %u) -> %d %s", D(f, 28), D(f, 24), (int)r, r ? "" : name);
    if (!r || r == 234) {
        if (pcn)
            *pcn = cn;
        if (P(f, 8))
            *(u32 *)P(f, 8) = type;
        if (pcd)
            *pcd = cd;
    }
    return (u32)r;
}

/* ------------------------------------------------ 32-bit DLLs (WOW32) */

/* The generic thunk entry points: a 16-bit driver loads its 32-bit
 * companion DLL (DirectDraw HAL, helpers) into the process W16HOST runs
 * in. Handles are the Win32 module handles. KERNEL.513-515 also leave
 * the full result in EAX. The dispatcher fills AX and DX, preserving
 * the high word of EAX (docs/cleanroom/win16-thunks.md, section 7.6). */
static u32 LoadLibraryEx32W16(struct w16frame *f)  /* (name, hfile, flags) */
{
    char *n = P(f, 8);
    HMODULE h = n ? LoadLibraryA(n) : 0;
    if (w16_trace)
        w16_log("LoadLibraryEx32W(%s) -> %x", n ? n : "?", (u32)h);
    f->eax = (u32)h;
    return f->eax;
}

static u32 FreeLibrary32W16(struct w16frame *f)
{
    f->eax = FreeLibrary((HMODULE)D(f, 0));
    return f->eax;
}

static u32 GetProcAddress32W16(struct w16frame *f) /* (hmod, name) */
{
    segptr p = D(f, 0);
    const char *n = SELOF(p) ? (const char *)w16_lin(p) : (const char *)(u32)OFFOF(p);
    HMODULE h = (HMODULE)D(f, 4);
    f->eax = (u32)GetProcAddress(h, n);
    if (w16_trace && SELOF(p) && n)
        w16_log("GetProcAddress32W(%x, %s) -> %x", (u32)h, n, f->eax);
    return f->eax;
}

static u32 GetVDMPointer32W16(struct w16frame *f)  /* (segptr, mode): flat address */
{
    return (u32)w16_lin(D(f, 2));
}

/* CallProc32W(p1, ..., pn, proc, convert, n), Pascal, so the 16-bit caller
 * pushes p1 first: calls the 32-bit proc(p1, ..., pn); bit i of convert
 * marks parameter n - i as a 16:16 pointer to translate */
static u32 CallProc32W16(struct w16frame *f)
{
    u32 n = D(f, 0), conv = D(f, 4), proc = D(f, 8);
    if (n > 32)
        n = 32;
    u32 a[32];
    for (u32 i = 0; i < n; i++) {
        u32 v = D(f, 12 + 4 * (n - 1 - i));            /* parameter i + 1 */
        if (conv & (1u << (n - 1 - i)))
            v = (u32)w16_lin(v);
        a[i] = v;
    }
    w16_pop = (int)(12 + 4 * n);
    if (w16_trace)
        w16_log("CallProc32W(%x, %u params, convert %x)", proc, n, conv);
    if (!proc)
        return 0;
    u32 r;
    /* stdcall: push the parameters last to first */
    __asm__ volatile(
        "movl %%esp, %%esi\n\t"
        "1: testl %%ecx, %%ecx\n\t"
        "jz 2f\n\t"
        "decl %%ecx\n\t"
        "pushl (%%edx,%%ecx,4)\n\t"
        "jmp 1b\n\t"
        "2: call *%%ebx\n\t"
        "movl %%esi, %%esp"
        : "=a"(r)
        : "c"(n), "d"(a), "b"(proc)
        : "esi", "edi", "memory", "cc");
    return r;
}

/* ----------------------------------------------------------- local heap */

/* A module's local heap: blocks inside its automatic data segment, from
 * the end of its data (or where LocalInit puts it) for the NE header's
 * heap size. The block list is kept outside the segment (our choice), so
 * a handle is the block's near address, moveable or not, and LocalLock
 * returns it unchanged: nothing moves. */
#define MAXLHEAP 16
#define MAXLBLK 512
#define LMEM_MOVEABLE_ 0x0002
#define LMEM_ZEROINIT_ 0x0040
static struct lheap {
    u16 sel;
    u32 start, end;
    int n;
    struct { u16 off, size; } b[MAXLBLK];       /* by address */
} lheaps[MAXLHEAP];

static struct lheap *lheap_of(u16 sel, int make)
{
    sel |= 7;
    for (int i = 0; i < MAXLHEAP; i++)
        if (lheaps[i].sel == sel)
            return &lheaps[i];
    if (!make)
        return 0;
    /* the module's heap, as its NE header sizes it */
    struct w16mod *m = w16_by_sel(sel);
    u32 start = 0, len = 0;
    if (m)
        for (int k = 0; k < m->nseg; k++)
            if (m->seg[k].sel == sel && m->seg[k].heaplen) {
                start = m->seg[k].heap;
                len = m->seg[k].heaplen;
            }
    if (!len)
        return 0;
    for (int i = 0; i < MAXLHEAP; i++)
        if (!lheaps[i].sel) {
            struct lheap *h = &lheaps[i];
            h->sel = sel;
            h->start = (start + 3) & ~3u;
            h->end = start + len;
            if (h->end > w16_sel_limit(sel) + 1)
                h->end = w16_sel_limit(sel) + 1;
            h->n = 0;
            return h;
        }
    return 0;
}

static int lfind(const struct lheap *h, u16 off)
{
    for (int i = 0; i < h->n; i++)
        if (h->b[i].off == off)
            return i;
    return -1;
}

static u16 lalloc(struct lheap *h, u32 size, int zero)
{
    size = (size + 3) & ~3u;
    if (!size)
        size = 4;
    if (h->n >= MAXLBLK)
        return 0;
    u32 at = h->start;
    int i = 0;
    for (; i < h->n; i++) {
        if (h->b[i].off - at >= size)
            break;
        at = h->b[i].off + h->b[i].size;
    }
    if (at + size > h->end)
        return 0;
    memmove(&h->b[i + 1], &h->b[i], (u32)(h->n - i) * sizeof h->b[0]);
    h->b[i].off = (u16)at;
    h->b[i].size = (u16)size;
    h->n++;
    if (zero)
        memset((u8 *)w16_sel_base(h->sel) + at, 0, size);
    return (u16)at;
}

/* LocalInit(segment, start, end): segment 0 is the caller's DS; start 0
 * puts the heap after the segment's data, end then being its size */
static u32 LocalInit16(struct w16frame *f)
{
    u16 sel = A(f, 4) ? A(f, 4) : (u16)f->ds;
    u32 start = A(f, 2), end = A(f, 0);
    struct lheap *h = lheap_of(sel, 0);
    if (!h)
        h = lheap_of(sel, 1);
    if (!h) {                       /* a segment with no heap in its header */
        for (int i = 0; i < MAXLHEAP && !h; i++)
            if (!lheaps[i].sel)
                h = &lheaps[i];
        if (!h || !start)
            return 0;
        h->sel = sel | 7;
    }
    if (start) {
        h->start = (start + 3) & ~3u;
        h->end = end + 1;
    } else if (end) {
        h->end = h->start + end;
    }
    if (h->end > w16_sel_limit(sel) + 1)
        h->end = w16_sel_limit(sel) + 1;
    h->n = 0;
    return 1;
}

static u32 LocalAlloc16(struct w16frame *f)       /* (flags, size) */
{
    struct lheap *h = lheap_of((u16)f->ds, 1);
    u16 r = h ? lalloc(h, A(f, 0), A(f, 2) & LMEM_ZEROINIT_) : 0;
    if (w16_trace)
        w16_log("LocalAlloc(%x, %u) in %x -> %x", A(f, 2), A(f, 0), (u16)f->ds, r);
    return r;
}

static u32 LocalFree16(struct w16frame *f)
{
    struct lheap *h = lheap_of((u16)f->ds, 0);
    int i = h ? lfind(h, A(f, 0)) : -1;
    if (i < 0)
        return A(f, 0);
    memmove(&h->b[i], &h->b[i + 1], (u32)(h->n - i - 1) * sizeof h->b[0]);
    h->n--;
    return 0;
}

static u32 LocalReAlloc16(struct w16frame *f)     /* (h, size, flags) */
{
    struct lheap *h = lheap_of((u16)f->ds, 0);
    u16 old = A(f, 4);
    u32 size = (A(f, 2) + 3u) & ~3u, flags = A(f, 0);
    int i = h ? lfind(h, old) : -1;
    if (i < 0)
        return 0;
    if (!size)
        size = 4;
    u32 osize = h->b[i].size, limit = i + 1 < h->n ? h->b[i + 1].off : h->end;
    if (old + size <= limit) {      /* in place */
        if (size > osize && (flags & LMEM_ZEROINIT_))
            memset((u8 *)w16_sel_base(h->sel) + old + osize, 0, size - osize);
        h->b[i].size = (u16)size;
        return old;
    }
    if (!(flags & LMEM_MOVEABLE_))
        return 0;
    u16 n = lalloc(h, size, flags & LMEM_ZEROINIT_);
    if (!n)
        return 0;
    u8 *base = (u8 *)w16_sel_base(h->sel);
    memmove(base + n, base + old, osize);
    i = lfind(h, old);
    memmove(&h->b[i], &h->b[i + 1], (u32)(h->n - i - 1) * sizeof h->b[0]);
    h->n--;
    return n;
}

static u32 LocalSize16(struct w16frame *f)
{
    struct lheap *h = lheap_of((u16)f->ds, 0);
    int i = h ? lfind(h, A(f, 0)) : -1;
    return i < 0 ? 0 : h->b[i].size;
}

/* ------------------------------------------------------------ files */

static HANDLE fh(u16 h) { return w16_file(h); }

static u32 small_handle(HANDLE h) { return w16_file_new(h); }

static u32 rw(u16 h, void *buf, u32 n, int write)
{
    DWORD done = 0;
    if (!buf && n)
        return 0xFFFFFFFFu;
    BOOL ok = write ? WriteFile(fh(h), buf, n, &done, NULL) : ReadFile(fh(h), buf, n, &done, NULL);
    return ok ? done : 0xFFFFFFFFu;
}

/* a count cut to what the buffer's selector reaches: Windows would
 * fault on the selector's limit; here the read would land in the
 * memory past the block (another program's heap, in the shared arena) */
static u32 fit(segptr p, u32 n)
{
    u32 lim = w16_sel_limit(SELOF(p));
    u32 room = OFFOF(p) <= lim ? lim - OFFOF(p) + 1 : 0;
    if (n > room) {
        w16_log("file I/O of %x bytes at %x:%x cut to %x (the end of the block)", n, SELOF(p), OFFOF(p), room);
        n = room;
    }
    return n;
}

static u32 lread16(struct w16frame *f) { u32 r = rw(A(f, 6), P(f, 2), fit(D(f, 2), A(f, 0)), 0); return r == 0xFFFFFFFFu ? 0xFFFF : r; }
static u32 lwrite16(struct w16frame *f) { u32 r = rw(A(f, 6), P(f, 2), fit(D(f, 2), A(f, 0)), 1); return r == 0xFFFFFFFFu ? 0xFFFF : r; }
static u32 hread16(struct w16frame *f)
{
    u32 got = rw(A(f, 8), P(f, 4), fit(D(f, 4), D(f, 0)), 0);
    if (w16_trace)
        w16_log("_hread(%x, %x, %x) -> %x", A(f, 8), D(f, 4), D(f, 0), got);
    return got;
}
static u32 hwrite16(struct w16frame *f) { return rw(A(f, 8), P(f, 4), fit(D(f, 4), D(f, 0)), 1); }

static u32 llseek16(struct w16frame *f)          /* (h, offset, origin) */
{
    DWORD r = SetFilePointer(fh(A(f, 6)), (LONG)D(f, 2), NULL, A(f, 0));
    return r;
}

static u32 lcreat16(struct w16frame *f)          /* (path, attributes) */
{
    const char *path = P(f, 2);
    if (!path)
        return 0xFFFF;
    return small_handle(CreateFileA(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                                    CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL));
}

/* OpenFile(name, OFSTRUCT, style): KERNEL32's, whose OFSTRUCT is the
 * same 136 bytes */
static u32 OpenFile16(struct w16frame *f)
{
    const char *name = P(f, 6);
    OFSTRUCT *of = (OFSTRUCT *)P(f, 2);
    u16 style = A(f, 0);
    if (!of)
        return 0xFFFF;
    HFILE r = OpenFile(name ? name : "", of, style);
    if (w16_trace)
        w16_log("OpenFile(%s, %x) -> %x", name ? name : "", style, (u32)r);
    if (r == HFILE_ERROR)
        return 0xFFFF;
    if (style & (OF_EXIST | OF_PARSE | OF_DELETE))
        return 1;
    return small_handle((HANDLE)r);
}

/* --------------------------------------------------- pointers, modules */

/* IsBad*Ptr: a pointer whose selector is not valid or too short */
static int bad_ptr(segptr p, u32 n, int write, int code)
{
    u16 sel = SELOF(p);
    if (!(sel & 4) || !w16_sel_base(sel))
        return 1;
    u16 ar = w16_sel_rights(sel);
    if (!(ar & 0x80))               /* not present */
        return 1;
    if (code ? !(ar & 0x08) : (write && ((ar & 0x08) || !(ar & 0x02))))
        return 1;
    return n && (u32)OFFOF(p) + n - 1 > w16_sel_limit(sel);
}

static u32 bad_logged(segptr p, u32 n, int write)
{
    int r = bad_ptr(p, n, write, 0);
    if (r && w16_trace)
        w16_log("IsBad%sPtr(%x, %x): bad", write ? "Write" : "Read", p, n);
    return (u32)r;
}
static u32 IsBadReadPtr16(struct w16frame *f) { return bad_logged(D(f, 2), A(f, 0), 0); }
static u32 IsBadWritePtr16(struct w16frame *f) { return bad_logged(D(f, 2), A(f, 0), 1); }
static u32 IsBadCodePtr16(struct w16frame *f) { return (u32)bad_ptr(D(f, 0), 1, 0, 1); }

/* GetExePtr(handle): the module of an instance, module or segment handle */
static u32 GetExePtr16(struct w16frame *f)
{
    u16 h = A(f, 0);
    struct w16mod *m = w16_by_handle(h);
    if (!m)
        m = w16_by_sel(h);
    return m ? m->hmod : 0;
}

/* GetFreeSpace(flags): the free memory, as KERNEL32 sees it */
static u32 GetFreeSpace16(struct w16frame *f)
{
    MEMORYSTATUS ms;
    ms.dwLength = sizeof ms;
    GlobalMemoryStatus(&ms);
    return ms.dwAvailPhys;
}

static u32 GlobalFlags16(struct w16frame *f)
{
    int i = gfind(A(f, 0));
    if (i < 0)
        return 0;
    return (glob[i].size ? 0 : GMEM_DISCARDED) |
           (glob[i].discardable ? GMEM_DISCARDABLE : 0) | glob[i].locks;
}

/* hmemcpy(dest, src, count): our huge pointers are flat behind one selector */
static u32 hmemcpy16(struct w16frame *f)
{
    void *d = P(f, 8), *s = P(f, 4);
    if (d && s && D(f, 0))
        memmove(d, s, D(f, 0));
    return 0;
}

/* MapSL(16:16) -> flat; MapLS(flat) -> a new 16:16 alias of 64 KiB;
 * UnMapLS frees it */
static u32 MapSL16(struct w16frame *f) { return (u32)w16_lin(D(f, 0)); }
static u32 MapLS16(struct w16frame *f)
{
    u32 lin = D(f, 0);
    return lin ? SEGPTR(w16_sel_new(lin, 0xFFFF, 0), 0) : 0;
}
static u32 UnMapLS16(struct w16frame *f)
{
    if (SELOF(D(f, 0)))
        w16_sel_free(SELOF(D(f, 0)));
    return 0;
}

/* lstrcpyn(dest, src, n): at most n - 1 characters and a zero; dest */
static u32 lstrcpyn16(struct w16frame *f)
{
    char *d = P(f, 6);
    const char *src = P(f, 2);
    int n = (s16)A(f, 0);
    if (!d || n <= 0)
        return D(f, 6);
    int i = 0;
    for (; src && i < n - 1 && src[i]; i++)
        d[i] = src[i];
    d[i] = 0;
    return D(f, 6);
}

static u32 DiagOutput16(struct w16frame *f)
{
    if (P(f, 0))
        w16_log("DiagOutput: %s", P(f, 0));
    return 0;
}

static u32 WriteProfileString16(struct w16frame *f)  /* (app, key, string) */
{
    return WriteProfileStringA(P(f, 8), P(f, 4), P(f, 0)) ? 1 : 0;
}

/* _CallProcEx32W(nParams, convert, proc, p1, ..., pn), C calling
 * convention: the caller pops. Bit i of convert marks parameter i + 1
 * as a 16:16 pointer to translate; nParams' top bit (CPEX_DEST_CDECL)
 * says the 32-bit procedure is cdecl, which makes no difference here. */
static u32 CallProcEx32W16(struct w16frame *f)
{
    u32 n = D(f, 0) & 0x7FFFFFFFu, conv = D(f, 4), proc = D(f, 8);
    if (n > 32)
        n = 32;
    u32 a[32];
    for (u32 i = 0; i < n; i++) {
        u32 v = D(f, 12 + 4 * i);
        if (conv & (1u << i))
            v = (u32)w16_lin(v);
        a[i] = v;
    }
    w16_pop = 0;
    if (!proc)
        return 0;
    u32 r;
    __asm__ volatile(
        "movl %%esp, %%esi\n\t"
        "1: testl %%ecx, %%ecx\n\t"
        "jz 2f\n\t"
        "decl %%ecx\n\t"
        "pushl (%%edx,%%ecx,4)\n\t"
        "jmp 1b\n\t"
        "2: call *%%ebx\n\t"
        "movl %%esi, %%esp"
        : "=a"(r)
        : "c"(n), "d"(a), "b"(proc)
        : "esi", "edi", "memory", "cc");
    return r;
}

/* ----------------------------------------------------------------- misc */

/* FatalExit(code) and FatalAppExit(flags, msg): the program cannot go on */
static u32 FatalExit16(struct w16frame *f)
{
    w16_log("FatalExit(%x)", A(f, 0));
    ExitProcess(0xFF);
    return 0;
}

static u32 FatalAppExit16(struct w16frame *f)
{
    const char *m = P(f, 0);
    w16_log("FatalAppExit(%x, %s)", A(f, 4), m ? m : "");
    ExitProcess(0xFF);
    return 0;
}

/* GetDOSEnvironment(): an empty environment */
static u32 GetDOSEnvironment16(struct w16frame *f)
{
    (void)f;
    static u16 sel;
    static char env[4];
    if (w16_task_env())                 /* a task's own (task16.c) */
        return (u32)w16_task_env() << 16;
    if (!sel)
        sel = w16_const_sel((u32)env);
    return (u32)sel << 16;
}

static u32 GetModuleUsage16(struct w16frame *f)
{
    struct w16mod *m = w16_by_handle(A(f, 0));
    return m ? m->refs : 0;
}

/* WinExec(cmd, show): starts the program as KERNEL32's WinExec does (a
 * Win32 program, or a Win16 one through W16RUN in a process of its own).
 * 16-bit installer stubs (InstallShield 5's SETUP.EXE) start their 32-bit
 * engine this way. Above 31 is success: Windows 98 returns the new
 * task's instance handle, a value the caller only compares with 32. */
static u32 WinExec16(struct w16frame *f)
{
    const char *c = P(f, 2);
    if (!c || !*c)
        return 2;
    UINT r = WinExec(c, A(f, 0));
    w16_log("WinExec(%s) = %u", c, r);
    return r > 31 ? 33 : (r ? r : 2);
}

/* DOS3Call: INT 21h with the caller's registers, as dos16.c serves it
 * (the carry flag does not come back through our entries: AX has the
 * DOS error then) */
static u32 DOS3Call16(struct w16frame *f)
{
    w16_carry = w16_int21(f) != 0;
    return (f->eax & 0xFFFF) | (f->edx << 16);
}

/* GetVersionEx(lpInfo): OSVERSIONINFO of Windows 98 (4.10.1998) */
static u32 GetVersionEx16(struct w16frame *f)
{
    u32 *v = (u32 *)P(f, 0);
    if (!v || v[0] < 20)
        return 0;
    v[1] = 4;
    v[2] = 10;
    v[3] = 0x040A07CEu;
    v[4] = 1;                       /* VER_PLATFORM_WIN32_WINDOWS */
    if (v[0] >= 21)
        ((char *)v)[20] = 0;
    return 1;
}

/* _lopen(path, mode) and _lclose(h): DOS handles of dos16.c */
static u32 lopen16(struct w16frame *f)
{
    const char *path = P(f, 2);
    u16 mode = A(f, 0);
    DWORD acc = (mode & 3) == 0 ? GENERIC_READ : (mode & 3) == 1 ? GENERIC_WRITE : GENERIC_READ | GENERIC_WRITE;
    HANDLE h = path ? CreateFileA(path, acc, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL)
                    : INVALID_HANDLE_VALUE;
    if (w16_trace)
        w16_log("_lopen(%s, %x) -> %x", path ? path : "", mode, (u32)h);
    return w16_file_new(h);
}

/* SetHandleCount(n): how many files the task may have open */
static u32 SetHandleCount16(struct w16frame *f)
{
    u16 n = A(f, 0);
    return n < 20 ? 20 : n > 255 ? 255 : n;
}

static u32 lclose16(struct w16frame *f)
{
    return w16_file_close(A(f, 0)) ? 0 : 0xFFFF;
}

/* One task per thread of the program (our choice). As in Windows, the
 * handle is the selector of a task database: S3's Savage4 driver takes
 * the program's name from it (docs/cleanroom/win16-thunks.md, section 3). */
#define TDB_SIZE 0x200
#define TDB_SELF 0x0C
#define TDB_VERSION 0x20
#define TDB_MODULE 0xF2                 /* 8 characters, zeros after a shorter name */
#define TDB_MAGIC 0xFA                  /* "TD" */
#define NTDB 64
static struct { DWORD tid; u16 sel; u8 *mem; } tdbs[NTDB];
static u32 tdb_next;

static void tdb_name(char name[8])
{
    struct w16mod *m = w16_task_mod();
    memset(name, 0, 8);
    if (m) {
        for (u32 i = 0; i < 8 && m->name[i]; i++)
            name[i] = m->name[i];
        return;
    }
    char path[MAX_PATH];
    path[0] = 0;
    GetModuleFileNameA(NULL, path, sizeof path);
    path[sizeof path - 1] = 0;
    const char *b = path;
    for (const char *p = path; *p; p++)
        if (*p == '\\' || *p == ':')
            b = p + 1;
    for (u32 i = 0; i < 8 && b[i] && b[i] != '.'; i++)
        name[i] = b[i] >= 'a' && b[i] <= 'z' ? (char)(b[i] - 32) : b[i];
}

static u16 task_handle(void)
{
    DWORD tid = GetCurrentThreadId();
    u32 k = NTDB;
    for (u32 i = 0; i < NTDB; i++) {
        if (tdbs[i].tid == tid)
            return tdbs[i].sel;
        if (!tdbs[i].tid && k == NTDB)
            k = i;
    }
    if (k == NTDB) {                    /* all taken, by threads that may have ended: the oldest */
        k = tdb_next;
        tdb_next = (tdb_next + 1) % NTDB;
    }
    if (!tdbs[k].mem) {
        u8 *m = mem_alloc(TDB_SIZE);
        u16 sel = m ? w16_sel_new((u32)m, TDB_SIZE - 1, 0) : 0;
        if (!sel)
            return 0;
        tdbs[k].mem = m;
        tdbs[k].sel = sel;
    }
    u8 *t = tdbs[k].mem;
    memset(t, 0, TDB_SIZE);
    *(u16 *)(t + TDB_SELF) = tdbs[k].sel;
    *(u16 *)(t + TDB_VERSION) = 0x040A;
    tdb_name((char *)t + TDB_MODULE);
    t[TDB_MAGIC] = 'T';
    t[TDB_MAGIC + 1] = 'D';
    tdbs[k].tid = tid;
    return tdbs[k].sel;
}

static u32 GetCurrentTask16(struct w16frame *f) { (void)f; return task_handle(); }

static u32 GetVersion16(struct w16frame *f) { (void)f; return 0x070A5F03u; }  /* DOS 7.10, Windows 3.95 */

/* As Windows 98 SE answers on a Pentium-class board (2C29h, observed;
 * docs/cleanroom/win16-display.md): WF_PMODE, WF_CPU486, WF_ENHANCED,
 * WF_80x87, WF_PAGING (800h) and 2000h. */
#define WINFLAGS 0x2C29

static u32 GetWinFlags16(struct w16frame *f) { (void)f; return WINFLAGS; }

static u32 ThunkConnect16(struct w16frame *f);
static u32 C16ThkSL01(struct w16frame *f);

/* Yield: other threads run (the driver waits for its hardware) */
static u32 Yield16(struct w16frame *f)
{
    (void)f;
    int l = w16_lock_drop();
    Sleep(0);
    w16_lock_take(l);
    return 0;
}

static u32 SetErrorMode16(struct w16frame *f) { return (u16)SetErrorMode(arg_w(f, 0)); }

static u32 GlobalWire16(struct w16frame *f) { return global_lock(A(f, 0), 1); }
static u32 GlobalUnWire16(struct w16frame *f)
{
    int i = gfind(A(f, 0));
    if (i < 0)
        return A(f, 0) != 0;
    if (glob[i].locks)
        glob[i].locks--;
    return glob[i].locks ? 0 : 0xFFFF;
}

/* WaitEvent(task): a task waits until it has an event; one thread runs
 * here, so it only lets others run (0: did not wait) */
static u32 WaitEvent16(struct w16frame *f)
{
    (void)f;
    int l = w16_lock_drop();
    Sleep(0);
    w16_lock_take(l);
    return 0;
}

/* MakeProcInstance(proc, instance): our modules' prologues load DS
 * themselves (patch_prologues), so the procedure is its own instance
 * thunk, as for DLLs on Windows 3.1; FreeProcInstance has nothing to free */
static u32 MakeProcInstance16(struct w16frame *f) { return D(f, 2); }

static u32 DebugBreak16(struct w16frame *f)
{
    w16_log("DebugBreak from %x:%x", f->cs, f->ip);
    return 0;
}

/* GetDriveType(drive 0 = A:): the Win16 values; a CD-ROM or RAM disk
 * reads as DRIVE_REMOTE (4) or DRIVE_FIXED (3) as on Windows 3.1 */
static u32 GetDriveType16(struct w16frame *f)
{
    char root[4] = { (char)('A' + (A(f, 0) & 31)), ':', '\\', 0 };
    switch (GetDriveTypeA(root)) {
    case DRIVE_REMOVABLE: return 2;
    case DRIVE_FIXED: case DRIVE_RAMDISK: return 3;
    case DRIVE_REMOTE: case DRIVE_CDROM: return 4;
    }
    return 0;
}

static u32 GetFileAttributes16(struct w16frame *f) { return GetFileAttributesA(P(f, 0)); }
static u32 SetFileAttributes16(struct w16frame *f) { return (u16)SetFileAttributesA(P(f, 4), D(f, 0)); }
static u32 GetLastError16(struct w16frame *f) { (void)f; return GetLastError(); }
static u32 IsDBCSLeadByte16(struct w16frame *f) { return (u16)IsDBCSLeadByte((BYTE)A(f, 0)); }

/* IsBadHugeReadPtr(ptr, size): a huge block is a run of tiled selectors */
static u32 IsBadHugeReadPtr16(struct w16frame *f)
{
    segptr p = D(f, 4);
    u32 n = D(f, 0);
    if (!SELOF(p))
        return 1;
    u32 lim = w16_sel_limit(SELOF(p));
    if ((u32)OFFOF(p) + (n ? n : 1) - 1 <= lim)
        return 0;
    /* past the first selector: the block must go on in the next tiles */
    u32 end = w16_sel_base(SELOF(p)) + OFFOF(p) + n - 1;
    u16 last = (u16)(SELOF(p) + ((OFFOF(p) + n - 1) >> 16) * 8);
    return w16_sel_base(last) + w16_sel_limit(last) < end;
}


/* ------------------------------------------- files and tasks (Win95's) */

u16 h16(u32 h);                     /* user16.c */
u32 h32(u16 h);
void h16_drop(u32 h);

static u32 CreateDirectory16(struct w16frame *f) { return (u16)CreateDirectoryA(P(f, 4), NULL); }
static u32 RemoveDirectory16(struct w16frame *f) { return (u16)RemoveDirectoryA(P(f, 0)); }
static u32 DeleteFile16(struct w16frame *f) { return (u16)DeleteFileA(P(f, 0)); }

/* FindFirstFile(pattern, WIN32_FIND_DATA *): the structure has the same
 * layout in 16-bit code; the handle is a 16-bit one, FFFFh none */
static u32 FindFirstFile16(struct w16frame *f)
{
    HANDLE h = FindFirstFileA(P(f, 4), (LPWIN32_FIND_DATAA)P(f, 0));
    return h == INVALID_HANDLE_VALUE ? 0xFFFF : h16((u32)h);
}

static u32 FindNextFile16(struct w16frame *f)
{
    return (u16)FindNextFileA((HANDLE)h32(A(f, 4)), (LPWIN32_FIND_DATAA)P(f, 0));
}

static u32 FindClose16(struct w16frame *f)
{
    HANDLE h = (HANDLE)h32(A(f, 0));
    BOOL r = FindClose(h);
    if (r)
        h16_drop((u32)h);
    return (u16)r;
}

/* GetTempDrive(drive): AL = the temporary folder's drive letter, AH = ':' */
static u32 GetTempDrive16(struct w16frame *f)
{
    char t[MAX_PATH];
    (void)f;
    u8 d = GetTempPathA(sizeof t, t) && t[1] == ':' ? (u8)(t[0] & ~0x20) : 'C';
    return d | (u32)':' << 8;
}

/* GetTempFileName(drive, prefix, unique, buffer): in the temporary folder
 * (with TF_FORCEDRIVE, 80h, the root of drive's letter) */
static u32 GetTempFileName16(struct w16frame *f)
{
    char dir[MAX_PATH];
    u8 drv = (u8)A(f, 10);
    char *buf = P(f, 0);
    if (!buf)
        return 0;
    if (drv & 0x80) {
        dir[0] = (char)(drv & 0x7F);
        if (dir[0] >= 'a' && dir[0] <= 'z')
            dir[0] = (char)(dir[0] - 32);
        dir[1] = ':'; dir[2] = '\\'; dir[3] = 0;
    } else if (!GetTempPathA(sizeof dir, dir)) {
        strncpy_(dir, "C:\\", sizeof dir);
    }
    return (u16)GetTempFileNameA(dir, P(f, 6) ? P(f, 6) : "~", A(f, 4), buf);
}

/* IsTask(task): the handle of a thread that runs */
static u32 IsTask16(struct w16frame *f)
{
    u16 t = A(f, 0);
    DWORD tid = 0;
    for (u32 i = 0; i < NTDB; i++)
        if (tdbs[i].tid && tdbs[i].sel == t)
            tid = tdbs[i].tid;
    if (!tid || tid == GetCurrentThreadId())
        return tid != 0;
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    THREADENTRY32 e;
    int found = 0;
    if (s == INVALID_HANDLE_VALUE)
        return 0;
    e.dwSize = sizeof e;
    for (BOOL ok = Thread32First(s, &e); ok && !found; ok = Thread32Next(s, &e))
        found = e.th32ThreadID == tid;
    CloseHandle(s);
    return (u32)found;
}

static const struct w16entry kernel_e[] = {
    { 144, 8, "CreateDirectory", CreateDirectory16, 0 },
    { 145, 4, "RemoveDirectory", RemoveDirectory16, 0 },
    { 146, 4, "DeleteFile", DeleteFile16, 0 },
    { 413, 8, "FindFirstFile", FindFirstFile16, 0 },
    { 414, 6, "FindNextFile", FindNextFile16, 0 },
    { 415, 2, "FindClose", FindClose16, 0 },
    { 92, 2, "GetTempDrive", GetTempDrive16, 0 },
    { 97, 12, "GetTempFileName", GetTempFileName16, 0 },
    { 320, 2, "IsTask", IsTask16, 0 },
    { 29, 0, "Yield", Yield16, 0 },
    { 30, 2, "WaitEvent", WaitEvent16, 0 },
    { 51, 6, "MakeProcInstance", MakeProcInstance16, 0 },
    { 52, 4, "FreeProcInstance", ret_zero, 0 },
    { 111, 2, "GlobalWire", GlobalWire16, 0 },
    { 112, 2, "GlobalUnWire", GlobalUnWire16, 0 },
    { 136, 2, "GetDriveType", GetDriveType16, 0 },
    { 148, 0, "GetLastError", GetLastError16, 0 },
    { 203, 0, "DebugBreak", DebugBreak16, 0 },
    { 207, 2, "IsDBCSLeadByte", IsDBCSLeadByte16, 0 },
    { 346, 8, "IsBadHugeReadPtr", IsBadHugeReadPtr16, 0 },
    { 420, 4, "GetFileAttributes", GetFileAttributes16, 0 },
    { 421, 8, "SetFileAttributes", SetFileAttributes16, 0 },
    { 107, 2, "SetErrorMode", SetErrorMode16, 0 },
    { 1, 2, "FatalExit", FatalExit16, 0 },
    { 3, 0, "GetVersion", GetVersion16, 0 },
    { 4, 6, "LocalInit", LocalInit16, 0 },
    { 5, 4, "LocalAlloc", LocalAlloc16, 0 },
    { 6, 6, "LocalReAlloc", LocalReAlloc16, 0 },
    { 7, 2, "LocalFree", LocalFree16, 0 },
    { 8, 2, "LocalLock", ret_arg0, 0 },
    { 9, 2, "LocalUnlock", ret_zero, 0 },
    { 10, 2, "LocalSize", LocalSize16, 0 },
    { 15, 6, "GlobalAlloc", GlobalAlloc16, 0 },
    { 16, 8, "GlobalReAlloc", GlobalReAlloc16, 0 },
    { 17, 2, "GlobalFree", GlobalFree16, 0 },
    { 18, 2, "GlobalLock", GlobalLock16, 0 },
    { 19, 2, "GlobalUnlock", GlobalUnlock16, 0 },
    { 20, 2, "GlobalSize", GlobalSize16, 0 },
    { 21, 2, "GlobalHandle", GlobalHandle16, 0 },
    { 22, 2, "GlobalFlags", GlobalFlags16, 0 },
    { 23, 2, "LockSegment", segment_handle, 0 },
    { 24, 2, "UnlockSegment", segment_handle, 0 },
    { 36, 0, "GetCurrentTask", GetCurrentTask16, 0 },
    { 47, 4, "GetModuleHandle", GetModuleHandle16, 0 },
    { 49, 8, "GetModuleFileName", GetModuleFileName16, 0 },
    { 48, 2, "GetModuleUsage", GetModuleUsage16, 0 },
    { 50, 6, "GetProcAddress", GetProcAddress16, 0 },
    { 57, 10, "GetProfileInt", GetProfileInt16, 0 },
    { 58, 18, "GetProfileString", GetProfileString16, 0 },
    { 59, 12, "WriteProfileString", WriteProfileString16, 0 },
    { 60, 10, "FindResource", FindResource16, 0 },
    { 61, 4, "LoadResource", LoadResource16, 0 },
    { 62, 2, "LockResource", GlobalLock16, 0 },
    { 63, 2, "FreeResource", ret_zero, 0 },
    { 64, 4, "AccessResource", AccessResource16, 0 },
    { 65, 4, "SizeofResource", SizeofResource16, 0 },
    { 74, 10, "OpenFile", OpenFile16, 0 },
    { 360, 10, "OpenFileEx", OpenFile16, 0 },
    { 81, 2, "_lclose", lclose16, 0 },
    { 82, 8, "_lread", lread16, 0 },
    { 83, 6, "_lcreat", lcreat16, 0 },
    { 84, 8, "_llseek", llseek16, 0 },
    { 85, 6, "_lopen", lopen16, 0 },
    { 86, 8, "_lwrite", lwrite16, 0 },
    { 88, 8, "lstrcpy", lstrcpy16, 0 },
    { 89, 8, "lstrcat", lstrcat16, 0 },
    { 90, 4, "lstrlen", lstrlen16, 0 },
    { 91, 0, "InitTask", InitTask16, 0 },
    { 95, 4, "LoadLibrary", LoadLibrary16, 0 },
    { 96, 2, "FreeLibrary", ret_zero, 0 },
    { 102, 0, "DOS3Call", DOS3Call16, 0 },
    { 113, 0, "__AHSHIFT", 0, 3 },
    { 114, 0, "__AHINCR", 0, 8 },
    { 115, 4, "OutputDebugString", OutputDebugString16, 0 },
    { 127, 14, "GetPrivateProfileInt", GetPrivateProfileInt16, 0 },
    { 128, 22, "GetPrivateProfileString", GetPrivateProfileString16, 0 },
    { 129, 16, "WritePrivateProfileString", WritePrivateProfileString16, 0 },
    { 131, 0, "GetDOSEnvironment", GetDOSEnvironment16, 0 },
    { 132, 0, "GetWinFlags", GetWinFlags16, 0 },
    { 133, 2, "GetExePtr", GetExePtr16, 0 },
    { 134, 6, "GetWindowsDirectory", GetWindowsDirectory16, 0 },
    { 135, 6, "GetSystemDirectory", GetSystemDirectory16, 0 },
    { 137, 6, "FatalAppExit", FatalAppExit16, 0 },
    { 149, 4, "GetVersionEx", GetVersionEx16, 0 },
    { 166, 6, "WinExec", WinExec16, 0 },
    { 169, 2, "GetFreeSpace", GetFreeSpace16, 0 },
    { 170, 2, "AllocCStoDSAlias", AllocCStoDSAlias16, 0 },
    { 171, 2, "AllocDStoCSAlias", AllocDStoCSAlias16, 0 },
    { 173, 0, "__ROMBIOS", 0, W16_SEG | 0xF000 },
    { 174, 0, "__A000H", 0, W16_SEG | 0xA000 },
    { 175, 2, "AllocSelector", AllocSelector16, 0 },
    { 176, 2, "FreeSelector", FreeSelector16, 0 },
    { 177, 4, "PrestoChangoSelector", PrestoChangoSelector16, 0 },
    { 178, 0, "__WINFLAGS", 0, WINFLAGS },
    { 179, 0, "__D000H", 0, W16_SEG | 0xD000 },
    { 181, 0, "__B000H", 0, W16_SEG | 0xB000 },
    { 182, 0, "__B800H", 0, W16_SEG | 0xB800 },
    { 183, 0, "__0000H", 0, W16_SEG | 0x0000 },
    { 184, 4, "GlobalDOSAlloc", GlobalDOSAlloc16, 0 },
    { 185, 2, "GlobalDOSFree", GlobalDOSFree16, 0 },
    { 186, 2, "GetSelectorBase", GetSelectorBase16, 0 },
    { 187, 6, "SetSelectorBase", SetSelectorBase16, 0 },
    { 188, 2, "GetSelectorLimit", GetSelectorLimit16, 0 },
    { 189, 6, "SetSelectorLimit", SetSelectorLimit16, 0 },
    { 190, 0, "__E000H", 0, W16_SEG | 0xE000 },
    { 191, 2, "GlobalPageLock", ret_one, 0 },
    { 192, 2, "GlobalPageUnlock", ret_zero, 0 },
    { 193, 0, "__0040H", 0, W16_SEG | 0x0040 },
    { 194, 0, "__F000H", 0, W16_SEG | 0xF000 },
    { 195, 0, "__C000H", 0, W16_SEG | 0xC000 },
    { 196, 6, "SelectorAccessRights", SelectorAccessRights16, 0 },
    { 197, 2, "GlobalFix", ret_zero, 0 },
    { 199, 2, "SetHandleCount", SetHandleCount16, 0 },
    { 198, 2, "GlobalUnfix", ret_zero, 0 },
    { 216, 16, "RegEnumKey", RegEnumKey16, 0 },
    { 217, 12, "RegOpenKey", RegOpenKey16, 0 },
    { 218, 12, "RegCreateKey", RegCreateKey16, 0 },
    { 219, 8, "RegDeleteKey", RegDeleteKey16, 0 },
    { 220, 4, "RegCloseKey", RegCloseKey16, 0 },
    { 221, 20, "RegSetValue", RegSetValue16, 0 },
    { 222, 8, "RegDeleteValue", RegDeleteValue16, 0 },
    { 223, 32, "RegEnumValue", RegEnumValue16, 0 },
    { 224, 16, "RegQueryValue", RegQueryValue16, 0 },
    { 225, 24, "RegQueryValueEx", RegQueryValueEx16, 0 },
    { 226, 24, "RegSetValueEx", RegSetValueEx16, 0 },
    { 227, 4, "RegFlushKey", RegFlushKey16, 0 },
    { 230, 2, "GlobalSmartPageLock", ret_one, 0 },
    { 231, 2, "GlobalSmartPageUnlock", ret_zero, 0 },
    { 334, 6, "IsBadReadPtr", IsBadReadPtr16, 0 },
    { 335, 6, "IsBadWritePtr", IsBadWritePtr16, 0 },
    { 336, 4, "IsBadCodePtr", IsBadCodePtr16, 0 },
    { 340, 4, "DiagOutput", DiagOutput16, 0 },
    { 348, 12, "hmemcpy", hmemcpy16, 0 },
    { 349, 10, "_hread", hread16, 0 },
    { 350, 10, "_hwrite", hwrite16, 0 },
    { 353, 10, "lstrcpyn", lstrcpyn16, 0 },
    { 357, 4, "MapSL", MapSL16, 0 },
    { 358, 4, "MapLS", MapLS16, 0 },
    { 359, 4, "UnMapLS", UnMapLS16, 0 },
    { 513, 12, "LoadLibraryEx32W", LoadLibraryEx32W16, 0 },
    { 514, 4, "FreeLibrary32W", FreeLibrary32W16, 0 },
    { 515, 8, "GetProcAddress32W", GetProcAddress32W16, 0 },
    { 516, 6, "GetVDMPointer32W", GetVDMPointer32W16, 0 },
    { 517, 0, "CallProc32W", CallProc32W16, 0 },
    { 518, 0, "_CallProcEx32W", CallProcEx32W16, 0 },
    { 631, 0, "C16ThkSL01", C16ThkSL01, 0 },
    { 651, 24, "ThunkConnect16", ThunkConnect16, 0 },
};

const struct w16builtin w16_kernel = { "KERNEL", kernel_e, sizeof kernel_e / sizeof kernel_e[0] };

/* USER: always there for a display driver (it is USER that loads it) */

/* LoadString(h, id, buf, max): string id is entry id % 16 of the RT_STRING
 * block id / 16 + 1, each entry a length byte and the characters */
/* ------------------------------------------------- 16 -> 32 flat thunks
 * (docs/cleanroom/win16-thunks.md, 6.5). The 16-bit half's thunk data
 * ("SL01"): magic, checksum, flags1 at 8, at 10h the flat pointer to the
 * connection the system keeps (struct sl_conn), at 20h flags2 (bit 31:
 * load the 32-bit DLL at once), at 28h the 16:16 API database: per
 * target the argument bytes and the value returned when the target is
 * not connected. KERNEL32's ThunkConnect32 writes the 32-bit targets
 * into the first field of struct sl_conn. */
#define SL_FPDATA 0x10
#define SL_FLAGS2 0x20
#define SL_APIDB 0x28

struct sl_conn {
    /* KERNEL32's (thunk.c, connect_sl) */
    u32 *targets;               /* flat addresses of the 32-bit targets */
    u32 base;                   /* where the 32-bit DLL was when they were set */
    u32 users;                  /* processes connected */
    u32 pid;                    /* the last of them */
    /* ours */
    u32 api;                    /* 16:16 API database */
    u32 checksum;               /* of the thunk data */
    char dll32[128];
};

/* A 16-bit DLL and its connection belong to every process, so they are not
 * in the heap of the one that made them (the memory would be another
 * object's in the next process). A DLL that is loaded again gets its old one. */
static struct sl_conn sl_pool[16];

static struct sl_conn *sl_new(const char *dll32, u32 checksum)
{
    if (!dll32)
        dll32 = "";
    for (u32 i = 0; i < sizeof sl_pool / sizeof sl_pool[0]; i++) {
        struct sl_conn *c = &sl_pool[i];
        if (c->api && (c->checksum != checksum || lstrcmpiA(c->dll32, dll32)))
            continue;
        c->checksum = checksum;
        lstrcpynA(c->dll32, dll32, sizeof c->dll32);
        return c;
    }
    w16_log("ThunkConnect16: no room to connect %s", dll32);
    return 0;
}

/* the target table for this process, whose copy of the 32-bit DLL may be
 * at another address than that of the process connected last */
static const u32 *sl_targets(struct sl_conn *c)
{
    if (!c->dll32[0])
        return c->targets;
    HMODULE m = GetModuleHandleA(c->dll32);
    if (!m || !c->targets)
        m = LoadLibraryA(c->dll32);     /* its DllMain calls ThunkConnect32 */
    if (c->targets && c->pid == GetCurrentProcessId())
        return c->targets;              /* whatever the name of the module */
    if (!m || !c->targets)
        return 0;
    return (const u32 *)((u32)c->targets + ((u32)m - c->base));
}

struct sl_api { u32 argbytes, error; };

/* ThunkConnect16(16-bit DLL, 32-bit DLL, instance, reason, thunk data,
 * 32-bit thunk data name, CS): the 16-bit half of a flat thunk, called
 * from its DllEntryPoint. For 32 -> 16 thunks ("LS01") KERNEL32's
 * ThunkConnect32 does the connecting and nothing is left to do here. For
 * 16 -> 32 ("SL01") the connection is made here, and the 32-bit DLL is
 * loaded if the thunk data asks for it. */
static u32 ThunkConnect16(struct w16frame *f)
{
    u8 *td = (u8 *)P(f, 6);
    const char *dll32 = P(f, 16);
    if (w16_trace)
        w16_log("ThunkConnect16 %s %s reason %x", P(f, 20) ? P(f, 20) : "?", dll32 ? dll32 : "?", D(f, 10));
    if (!td)
        return 0;
    if (!memcmp(td, "LS01", 4))
        return 1;
    if (memcmp(td, "SL01", 4))
        return 0;
    if (D(f, 10) != 1)              /* DLL_PROCESS_ATTACH */
        return 1;
    struct sl_conn *c = *(struct sl_conn **)(td + SL_FPDATA);
    if (!c) {
        c = sl_new(dll32, *(u32 *)(td + 4));
        if (!c)
            return 0;
        c->api = *(u32 *)(td + SL_APIDB);
        *(struct sl_conn **)(td + SL_FPDATA) = c;
    }
    if ((*(u32 *)(td + SL_FLAGS2) & 0x80000000u) && !c->targets && c->dll32[0])
        LoadLibraryA(c->dll32);
    return 1;
}

/* the 16:16 address the rewritten stubs jump to */
static segptr sl01_entry(void)
{
    u16 o = 0;
    for (int i = 0; i < w16_kernel.n; i++)
        if (w16_kernel.e[i].ord == 631)
            o = w16_sl01_code(w16_stub(&w16_kernel, i));
    return o ? SEGPTR(w16_thunk_sel(), o) : 0;
}

u32 w16_call_sl(u32 target, u32 ebx, u32 *out);

/* C16ThkSL01: reached with a JMP from the thunk compiler's code in the
 * 16-bit DLL, so the frame is that of the call to the thunked function:
 * its return address, then its arguments. CX = target number * 4.
 * First call: EAX = 16:16 of the 32-byte stub the DLL jumps through, EDX
 * = 16:16 of its thunk data; the stub is rewritten to come here with
 * EAX = 0 and EDX = the connection. CSVERITE.DLL rewrites the stub once
 * more, from the bytes it knows Windows leaves there (the jump's target
 * at 0Dh); its calls come with EAX = -1 and EDX = the target table. Every
 * call: the 32-bit target runs with EBX + 16h at the arguments and returns DX:AX
 * and in CL the bytes to pop. */
static u32 C16ThkSL01(struct w16frame *f)
{
    struct sl_conn *c = 0;
    u32 n = (f->ecx & 0xFFFF) / 4;
    const u32 *table = 0;
    if (f->eax == 0xFFFFFFFF) {
        table = (const u32 *)f->edx;
    } else if (f->eax) {
        u8 *td = w16_lin(f->edx), *stub = w16_lin(f->eax);
        segptr to = sl01_entry();
        c = td ? *(struct sl_conn **)(td + SL_FPDATA) : 0;
        if (!c || !stub || !to) {
            w16_log("C16ThkSL01: ThunkConnect16 was not called");
            w16_pop = 0;
            return 0;
        }
        u32 o = OFFOF(to);
        u16 sel = SELOF(to);
        stub[0] = 0x66; stub[1] = 0x33; stub[2] = 0xC0;         /* xor eax, eax */
        stub[3] = 0x90; stub[4] = 0x90;
        stub[5] = 0x66; stub[6] = 0xBA;                         /* mov edx, c */
        memcpy(stub + 7, &c, 4);
        stub[11] = 0x66; stub[12] = 0xEA;                       /* jmp far sel:o (16:32) */
        memcpy(stub + 13, &o, 4);
        memcpy(stub + 17, &sel, 2);
    } else {
        c = (struct sl_conn *)f->edx;
    }
    if (c) {
        table = sl_targets(c);
        if (!table || !table[n]) {
            const struct sl_api *a = w16_lin(c->api);
            w16_log("C16ThkSL01: target %u of %s is not connected", n, c->dll32);
            w16_pop = a ? (int)(a[n].argbytes & 0xFF) : 0;
            return a ? a[n].error : 0;
        }
    }
    u32 out[2];
    u32 eax = w16_call_sl(table[n], (u32)f->args - 0x16, out);
    f->eax = eax;
    f->edx = out[0];
    w16_pop = (int)(out[1] & 0xFF);
    return (eax & 0xFFFF) | out[0] << 16;
}

u32 LoadString16(struct w16frame *f);
u32 LoadString16(struct w16frame *f)
{
    struct w16mod *m = w16_by_handle(A(f, 8));
    u16 id = A(f, 6), max = A(f, 0);
    char *buf = P(f, 2);
    u32 off, len, n = 0;
    if (w16_trace)
        w16_log("LoadString(%x, %u) in %s", A(f, 8), id, m ? m->name : "?");
    if (!m || !buf || !max ||
        !w16_resource(m, SEGPTR(0, 6), SEGPTR(0, (u16)((id >> 4) + 1)), &off, &len))
        return 0;
    const u8 *p = m->image + off, *end = p + len;
    for (u32 i = 0; i < (id & 15u) && p < end; i++)
        p += 1 + *p;
    if (p < end) {
        n = *p++;
        if (n > max - 1u)
            n = max - 1u;
        if (p + n > end)
            n = (u32)(end - p);
        memcpy(buf, p, n);
    }
    buf[n] = 0;
    return n;
}

/* USER's table is in user16.c */

const struct w16builtin *w16_builtin(const char *name)
{
    if (!stricmp_(name, "USER"))
        return &w16_user;
    if (!stricmp_(name, "KERNEL"))
        return &w16_kernel;
    if (!stricmp_(name, "DIBENG"))
        return &w16_dibeng;
    if (!stricmp_(name, "W16DDHAL"))
        return &w16_ddhal;
    if (!stricmp_(name, "GDI"))
        return &w16_gdi;
    if (!stricmp_(name, "MMSYSTEM"))
        return &w16_mmsystem;
    if (!stricmp_(name, "TOOLHELP"))
        return &w16_toolhelp;
    if (!stricmp_(name, "SETUPX"))
        return &w16_setupx;
    if (!stricmp_(name, "WIN87EM"))
        return &w16_win87em;
    static const struct w16builtin *const more[] = { &w16_commctrl, &w16_ver, &w16_lzexpand, &w16_shell,
                                                     &w16_ole2nls, &w16_keyboard, &w16_commdlg, &w16_ddeml };
    for (u32 i = 0; i < sizeof more / sizeof more[0]; i++)
        if (!stricmp_(name, more[i]->name))
            return more[i];
    /* the other system modules (SYSTEM, SOUND): every entry a stub */
    static struct w16builtin empty[16];
    for (int i = 0; i < w16_nknown && i < 16; i++)
        if (!stricmp_(name, w16_known[i].name)) {
            empty[i].name = w16_known[i].name;
            return &empty[i];
        }
    return 0;
}
