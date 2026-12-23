/* The smaller Win16 system modules that 16-bit drivers and their helper
 * programs import: COMMCTRL (property sheet pages, through our COMCTL32
 * only as far as a driver needs), VER (version resources of NE and PE
 * files in the 16-bit layout), LZEXPAND (files packed by COMPRESS.EXE),
 * SHELL (its registry entries and ShellExecute), OLE2NLS (locale
 * queries), KEYBOARD (character set conversion and key mapping) and
 * COMMDLG (the file dialogs and GetFileTitle). Each entry we lack is a
 * stub that logs its name (spec16.c). Specification:
 * docs/cleanroom/win16-thunks.md, section 7.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "api16.h"
#include <prsht.h>

#define K32(ret, name, proto, ...) CALL("KERNEL32.DLL", ret, name, proto, __VA_ARGS__)

/* ------------------------------------------------------------ COMMCTRL */

/* InitCommonControls(): the 32-bit controls are always registered here. */
static u32 InitCommonControls16(struct w16frame *f) { (void)f; return 0; }

/* Property sheet pages (Windows 95 COMMCTRL, as device property page
 * providers use them): CreatePropertySheetPage copies the caller's
 * PROPSHEETPAGE (16-bit layout, api16.h PSP16_*) into a block of its own
 * whose 16:16 address is the HPROPSHEETPAGE; a 32-bit sheet shows it
 * through w16_page32 (dialog16.c). Specification:
 * docs/cleanroom/win16-thunks.md, section 9. */
#define MAXPSP 32
static struct { u16 sel; u8 *p; } psps[MAXPSP];

static u32 CreatePropertySheetPage16(struct w16frame *f)       /* (LPCPROPSHEETPAGE) */
{
    const u8 *src = (const u8 *)P(f, 0);
    if (!src)
        return 0;
    u32 size = *(const u32 *)src;
    if (size < PSP16_REFPARENT || size > 0x400) {
        w16_log("COMMCTRL: CreatePropertySheetPage: dwSize %u", size);
        return 0;
    }
    for (int i = 0; i < MAXPSP; i++)
        if (!psps[i].sel) {
            u32 n = size < PSP16_SIZE ? PSP16_SIZE : size;
            u8 *p = mem_alloc(n);
            u16 sel = p ? w16_sel_new((u32)p, n - 1, 0) : 0;
            if (!sel) {
                mem_free(p);
                return 0;
            }
            memcpy(p, src, size);
            if (size < PSP16_SIZE)
                *(u32 *)(p + PSP16_REFPARENT) = 0;
            u32 fl = *(const u32 *)(p + PSP16_FLAGS);
            u16 *ref = (fl & PSP_USEREFPARENT) ? (u16 *)w16_lin(*(const u32 *)(p + PSP16_REFPARENT)) : 0;
            if (ref)
                (*ref)++;
            psps[i].sel = sel;
            psps[i].p = p;
            return SEGPTR(sel, 0);
        }
    return 0;
}

void w16_psp_destroy(segptr psp)
{
    for (int i = 0; psp && i < MAXPSP; i++)
        if (psps[i].sel && psps[i].sel == (u16)(psp >> 16)) {
            u8 *p = psps[i].p;
            u32 fl = *(const u32 *)(p + PSP16_FLAGS), cb = *(const u32 *)(p + PSP16_CALLBACK);
            if ((fl & PSP_USECALLBACK) && cb) {     /* PSPCB_RELEASE */
                u16 a[4] = { 0, 1, (u16)(psp >> 16), (u16)psp };
                w16_call(cb, 0, a, 4);
            }
            u16 *ref = (fl & PSP_USEREFPARENT) ? (u16 *)w16_lin(*(const u32 *)(p + PSP16_REFPARENT)) : 0;
            if (ref && *ref)
                (*ref)--;
            w16_sel_free(psps[i].sel);
            mem_free(p);
            psps[i].sel = 0;
            return;
        }
}

static u32 DestroyPropertySheetPage16(struct w16frame *f)      /* (HPROPSHEETPAGE) */
{
    w16_psp_destroy(D(f, 0));
    return 1;
}

/* The device manager's side (W16_EnumPropPages): a provider's
 * EnumPropPages(lpdi, lpfnAddPropSheetPage, lParam) gets this entry of
 * ours (a private ordinal of COMMCTRL) as its add-page function:
 * BOOL AddPropSheetPageProc(HPROPSHEETPAGE, LPARAM) */
#define ORD_ADDPAGE 900
#define MAXADD 16
static segptr added[MAXADD];
static int nadded;

static u32 AddPropSheetPage16(struct w16frame *f)              /* (hpage, lParam) */
{
    if (!D(f, 4) || nadded >= MAXADD)
        return 0;
    added[nadded++] = D(f, 4);
    return 1;
}

static const struct w16entry commctrl_e[] = {
    { 17, 0, "InitCommonControls", InitCommonControls16, 0 },
    { 160, 4, "CreatePropertySheetPage", CreatePropertySheetPage16, 0 },
    { 161, 4, "DestroyPropertySheetPage", DestroyPropertySheetPage16, 0 },
    { ORD_ADDPAGE, 8, "W98RW_AddPropSheetPage", AddPropSheetPage16, 0 },
};
const struct w16builtin w16_commctrl = { "COMMCTRL", commctrl_e, sizeof commctrl_e / sizeof commctrl_e[0] };

/* SETUPX's SUCreatePropertySheetPage: the same */
u32 w16_su_create_page(struct w16frame *f) { return CreatePropertySheetPage16(f); }

/* W16_EnumPropPages(provider "file,function", the device's key below
 * HKLM\Enum, class, description, pages, max, cookie): loads the 16-bit
 * provider, calls its EnumPropPages with a DEVICE_INFO for the device and
 * makes a 32-bit page (COMCTL32) of each page it adds. Returns the number
 * of pages, -1 if the provider is not a 16-bit one we can load or call.
 * *cookie names the DEVICE_INFO, which the pages may use until the sheet
 * closes: W16_PropPagesDone gives its Flags (DI_NEEDRESTART ...) back and
 * frees it. */
EXPORT int WINAPI W16_Init(int trace);
EXPORT u16 WINAPI W16_LoadModule(const char *path);

static int find_file(const char *name, char *out, u32 cap)
{
    char win[260];
    UINT n = GetWindowsDirectoryA(win, sizeof win);
    if (n && win[n - 1] == '\\')
        win[--n] = 0;
    for (const char *p = name; *p; p++)
        if (*p == '\\' || *p == ':') {
            strncpy_(out, name, cap);
            return GetFileAttributesA(out) != INVALID_FILE_ATTRIBUTES;
        }
    if (GetFileAttributesA(name) != INVALID_FILE_ATTRIBUTES) {     /* the current directory */
        strncpy_(out, name, cap);
        return 1;
    }
    static const char *const sub[] = { "\\SYSTEM\\", "\\" };
    for (int i = 0; i < 2; i++) {
        snprintf_(out, cap, "%s%s%s", win, sub[i], name);
        if (GetFileAttributesA(out) != INVALID_FILE_ATTRIBUTES)
            return 1;
    }
    return 0;
}

/* W16_DevInfoNew(the device's key below HKLM\Enum, class, description,
 * flat): a DEVICE_INFO for the device's property sheet, made once for all
 * its providers so that the Flags they set add up. Returns its cookie (0
 * if none could be made) and in *flat its flat address, which a 32-bit
 * provider (EnumPropPages32) gets: the block is in the shared arena, so
 * the address is good in every process. */
EXPORT u32 WINAPI W16_DevInfoNew(const char *enumkey, const char *cls, const char *desc, void **flat)
{
    char sub[300];
    if (flat)
        *flat = 0;
    if (W16_Init(0))
        return 0;
    snprintf_(sub, sizeof sub, "Enum\\%s", enumkey ? enumkey : "");
    segptr di = w16_devinfo_new(desc, sub, cls);
    if (di && flat)
        *flat = w16_lin(di);
    return di;
}

/* W16_EnumPropPagesDi(provider "file,function", cookie from
 * W16_DevInfoNew, pages, max): the 16-bit provider's pages for that
 * DEVICE_INFO; -1 if the provider is not a 16-bit one we can load. */
EXPORT int WINAPI W16_EnumPropPagesDi(const char *provider, u32 cookie, void **pages, int max)
{
    char file[260], func[64], path[260];
    const char *c = provider;
    u32 n = 0;
    while (*c && *c != ',' && n + 1 < sizeof file)
        file[n++] = *c++;
    file[n] = 0;
    while (*c == ',' || *c == ' ')
        c++;
    strncpy_(func, *c ? c : "EnumPropPages", sizeof func);
    n = strlen(file);
    while (n && file[n - 1] == ' ')
        file[--n] = 0;
    if (!cookie || W16_Init(0) || !find_file(file, path, sizeof path))
        return -1;
    u16 hm = W16_LoadModule(path);
    struct w16mod *m = hm ? w16_by_handle(hm) : 0;
    struct w16mod *cc = w16_find("COMMCTRL");
    w16_lock();
    segptr fn = m ? w16_proc_name(m, func) : 0;
    segptr add = cc ? w16_proc(cc, ORD_ADDPAGE) : 0;
    w16_unlock();
    if (!fn || !add) {
        w16_log("W16_EnumPropPages: %s %s not found", path, func);
        return -1;
    }
    segptr di = cookie;
    nadded = 0;
    u16 a[6] = { (u16)(di >> 16), (u16)di, (u16)(add >> 16), (u16)add, 0, 0 };
    u32 ok = w16_call(fn, 0, a, 6) & 0xFFFF;
    int got = 0;
    for (int i = 0; i < nadded; i++) {
        void *hp = ok && got < max ? w16_page32(added[i]) : 0;
        if (hp)
            pages[got++] = hp;
        else
            w16_psp_destroy(added[i]);
    }
    if (w16_trace)
        w16_log("W16_EnumPropPages %s,%s: %u, %d page(s)", path, func, ok, got);
    nadded = 0;
    return got;
}

EXPORT int WINAPI W16_EnumPropPages(const char *provider, const char *enumkey, const char *cls, const char *desc,
                                    void **pages, int max, u32 *cookie)
{
    *cookie = 0;
    u32 di = W16_DevInfoNew(enumkey, cls, desc, 0);
    if (!di)
        return -1;
    int got = W16_EnumPropPagesDi(provider, di, pages, max);
    if (got < 0)
        w16_devinfo_free(di);
    else
        *cookie = di;
    return got;
}

EXPORT u32 WINAPI W16_PropPagesDone(u32 cookie)
{
    return w16_devinfo_free(cookie);
}

/* ----------------------------------------------------------------- VER */

/* The 16-bit version block (Windows 3.1 SDK, "Version Information"):
 * each node WORD cbBlock, WORD cbValue, an ANSI key, padding to 4, the
 * value, padding to 4, then the children. A PE file's block is the
 * 32-bit layout from VERSION.DLL; VerQueryValue tells them apart by the
 * key "VS_VERSION_INFO" at offset 4 (ANSI) or 6 (UTF-16). */
static u8 *read_whole(const char *path, u32 *len)
{
    HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, 0, OPEN_EXISTING, 0, 0);
    char full[MAX_PATH];
    if (h == INVALID_HANDLE_VALUE && SearchPathA(NULL, path, NULL, sizeof full, full, NULL))
        h = CreateFileA(full, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, 0, OPEN_EXISTING, 0, 0);
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    u32 n = GetFileSize(h, 0);
    u8 *b = n < (16u << 20) ? mem_alloc_raw(n + 1) : 0;
    DWORD got = 0;
    if (b && (!ReadFile(h, b, n, &got, 0) || got != n)) {
        mem_free(b);
        b = 0;
    }
    CloseHandle(h);
    *len = n;
    return b;
}

/* the RT_VERSION (16) resource of an NE file: offset and size in it */
static int ne_version(const u8 *b, u32 n, u32 *off, u32 *size)
{
    if (n < 0x40 || b[0] != 'M' || b[1] != 'Z')
        return 0;
    u32 ne = *(const u32 *)(b + 0x3C);
    if (ne + 0x40 > n || b[ne] != 'N' || b[ne + 1] != 'E')
        return 0;
    u32 rt = ne + *(const u16 *)(b + ne + 0x24), rn = ne + *(const u16 *)(b + ne + 0x26);
    if (rt == rn || rt + 2 > n)
        return 0;
    u16 shift = *(const u16 *)(b + rt);
    for (u32 p = rt + 2; p + 8 <= n && *(const u16 *)(b + p); ) {
        u16 type = *(const u16 *)(b + p), cnt = *(const u16 *)(b + p + 2);
        if (type == 0x8010 && cnt && p + 8 + 12 <= n) {
            *off = (u32) * (const u16 *)(b + p + 8) << shift;
            *size = (u32) * (const u16 *)(b + p + 10) << shift;
            return *off + *size <= n;
        }
        p += 8 + 12u * cnt;
    }
    return 0;
}

static int is_pe(const u8 *b, u32 n)
{
    if (n < 0x40 || b[0] != 'M' || b[1] != 'Z')
        return 0;
    u32 e = *(const u32 *)(b + 0x3C);
    return e + 4 <= n && b[e] == 'P' && b[e + 1] == 'E';
}

/* GetFileVersionInfoSize(file, LPDWORD handle) */
static u32 GetFileVersionInfoSize16(struct w16frame *f)
{
    const char *path = P(f, 4);
    u32 *hd = (u32 *)P(f, 0);
    if (hd)
        *hd = 0;
    u32 n, off, size;
    u8 *b = path ? read_whole(path, &n) : 0;
    if (!b)
        return 0;
    u32 r = 0;
    if (ne_version(b, n, &off, &size))
        r = *(const u16 *)(b + off);
    else if (is_pe(b, n))
        r = CALL("VERSION.DLL", DWORD, GetFileVersionInfoSizeA, (LPCSTR, LPDWORD), path, NULL);
    mem_free(b);
    if (w16_trace)
        w16_log("GetFileVersionInfoSize(%s) -> %u", path, r);
    return r;
}

/* GetFileVersionInfo(file, handle, size, buffer) */
static u32 GetFileVersionInfo16(struct w16frame *f)
{
    const char *path = P(f, 12);
    u32 len = D(f, 4);
    u8 *out = (u8 *)P(f, 0);
    u32 n, off, size;
    if (!path || !out)
        return 0;
    u8 *b = read_whole(path, &n);
    if (!b)
        return 0;
    u32 r = 0;
    if (ne_version(b, n, &off, &size)) {
        u32 c = *(const u16 *)(b + off);
        if (c > size)
            c = size;
        memcpy(out, b + off, c < len ? c : len);
        r = 1;
    } else if (is_pe(b, n)) {
        r = CALL("VERSION.DLL", BOOL, GetFileVersionInfoA, (LPCSTR, DWORD, DWORD, LPVOID), path, 0, len, out);
    }
    mem_free(b);
    if (w16_trace)
        w16_log("GetFileVersionInfo(%s, %u) -> %u", path, len, r);
    return r;
}

/* a child of node at p (16-bit layout) named key[0..kn); 0 if none */
static const u8 *ver_child(const u8 *p, const char *key, u32 kn)
{
    u16 cb = *(const u16 *)p, cv = *(const u16 *)(p + 2);
    u32 k = 4;
    while (k < cb && p[k])
        k++;
    k = (k + 4) & ~3u;                  /* past the 0, to 4 */
    k = (k + cv + 3) & ~3u;             /* past the value */
    while (k + 4 <= cb) {
        const u8 *c = p + k;
        u16 ccb = *(const u16 *)c;
        if (!ccb)
            break;
        const char *ck = (const char *)c + 4;
        u32 l = 0;
        while (ck[l] && l < ccb)
            l++;
        if (l == kn) {
            u32 i = 0;
            while (i < kn && (ck[i] | 0x20) == (key[i] | 0x20))
                i++;
            if (i == kn)
                return c;
        }
        k = (k + ccb + 3) & ~3u;
    }
    return 0;
}

/* VerQueryValue(block, sub-block, segptr FAR *value, UINT16 FAR *len) */
static u32 VerQueryValue16(struct w16frame *f)
{
    segptr blk = D(f, 12);
    const u8 *b = (const u8 *)w16_lin(blk);
    const char *sub = P(f, 8);
    u32 *out = (u32 *)P(f, 4);
    u16 *olen = (u16 *)P(f, 0);
    if (!b || !sub || !out)
        return 0;
    const u8 *v;
    u32 vl;
    if (!memcmp(b + 4, "VS_VERSION_INFO", 16)) {
        const u8 *node = b;
        for (const char *s = sub; *s && node; ) {
            while (*s == '\\')
                s++;
            const char *e = s;
            while (*e && *e != '\\')
                e++;
            if (e > s)
                node = ver_child(node, s, (u32)(e - s));
            s = e;
        }
        if (!node)
            return 0;
        u32 k = 4;
        while (node[k])
            k++;
        k = (k + 4) & ~3u;
        v = node + k;
        vl = *(const u16 *)(node + 2);
    } else {
        void *p;
        UINT l;
        if (!CALL("VERSION.DLL", BOOL, VerQueryValueA, (LPCVOID, LPCSTR, LPVOID *, PUINT), b, sub, &p, &l))
            return 0;
        v = p;
        vl = l;
    }
    /* the value is in the block, so it is in the caller's selector */
    *out = SEGPTR(SELOF(blk), OFFOF(blk) + (u32)(v - b));
    if (olen)
        *olen = (u16)vl;
    if (w16_trace) {
        const u32 *d = (const u32 *)v;
        char t[33] = "";
        if (sub[0] == '\\' && (sub[1] | 0x20) == 's')       /* a string value */
            for (u32 i = 0; i < 32 && i < vl && v[i] >= ' '; i++)
                t[i] = (char)v[i], t[i + 1] = 0;
        w16_log("VerQueryValue(%s) -> %u bytes: \"%s\" %x %x %x %x %x", sub, vl, t, vl > 3 ? d[0] : 0,
                vl > 7 ? d[1] : 0, vl > 11 ? d[2] : 0, vl > 15 ? d[3] : 0, vl > 19 ? d[4] : 0);
    }
    return 1;
}

static u32 VerLanguageName16(struct w16frame *f)   /* (lang, buffer, size) */
{
    char *b = P(f, 2);
    return b ? (u16)CALL("VERSION.DLL", DWORD, VerLanguageNameA, (DWORD, LPSTR, DWORD), A(f, 6), b, A(f, 0)) : 0;
}

static const struct w16entry ver_e[] = {
    { 6, 8, "GetFileVersionInfoSize", GetFileVersionInfoSize16, 0 },
    { 7, 16, "GetFileVersionInfo", GetFileVersionInfo16, 0 },
    { 10, 8, "VerLanguageName", VerLanguageName16, 0 },
    { 11, 16, "VerQueryValue", VerQueryValue16, 0 },
};
const struct w16builtin w16_ver = { "VER", ver_e, sizeof ver_e / sizeof ver_e[0] };

/* ------------------------------------------------------------ LZEXPAND */

/* An LZ handle is a file read whole and expanded when it was packed
 * (docs/cleanroom/szdd.md); handles count from 400h so that they are not
 * taken for DOS handles (our choice; Windows keeps its own below 400h
 * apart in the same way) */
#define malloc mem_alloc_raw
#define free mem_free
#include "../tools/drvinst/szdd.c"
#undef malloc
#undef free

#define NLZ 8
#define LZBASE 0x400
static struct { u8 *data; u32 len, pos; u8 used; } lz[NLZ];

static int lz_slot(u16 h) { return h >= LZBASE && h < LZBASE + NLZ && lz[h - LZBASE].used ? h - LZBASE : -1; }

static int lz_take(HANDLE fh)
{
    u32 n = GetFileSize(fh, 0);
    u8 *b = n < (32u << 20) ? mem_alloc_raw(n + 1) : 0;
    DWORD got = 0;
    if (!b || !ReadFile(fh, b, n, &got, 0) || got != n) {
        if (b)
            mem_free(b);
        return -1;
    }
    int i = 0;
    while (i < NLZ && lz[i].used)
        i++;
    if (i == NLZ) {
        mem_free(b);
        return -1;
    }
    unsigned char *x;
    unsigned long xn;
    if (szdd_is(b, n) && !szdd_expand(b, n, &x, &xn)) {
        mem_free(b);
        b = x;
        n = (u32)xn;
    }
    lz[i].data = b;
    lz[i].len = n;
    lz[i].pos = 0;
    lz[i].used = 1;
    return i;
}

/* LZOpenFile(name, OFSTRUCT FAR *, style): reading only */
static u32 LZOpenFile16(struct w16frame *f)
{
    const char *name = P(f, 6);
    u16 style = A(f, 0);
    if (!name)
        return (u16)-1;
    if (style & 0x0003) {               /* OF_WRITE / OF_READWRITE: not an LZ file */
        HANDLE h = CreateFileA(name, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, 0,
                               style & 0x1000 ? CREATE_ALWAYS : OPEN_EXISTING, 0, 0);
        return h == INVALID_HANDLE_VALUE ? (u16)-1 : w16_file_new(h);
    }
    HANDLE h = CreateFileA(name, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, 0, OPEN_EXISTING, 0, 0);
    if (h == INVALID_HANDLE_VALUE)
        return (u16)-2;                 /* LZERROR_BADINHANDLE */
    int i = lz_take(h);
    CloseHandle(h);
    return i < 0 ? (u16)-5 : (u16)(LZBASE + i);    /* LZERROR_GLOBALLOC */
}

/* LZInit(DOS file handle): takes the open file */
static u32 LZInit16(struct w16frame *f)
{
    HANDLE h = w16_file(A(f, 0));
    SetFilePointer(h, 0, 0, FILE_BEGIN);
    int i = lz_take(h);
    if (i < 0)
        return (u16)-5;
    w16_file_close(A(f, 0));
    return (u16)(LZBASE + i);
}

static u32 LZRead16(struct w16frame *f)    /* (h, buffer, count) */
{
    int i = lz_slot(A(f, 6));
    u8 *o = (u8 *)P(f, 2);
    u32 n = A(f, 0);
    if (i < 0) {
        DWORD got = 0;
        return o && ReadFile(w16_file(A(f, 6)), o, n, &got, 0) ? (u16)got : (u16)-1;
    }
    if (n > lz[i].len - lz[i].pos)
        n = lz[i].len - lz[i].pos;
    if (o)
        memcpy(o, lz[i].data + lz[i].pos, n);
    lz[i].pos += n;
    return (u16)n;
}

static u32 LZSeek16(struct w16frame *f)    /* (h, offset, origin) */
{
    int i = lz_slot(A(f, 6));
    s32 off = (s32)D(f, 2);
    if (i < 0)
        return SetFilePointer(w16_file(A(f, 6)), off, 0, A(f, 0));
    s32 base = A(f, 0) == 1 ? (s32)lz[i].pos : A(f, 0) == 2 ? (s32)lz[i].len : 0;
    if (base + off < 0 || (u32)(base + off) > lz[i].len)
        return (u32)-7;                 /* LZERROR_BADVALUE */
    lz[i].pos = (u32)(base + off);
    return lz[i].pos;
}

static u32 LZClose16(struct w16frame *f)
{
    int i = lz_slot(A(f, 0));
    if (i < 0) {
        w16_file_close(A(f, 0));
        return 0;
    }
    mem_free(lz[i].data);
    lz[i].used = 0;
    return 0;
}

/* LZCopy(source, destination): the source expanded into the open file */
static u32 LZCopy16(struct w16frame *f)
{
    u16 src = A(f, 2);
    HANDLE dst = w16_file(A(f, 0));
    int i = lz_slot(src);
    int own = 0;
    if (i < 0) {
        SetFilePointer(w16_file(src), 0, 0, FILE_BEGIN);
        if ((i = lz_take(w16_file(src))) < 0)
            return (u32)-5;
        own = 1;
    }
    DWORD put = 0;
    BOOL ok = WriteFile(dst, lz[i].data, lz[i].len, &put, 0) && put == lz[i].len;
    u32 r = ok ? lz[i].len : (u32)-3;  /* LZERROR_WRITE */
    if (own) {
        mem_free(lz[i].data);
        lz[i].used = 0;
    }
    return r;
}

/* GetExpandedName(source, buffer): the name COMPRESS /R had replaced */
static u32 GetExpandedName16(struct w16frame *f)
{
    const char *src = P(f, 4);
    char *out = P(f, 0);
    if (!src || !out)
        return (u16)-1;
    strncpy_(out, src, 128);
    HANDLE h = CreateFileA(src, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, 0, OPEN_EXISTING, 0, 0);
    if (h == INVALID_HANDLE_VALUE)
        return 1;
    unsigned char hd[14];
    DWORD got = 0;
    ReadFile(h, hd, sizeof hd, &got, 0);
    CloseHandle(h);
    char c = got == sizeof hd ? szdd_last_char(hd, sizeof hd) : 0;
    u32 n = strlen(out);
    if (c && n && out[n - 1] == '_')
        out[n - 1] = c;
    return 1;
}

static u32 lz_none(struct w16frame *f) { (void)f; return 1; }

static const struct w16entry lzexpand_e[] = {
    { 1, 4, "LZCopy", LZCopy16, 0 },
    { 2, 10, "LZOpenFile", LZOpenFile16, 0 },
    { 3, 2, "LZInit", LZInit16, 0 },
    { 4, 8, "LZSeek", LZSeek16, 0 },
    { 5, 8, "LZRead", LZRead16, 0 },
    { 6, 2, "LZClose", LZClose16, 0 },
    { 7, 0, "LZStart", lz_none, 0 },
    { 8, 4, "CopyLZFile", LZCopy16, 0 },
    { 9, 0, "LZDone", lz_none, 0 },
    { 10, 8, "GetExpandedName", GetExpandedName16, 0 },
};
const struct w16builtin w16_lzexpand = { "LZEXPAND", lzexpand_e, sizeof lzexpand_e / sizeof lzexpand_e[0] };

/* --------------------------------------------------------------- SHELL */

/* SHELL's registry entries are KERNEL's (the same arguments): taken from
 * KERNEL's table by ordinal */
static u32 kernel_fn(u16 ord, struct w16frame *f)
{
    for (int i = 0; i < w16_kernel.n; i++)
        if (w16_kernel.e[i].ord == ord && w16_kernel.e[i].fn)
            return w16_kernel.e[i].fn(f);
    return 0;
}
static u32 ShRegOpenKey16(struct w16frame *f) { return kernel_fn(217, f); }
static u32 ShRegCreateKey16(struct w16frame *f) { return kernel_fn(218, f); }
static u32 ShRegCloseKey16(struct w16frame *f) { return kernel_fn(220, f); }
static u32 ShRegDeleteKey16(struct w16frame *f) { return kernel_fn(219, f); }
static u32 ShRegSetValue16(struct w16frame *f) { return kernel_fn(221, f); }
static u32 ShRegQueryValue16(struct w16frame *f) { return kernel_fn(224, f); }
static u32 ShRegEnumKey16(struct w16frame *f) { return kernel_fn(216, f); }

/* ShellExecute(hwnd, verb, file, parameters, directory, show): the
 * instance it returns is above 32 on success */
static u32 ShellExecute16(struct w16frame *f)
{
    u32 r = (u32)CALL("SHELL32.DLL", HINSTANCE, ShellExecuteA, (HWND, LPCSTR, LPCSTR, LPCSTR, LPCSTR, INT), HW(f, 18),
                      P(f, 14), P(f, 10), P(f, 6), P(f, 2), S(f, 0));
    return r > 32 ? 33 : (u16)r;
}

static const struct w16entry shell_e[] = {
    { 1, 12, "RegOpenKey", ShRegOpenKey16, 0 },
    { 2, 12, "RegCreateKey", ShRegCreateKey16, 0 },
    { 3, 4, "RegCloseKey", ShRegCloseKey16, 0 },
    { 4, 8, "RegDeleteKey", ShRegDeleteKey16, 0 },
    { 5, 20, "RegSetValue", ShRegSetValue16, 0 },
    { 6, 16, "RegQueryValue", ShRegQueryValue16, 0 },
    { 7, 16, "RegEnumKey", ShRegEnumKey16, 0 },
    { 20, 20, "ShellExecute", ShellExecute16, 0 },
};
const struct w16builtin w16_shell = { "SHELL", shell_e, sizeof shell_e / sizeof shell_e[0] };

/* ------------------------------------------------------------- OLE2NLS */

static u32 GetUserDefaultLCID16(struct w16frame *f) { (void)f; return K32(LCID, GetUserDefaultLCID, (void)); }
static u32 GetSystemDefaultLCID16(struct w16frame *f) { (void)f; return K32(LCID, GetSystemDefaultLCID, (void)); }
static u32 GetUserDefaultLangID16(struct w16frame *f) { (void)f; return K32(LANGID, GetUserDefaultLangID, (void)); }
static u32 GetSystemDefaultLangID16(struct w16frame *f) { (void)f; return K32(LANGID, GetSystemDefaultLangID, (void)); }

static u32 GetLocaleInfo16(struct w16frame *f)     /* (lcid, type, buffer, size) */
{
    return (u32)K32(int, GetLocaleInfoA, (LCID, LCTYPE, LPSTR, int), D(f, 10), D(f, 6), P(f, 2), S(f, 0));
}

static const struct w16entry ole2nls_e[] = {
    { 1, 0, "GetUserDefaultLCID", GetUserDefaultLCID16, 0 },
    { 2, 0, "GetSystemDefaultLCID", GetSystemDefaultLCID16, 0 },
    { 3, 0, "GetUserDefaultLangID", GetUserDefaultLangID16, 0 },
    { 4, 0, "GetSystemDefaultLangID", GetSystemDefaultLangID16, 0 },
    { 5, 14, "GetLocaleInfoA", GetLocaleInfo16, 0 },
};
const struct w16builtin w16_ole2nls = { "OLE2NLS", ole2nls_e, sizeof ole2nls_e / sizeof ole2nls_e[0] };

/* ------------------------------------------------------------ KEYBOARD */

static u32 AnsiToOem16(struct w16frame *f)
{
    const char *s = P(f, 4);
    char *d = P(f, 0);
    return s && d ? (u16)U(BOOL, CharToOemA, (LPCSTR, LPSTR), s, d) : 0;
}

static u32 OemToAnsi16(struct w16frame *f)
{
    const char *s = P(f, 4);
    char *d = P(f, 0);
    return s && d ? (u16)U(BOOL, OemToCharA, (LPCSTR, LPSTR), s, d) : 0;
}

/* ToAscii(vkey, scan, key state[256], LPDWORD result, flags) */
static u32 ToAscii16(struct w16frame *f)
{
    WORD ch = 0;
    int n = U(int, ToAscii, (UINT, UINT, const BYTE *, LPWORD, UINT), A(f, 10), A(f, 8), (const BYTE *)P(f, 6), &ch,
              A(f, 0));
    u32 *o = (u32 *)P(f, 2);
    if (o)
        *o = ch;
    return (u16)n;
}

static u32 VkKeyScan16(struct w16frame *f) { return (u16)U(SHORT, VkKeyScanA, (CHAR), (CHAR)A(f, 0)); }
static u32 OemKeyScan16(struct w16frame *f) { return U(DWORD, OemKeyScan, (WORD), A(f, 0)); }
static u32 GetKBCodePage16(struct w16frame *f) { (void)f; return (u16)GetOEMCP(); }

static u32 MapVirtualKey16(struct w16frame *f) { return (u16)U(UINT, MapVirtualKeyA, (UINT, UINT), A(f, 2), A(f, 0)); }

static u32 GetKeyboardType16(struct w16frame *f) { return (u16)U(int, GetKeyboardType, (int), S(f, 0)); }

/* ScreenSwitchEnable(enable): a display driver tells the keyboard driver
 * whether a switch to a DOS box may happen now; the kernel decides that
 * here, so there is nothing to keep */
static u32 ScreenSwitchEnable16(struct w16frame *f) { (void)f; return 0; }

static const struct w16entry keyboard_e[] = {
    { 130, 2, "GetKeyboardType", GetKeyboardType16, 0 },
    { 100, 2, "ScreenSwitchEnable", ScreenSwitchEnable16, 0 },
    { 4, 14, "ToAscii", ToAscii16, 0 },
    { 5, 8, "AnsiToOem", AnsiToOem16, 0 },
    { 6, 8, "OemToAnsi", OemToAnsi16, 0 },
    { 128, 2, "OemKeyScan", OemKeyScan16, 0 },
    { 129, 2, "VkKeyScan", VkKeyScan16, 0 },
    { 131, 4, "MapVirtualKey", MapVirtualKey16, 0 },
    { 132, 0, "GetKBCodePage", GetKBCodePage16, 0 },
};
const struct w16builtin w16_keyboard = { "KEYBOARD", keyboard_e, sizeof keyboard_e / sizeof keyboard_e[0] };

/* ------------------------------------------------------------- COMMDLG */

/* OPENFILENAME16 (Windows 3.1 SDK): lStructSize, hwndOwner, hInstance,
 * lpstrFilter, lpstrCustomFilter, nMaxCustFilter, nFilterIndex, lpstrFile,
 * nMaxFile, lpstrFileTitle, nMaxFileTitle, lpstrInitialDir, lpstrTitle,
 * Flags, nFileOffset, nFileExtension, lpstrDefExt, lCustData, lpfnHook,
 * lpTemplateName. A hook or template of a 16-bit module is not used. */
static u32 file_dialog(struct w16frame *f, int save)
{
    u8 *o = (u8 *)P(f, 0);
    if (!o)
        return 0;
    OPENFILENAMEA n;
    memset(&n, 0, sizeof n);
    n.lStructSize = sizeof n;
    n.hwndOwner = (HWND)(u32) * (u16 *)(o + 4);
    n.lpstrFilter = (LPCSTR)w16_lin(*(u32 *)(o + 8));
    n.lpstrCustomFilter = (LPSTR)w16_lin(*(u32 *)(o + 12));
    n.nMaxCustFilter = *(u32 *)(o + 16);
    n.nFilterIndex = *(u32 *)(o + 20);
    n.lpstrFile = (LPSTR)w16_lin(*(u32 *)(o + 24));
    n.nMaxFile = *(u32 *)(o + 28);
    n.lpstrFileTitle = (LPSTR)w16_lin(*(u32 *)(o + 32));
    n.nMaxFileTitle = *(u32 *)(o + 36);
    n.lpstrInitialDir = (LPCSTR)w16_lin(*(u32 *)(o + 40));
    n.lpstrTitle = (LPCSTR)w16_lin(*(u32 *)(o + 44));
    n.Flags = *(u32 *)(o + 48) & ~(OFN_ENABLEHOOK | OFN_ENABLETEMPLATE | OFN_ENABLETEMPLATEHANDLE);
    n.lpstrDefExt = (LPCSTR)w16_lin(*(u32 *)(o + 56));
    BOOL ok = save ? CALL("COMDLG32.DLL", BOOL, GetSaveFileNameA, (LPOPENFILENAMEA), &n)
                   : CALL("COMDLG32.DLL", BOOL, GetOpenFileNameA, (LPOPENFILENAMEA), &n);
    *(u32 *)(o + 20) = n.nFilterIndex;
    *(u32 *)(o + 48) = (*(u32 *)(o + 48) & (OFN_ENABLEHOOK | OFN_ENABLETEMPLATE | OFN_ENABLETEMPLATEHANDLE)) | n.Flags;
    *(u16 *)(o + 52) = n.nFileOffset;
    *(u16 *)(o + 54) = n.nFileExtension;
    return (u16)ok;
}
static u32 GetOpenFileName16(struct w16frame *f) { return file_dialog(f, 0); }
static u32 GetSaveFileName16(struct w16frame *f) { return file_dialog(f, 1); }

static u32 GetFileTitle16(struct w16frame *f)  /* (file, buffer, size) */
{
    const char *s = P(f, 6);
    char *b = P(f, 2);
    return s && b ? (u16)CALL("COMDLG32.DLL", short, GetFileTitleA, (LPCSTR, LPSTR, WORD), s, b, A(f, 0)) : (u16)-1;
}

static const struct w16entry commdlg_e[] = {
    { 1, 4, "GetOpenFileName", GetOpenFileName16, 0 },
    { 2, 4, "GetSaveFileName", GetSaveFileName16, 0 },
    { 27, 10, "GetFileTitle", GetFileTitle16, 0 },
};
const struct w16builtin w16_commdlg = { "COMMDLG", commdlg_e, sizeof commdlg_e / sizeof commdlg_e[0] };
