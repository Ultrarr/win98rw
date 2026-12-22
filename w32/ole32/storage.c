/* OLE32.DLL for win98rw: structured storage, the compound files of
 * Windows Installer databases (.msi), Office documents and many programs'
 * own files: StgOpenStorage, StgCreateDocfile, the same on a caller's
 * ILockBytes, StgIsStorageFile, ReadClassStg/WriteClassStg, and the
 * IStorage, IStream and IEnumSTATSTG objects behind them. Written from
 * Microsoft's open specification of the file format, [MS-CFB] "Compound
 * File Binary File Format", and the Platform SDK documentation of the
 * interfaces.
 *
 * How it works. Opening a file reads its header, FAT, mini FAT and
 * directory into a tree of nodes (one per storage or stream). A stream's
 * bytes stay in the file until it is changed: reads follow its sector
 * chain there (a small stream's chain is in the mini stream, itself a
 * chain in the file). The first change of a stream loads it into memory.
 * A change of any kind marks the file dirty; Commit of the root (and the
 * last Release of a root opened in direct mode) writes the whole file
 * anew: version 3 (512-byte sectors), streams of 4096 bytes and more in
 * sectors of their own, smaller ones in the mini stream, each storage's
 * children as a balanced binary tree coloured as a red-black tree.
 * Before writing, every stream is read into memory, so the old sectors
 * may be overwritten. Revert of a transacted root reads the file again.
 *
 * Our choices: sharing modes are not enforced among a process's own
 * opens (the same stream may be opened twice); a sub-storage's Commit
 * does nothing of its own, its changes reach the file with the root's.
 * Version 4 files (4096-byte sectors) are read; files are written as
 * version 3, so a stream is at most 4 GiB - 1 (as in version 3).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#define _OLE32_
#include "../lib/mini.h"
#include <objbase.h>

#define FREESECT 0xFFFFFFFFu
#define ENDOFCHAIN 0xFFFFFFFEu
#define FATSECT 0xFFFFFFFDu
#define DIFSECT 0xFFFFFFFCu
#define NOSTREAM 0xFFFFFFFFu
#define MINI_CUTOFF 4096
#define MINI_SIZE 64
#define MAX_SECTORS 0x00FFFFFF          /* a sanity limit for chains we follow */

enum { T_EMPTY, T_STORAGE, T_STREAM, T_ROOT = 5 };

static const u8 cf_sig[8] = { 0xD0, 0xCF, 0x11, 0xE0, 0xA1, 0xB1, 0x1A, 0xE1 };

static void *zalloc(u32 n) { return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n ? n : 1); }
static void zfree(void *p) { if (p) HeapFree(GetProcessHeap(), 0, p); }

static u32 rd32(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }
static u16 rd16(const u8 *p) { return (u16)(p[0] | p[1] << 8); }
static void wr32(u8 *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24); }
static void wr16(u8 *p, u16 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }

/* ------------------------------------------------------------ the model */

struct node {
    WCHAR name[32];
    u32 nlen;                   /* characters, without the 0 */
    u8 type;
    CLSID clsid;
    DWORD state;
    FILETIME ctime, mtime;
    struct node *parent, *kids, *next;
    /* the bytes: data (when loaded or new) or the chain in the file */
    u32 size;
    u8 *data;
    u32 cap;
    int loaded;
    u32 start;                  /* first sector (or mini sector) in the file */
    u32 *chain;                 /* the stream's sectors, when looked up */
    u32 nchain;
    int mini;                   /* the chain is of mini sectors */
};

struct cf {
    LONG refs;                  /* the root storage object and every object below it */
    HANDLE file;                /* or */
    ILockBytes *lb;
    DWORD mode;                 /* of the root */
    int writable, dirty, delete_on_release;
    char path[MAX_PATH];
    u32 ssz;                    /* sector size */
    u32 *fat, nfat;             /* entries */
    u32 *mfat, nmfat;
    struct node *root;
    int broken;                 /* a read failed: the file is not what the header says */
};

static void node_free(struct node *n)
{
    while (n) {
        struct node *x = n->next;
        node_free(n->kids);
        zfree(n->data);
        zfree(n->chain);
        zfree(n);
        n = x;
    }
}

static WCHAR up(WCHAR c)
{
    if (c >= 'a' && c <= 'z')
        return (WCHAR)(c - 32);
    if (c >= 0xE0 && c <= 0xFE && c != 0xF7)
        return (WCHAR)(c - 32);
    return c;
}

/* [MS-CFB] 2.6.4: shorter names first, then by upper-cased characters */
static int name_cmp(const WCHAR *a, u32 al, const WCHAR *b, u32 bl)
{
    if (al != bl)
        return al < bl ? -1 : 1;
    for (u32 i = 0; i < al; i++) {
        WCHAR x = up(a[i]), y = up(b[i]);
        if (x != y)
            return x < y ? -1 : 1;
    }
    return 0;
}

static struct node *kid_find(struct node *dir, const WCHAR *name)
{
    u32 l = wlen(name);
    for (struct node *k = dir->kids; k; k = k->next)
        if (!name_cmp(k->name, k->nlen, name, l))
            return k;
    return NULL;
}

static void now(FILETIME *ft)
{
    SYSTEMTIME st;
    GetSystemTime(&st);
    SystemTimeToFileTime(&st, ft);
}

/* ------------------------------------------------------ the file's bytes */

static int dev_read(struct cf *c, u64 off, void *buf, u32 n)
{
    if (c->lb) {
        ULARGE_INTEGER o;
        ULONG got = 0;
        o.QuadPart = off;
        return SUCCEEDED(ILockBytes_ReadAt(c->lb, o, buf, n, &got)) && got == n;
    }
    LONG hi = (LONG)(off >> 32);
    if (SetFilePointer(c->file, (LONG)(u32)off, &hi, FILE_BEGIN) == INVALID_SET_FILE_POINTER && GetLastError() != NO_ERROR)
        return 0;
    DWORD got = 0;
    return ReadFile(c->file, buf, n, &got, NULL) && got == n;
}

static int dev_write(struct cf *c, u64 off, const void *buf, u32 n)
{
    if (c->lb) {
        ULARGE_INTEGER o;
        ULONG put = 0;
        o.QuadPart = off;
        return SUCCEEDED(ILockBytes_WriteAt(c->lb, o, buf, n, &put)) && put == n;
    }
    LONG hi = (LONG)(off >> 32);
    if (SetFilePointer(c->file, (LONG)(u32)off, &hi, FILE_BEGIN) == INVALID_SET_FILE_POINTER && GetLastError() != NO_ERROR)
        return 0;
    DWORD put = 0;
    return WriteFile(c->file, buf, n, &put, NULL) && put == n;
}

static int dev_truncate(struct cf *c, u64 size)
{
    if (c->lb) {
        ULARGE_INTEGER s;
        s.QuadPart = size;
        return SUCCEEDED(ILockBytes_SetSize(c->lb, s));
    }
    LONG hi = (LONG)(size >> 32);
    if (SetFilePointer(c->file, (LONG)(u32)size, &hi, FILE_BEGIN) == INVALID_SET_FILE_POINTER && GetLastError() != NO_ERROR)
        return 0;
    return SetEndOfFile(c->file);
}

static u64 dev_size(struct cf *c)
{
    if (c->lb) {
        STATSTG st;
        if (FAILED(ILockBytes_Stat(c->lb, &st, STATFLAG_NONAME)))
            return 0;
        return st.cbSize.QuadPart;
    }
    DWORD hi = 0, lo = GetFileSize(c->file, &hi);
    if (lo == INVALID_FILE_SIZE && GetLastError() != NO_ERROR)
        return 0;
    return (u64)hi << 32 | lo;
}

static u64 sec_off(struct cf *c, u32 s) { return (u64)(s + 1) * c->ssz; }

/* the chain from first in fat (n entries): its sectors, at most max */
static u32 *chain_of(const u32 *fat, u32 n, u32 first, u32 max, u32 *count)
{
    u32 cap = 16, k = 0;
    u32 *v = zalloc(cap * 4);
    for (u32 s = first; s != ENDOFCHAIN && s != FREESECT; s = fat[s]) {
        if (!v || s >= n || k > max || k >= MAX_SECTORS) {
            zfree(v);
            return NULL;
        }
        if (k == cap) {
            u32 *w = zalloc(cap * 2 * 4);
            if (!w) {
                zfree(v);
                return NULL;
            }
            memcpy(w, v, cap * 4);
            zfree(v);
            v = w;
            cap *= 2;
        }
        v[k++] = s;
    }
    *count = k;
    return v;
}

static int node_chain(struct cf *c, struct node *n)
{
    if (n->chain || n->loaded || !n->size)
        return 1;
    n->mini = n->type != T_ROOT && n->size < MINI_CUTOFF;
    u32 unit = n->mini ? MINI_SIZE : c->ssz, need = (n->size + unit - 1) / unit;
    n->chain = n->mini ? chain_of(c->mfat, c->nmfat, n->start, need, &n->nchain)
                       : chain_of(c->fat, c->nfat, n->start, need, &n->nchain);
    if (!n->chain || n->nchain < need) {
        c->broken = 1;
        return 0;
    }
    return 1;
}

/* n bytes of a stream from pos (pos + n <= size) */
static int node_read(struct cf *c, struct node *s, u32 pos, u8 *buf, u32 n)
{
    if (s->loaded) {
        memcpy(buf, s->data + pos, n);
        return 1;
    }
    if (!node_chain(c, s))
        return 0;
    u32 unit = s->mini ? MINI_SIZE : c->ssz;
    while (n) {
        u32 i = pos / unit, o = pos % unit, k = unit - o;
        if (k > n)
            k = n;
        if (s->mini) {
            if (!node_read(c, c->root, s->chain[i] * MINI_SIZE + o, buf, k))
                return 0;
        } else if (!dev_read(c, sec_off(c, s->chain[i]) + o, buf, k)) {
            return 0;
        }
        buf += k;
        pos += k;
        n -= k;
    }
    return 1;
}

/* a stream's bytes in memory, room for at least want */
static int node_load(struct cf *c, struct node *s, u32 want)
{
    if (!s->loaded) {
        u32 cap = want > s->size ? want : s->size;
        u8 *d = zalloc(cap);
        if (!d)
            return 0;
        if (s->size && !node_read(c, s, 0, d, s->size)) {
            zfree(d);
            return 0;
        }
        s->data = d;
        s->cap = cap;
        s->loaded = 1;
        zfree(s->chain);
        s->chain = NULL;
        return 1;
    }
    if (want > s->cap) {
        u32 cap = s->cap * 2 > want ? s->cap * 2 : want;
        u8 *d = zalloc(cap);
        if (!d)
            return 0;
        memcpy(d, s->data, s->size);
        zfree(s->data);
        s->data = d;
        s->cap = cap;
    }
    return 1;
}

/* ------------------------------------------------------------- reading */

/* the siblings tree of entry i, in order, as the list of dir's kids */
static int tree_walk(struct cf *c, const u8 *dir, u32 nent, u32 i, struct node *parent, struct node ***tail,
                     u8 *seen, u32 depth);

static struct node *entry_node(struct cf *c, const u8 *e, struct node *parent)
{
    struct node *n = zalloc(sizeof *n);
    if (!n)
        return NULL;
    u32 bytes = rd16(e + 64);
    u32 l = bytes >= 2 ? bytes / 2 - 1 : 0;
    if (l > 31)
        l = 31;
    for (u32 i = 0; i < l; i++)
        n->name[i] = rd16(e + i * 2);
    n->nlen = l;
    n->type = e[66];
    memcpy(&n->clsid, e + 80, 16);
    n->state = rd32(e + 96);
    n->ctime.dwLowDateTime = rd32(e + 100);
    n->ctime.dwHighDateTime = rd32(e + 104);
    n->mtime.dwLowDateTime = rd32(e + 108);
    n->mtime.dwHighDateTime = rd32(e + 112);
    n->start = rd32(e + 116);
    n->size = rd32(e + 120);
    if (c->ssz != 512 && rd32(e + 124))
        n->size = 0xFFFFFFFFu;     /* beyond what we can hold (version 3's high half may be garbage) */
    n->parent = parent;
    return n;
}

static int tree_walk(struct cf *c, const u8 *dir, u32 nent, u32 i, struct node *parent, struct node ***tail,
                     u8 *seen, u32 depth)
{
    if (i == NOSTREAM)
        return 1;
    if (i >= nent || seen[i] || depth > 64)
        return 0;
    seen[i] = 1;
    const u8 *e = dir + i * 128;
    if (!tree_walk(c, dir, nent, rd32(e + 68), parent, tail, seen, depth + 1))
        return 0;
    if (e[66] == T_STORAGE || e[66] == T_STREAM) {
        struct node *n = entry_node(c, e, parent);
        if (!n)
            return 0;
        **tail = n;
        *tail = &n->next;
        if (n->type == T_STORAGE) {
            struct node **t = &n->kids;
            if (!tree_walk(c, dir, nent, rd32(e + 76), n, &t, seen, 0))
                return 0;
        }
    }
    return tree_walk(c, dir, nent, rd32(e + 72), parent, tail, seen, depth + 1);
}

static void cf_unload(struct cf *c)
{
    node_free(c->root);
    c->root = NULL;
    zfree(c->fat);
    zfree(c->mfat);
    c->fat = c->mfat = NULL;
    c->nfat = c->nmfat = 0;
}

static HRESULT cf_load(struct cf *c)
{
    u8 h[512];
    u64 fsize = dev_size(c);
    if (fsize < 512 || !dev_read(c, 0, h, 512))
        return STG_E_FILEALREADYEXISTS;     /* as Windows says of a file that is not a storage */
    if (memcmp(h, cf_sig, 8))
        return STG_E_FILEALREADYEXISTS;
    u16 major = rd16(h + 26), shift = rd16(h + 30), mshift = rd16(h + 32);
    if (rd16(h + 28) != 0xFFFE || !((major == 3 && shift == 9) || (major == 4 && shift == 12)) || mshift != 6)
        return STG_E_INVALIDHEADER;
    c->ssz = 1u << shift;
    u32 nfatsec = rd32(h + 44), dir1 = rd32(h + 48), mfat1 = rd32(h + 60), nmfatsec = rd32(h + 64);
    u32 dif1 = rd32(h + 68), ndif = rd32(h + 72);
    u32 per = c->ssz / 4;
    u64 maxsec = fsize / c->ssz;
    if (nfatsec > maxsec || nmfatsec > maxsec || ndif > maxsec)
        return STG_E_DOCFILECORRUPT;
    /* the FAT sectors: 109 in the header, the rest in the DIFAT chain */
    u32 *fatsec = zalloc(nfatsec * 4 + 4);
    if (!fatsec)
        return STG_E_INSUFFICIENTMEMORY;
    u32 k = 0;
    for (u32 i = 0; i < 109 && k < nfatsec; i++)
        fatsec[k++] = rd32(h + 76 + i * 4);
    u8 *sec = zalloc(c->ssz);
    HRESULT hr = STG_E_DOCFILECORRUPT;
    if (!sec)
        goto fail;
    for (u32 d = dif1, n = 0; k < nfatsec && d != ENDOFCHAIN && d != FREESECT && n < ndif; n++) {
        if (!dev_read(c, sec_off(c, d), sec, c->ssz))
            goto fail;
        for (u32 i = 0; i < per - 1 && k < nfatsec; i++)
            fatsec[k++] = rd32(sec + i * 4);
        d = rd32(sec + (per - 1) * 4);
    }
    if (k < nfatsec)
        goto fail;
    c->nfat = nfatsec * per;
    c->fat = zalloc(c->nfat * 4);
    if (!c->fat) {
        hr = STG_E_INSUFFICIENTMEMORY;
        goto fail;
    }
    for (u32 i = 0; i < nfatsec; i++)
        if (!dev_read(c, sec_off(c, fatsec[i]), (u8 *)c->fat + i * c->ssz, c->ssz))
            goto fail;
    /* the mini FAT */
    if (nmfatsec && mfat1 != ENDOFCHAIN) {
        u32 n, *ch = chain_of(c->fat, c->nfat, mfat1, nmfatsec, &n);
        if (!ch)
            goto fail;
        c->nmfat = n * per;
        c->mfat = zalloc(c->nmfat * 4);
        for (u32 i = 0; c->mfat && i < n; i++)
            if (!dev_read(c, sec_off(c, ch[i]), (u8 *)c->mfat + i * c->ssz, c->ssz)) {
                zfree(ch);
                goto fail;
            }
        zfree(ch);
        if (!c->mfat) {
            hr = STG_E_INSUFFICIENTMEMORY;
            goto fail;
        }
    }
    /* the directory */
    {
        u32 n, *ch = chain_of(c->fat, c->nfat, dir1, (u32)maxsec, &n);
        if (!ch || !n) {
            zfree(ch);
            goto fail;
        }
        u32 nent = n * (c->ssz / 128);
        u8 *dir = zalloc(n * c->ssz), *seen = zalloc(nent);
        int ok = dir && seen;
        for (u32 i = 0; ok && i < n; i++)
            ok = dev_read(c, sec_off(c, ch[i]), dir + i * c->ssz, c->ssz);
        zfree(ch);
        if (ok && dir[66] == T_ROOT) {
            c->root = entry_node(c, dir, NULL);
            seen[0] = 1;
            struct node **t = c->root ? &c->root->kids : NULL;
            ok = c->root && tree_walk(c, dir, nent, rd32(dir + 76), c->root, &t, seen, 0);
        } else {
            ok = 0;
        }
        zfree(dir);
        zfree(seen);
        if (!ok)
            goto fail;
    }
    zfree(fatsec);
    zfree(sec);
    return S_OK;
fail:
    zfree(fatsec);
    zfree(sec);
    cf_unload(c);
    return hr;
}

/* ------------------------------------------------------------- writing */

struct wctx {
    struct cf *c;
    struct node **ent;          /* directory order */
    u32 nent, cap;
    u32 *fat, nfat;             /* the new FAT */
    u32 next;                   /* next free sector */
    u32 *mfat, nmfat, mnext;    /* the new mini FAT */
    u8 *mini;                   /* the new mini stream */
    u32 msize, mcap;
    u32 *left, *right, *child, *startv;
    u8 *color;
};

static int ent_add(struct wctx *w, struct node *n)
{
    if (w->nent == w->cap) {
        u32 cap = w->cap ? w->cap * 2 : 32;
        struct node **e = zalloc(cap * sizeof *e);
        if (!e)
            return 0;
        memcpy(e, w->ent, w->nent * sizeof *e);
        zfree(w->ent);
        w->ent = e;
        w->cap = cap;
    }
    w->ent[w->nent++] = n;
    return 1;
}

static int collect(struct wctx *w, struct node *dir)
{
    for (struct node *k = dir->kids; k; k = k->next) {
        if (!ent_add(w, k))
            return 0;
        if (k->type == T_STORAGE && !collect(w, k))
            return 0;
    }
    return 1;
}

static u32 ent_index(struct wctx *w, struct node *n)
{
    for (u32 i = 0; i < w->nent; i++)
        if (w->ent[i] == n)
            return i;
    return NOSTREAM;
}

/* a balanced tree of sorted[lo, hi): its root; nodes at the deepest
 * level of a tree that is not full are red, the rest black */
static u32 build(struct wctx *w, u32 *sorted, int lo, int hi, int depth, int maxd, int full)
{
    if (lo >= hi)
        return NOSTREAM;
    int mid = (lo + hi) / 2;
    u32 i = sorted[mid];
    w->left[i] = build(w, sorted, lo, mid, depth + 1, maxd, full);
    w->right[i] = build(w, sorted, mid + 1, hi, depth + 1, maxd, full);
    w->color[i] = (!full && depth == maxd) ? 0 : 1;
    return i;
}

static int tree_of(struct wctx *w, struct node *dir, u32 di)
{
    u32 n = 0;
    for (struct node *k = dir->kids; k; k = k->next)
        n++;
    w->child[di] = NOSTREAM;
    if (!n)
        return 1;
    u32 *s = zalloc(n * 4);
    if (!s)
        return 0;
    u32 m = 0;
    for (struct node *k = dir->kids; k; k = k->next) {     /* insertion sort */
        u32 i = ent_index(w, k), j = m++;
        while (j && name_cmp(w->ent[s[j - 1]]->name, w->ent[s[j - 1]]->nlen, k->name, k->nlen) > 0) {
            s[j] = s[j - 1];
            j--;
        }
        s[j] = i;
    }
    int maxd = 0;
    while ((2u << maxd) - 1 < n)
        maxd++;
    int full = (2u << maxd) - 1 == n;
    w->child[di] = build(w, s, 0, (int)n, 0, maxd, full);
    zfree(s);
    for (struct node *k = dir->kids; k; k = k->next)
        if (k->type == T_STORAGE && !tree_of(w, k, ent_index(w, k)))
            return 0;
    return 1;
}

static int fat_grow(u32 **v, u32 *n, u32 want)
{
    if (want <= *n)
        return 1;
    u32 cap = *n ? *n : 128;
    while (cap < want)
        cap *= 2;
    u32 *x = zalloc(cap * 4);
    if (!x)
        return 0;
    memset(x, 0xFF, cap * 4);
    if (*v)
        memcpy(x, *v, *n * 4);
    zfree(*v);
    *v = x;
    *n = cap;
    return 1;
}

/* count sectors in a new chain in the FAT: the first one */
static u32 chain_new(struct wctx *w, u32 count)
{
    if (!count)
        return ENDOFCHAIN;
    if (!fat_grow(&w->fat, &w->nfat, w->next + count))
        return FREESECT;
    u32 first = w->next;
    for (u32 i = 0; i < count; i++)
        w->fat[first + i] = i + 1 < count ? first + i + 1 : ENDOFCHAIN;
    w->next += count;
    return first;
}

static int write_bytes(struct wctx *w, u32 first, const u8 *p, u32 n)
{
    struct cf *c = w->c;
    u32 s = first;
    u8 *pad = NULL;
    while (n) {
        u32 k = n < c->ssz ? n : c->ssz;
        const u8 *src = p;
        if (k < c->ssz) {
            pad = zalloc(c->ssz);
            if (!pad)
                return 0;
            memcpy(pad, p, k);
            src = pad;
        }
        if (!dev_write(c, sec_off(c, s), src, c->ssz)) {
            zfree(pad);
            return 0;
        }
        p += k;
        n -= k;
        s = w->fat[s];
    }
    zfree(pad);
    return 1;
}

static HRESULT cf_flush(struct cf *c)
{
    if (!c->writable)
        return STG_E_ACCESSDENIED;
    struct wctx w;
    memset(&w, 0, sizeof w);
    w.c = c;
    HRESULT hr = STG_E_INSUFFICIENTMEMORY;
    if (!ent_add(&w, c->root) || !collect(&w, c->root))
        goto out;
    /* every stream into memory: the old sectors are about to go */
    for (u32 i = 1; i < w.nent; i++)
        if (w.ent[i]->type == T_STREAM && !node_load(c, w.ent[i], 0)) {
            hr = c->broken ? STG_E_DOCFILECORRUPT : STG_E_INSUFFICIENTMEMORY;
            goto out;
        }
    c->ssz = 512;               /* written as version 3 */
    w.left = zalloc(w.nent * 4);
    w.right = zalloc(w.nent * 4);
    w.child = zalloc(w.nent * 4);
    w.startv = zalloc(w.nent * 4);
    w.color = zalloc(w.nent);
    if (!w.left || !w.right || !w.child || !w.startv || !w.color)
        goto out;
    w.left[0] = w.right[0] = NOSTREAM;
    w.color[0] = 1;
    if (!tree_of(&w, c->root, 0))
        goto out;
    /* the small streams into the new mini stream */
    for (u32 i = 1; i < w.nent; i++) {
        struct node *n = w.ent[i];
        w.startv[i] = ENDOFCHAIN;
        if (n->type != T_STREAM || !n->size || n->size >= MINI_CUTOFF)
            continue;
        u32 cnt = (n->size + MINI_SIZE - 1) / MINI_SIZE;
        if (!fat_grow(&w.mfat, &w.nmfat, w.mnext + cnt))
            goto out;
        w.startv[i] = w.mnext;
        for (u32 j = 0; j < cnt; j++)
            w.mfat[w.mnext + j] = j + 1 < cnt ? w.mnext + j + 1 : ENDOFCHAIN;
        u32 need = (w.mnext + cnt) * MINI_SIZE;
        if (need > w.mcap) {
            u32 cap = w.mcap ? w.mcap * 2 : 4096;
            while (cap < need)
                cap *= 2;
            u8 *m = zalloc(cap);
            if (!m)
                goto out;
            memcpy(m, w.mini, w.msize);
            zfree(w.mini);
            w.mini = m;
            w.mcap = cap;
        }
        memcpy(w.mini + w.mnext * MINI_SIZE, n->data, n->size);
        w.mnext += cnt;
        w.msize = w.mnext * MINI_SIZE;
    }
    /* sectors: the big streams, the mini stream, the directory, the mini FAT */
    for (u32 i = 1; i < w.nent; i++) {
        struct node *n = w.ent[i];
        if (n->type != T_STREAM || n->size < MINI_CUTOFF)
            continue;
        if ((w.startv[i] = chain_new(&w, (n->size + 511) / 512)) == FREESECT)
            goto out;
    }
    u32 mini_start = w.msize ? chain_new(&w, (w.msize + 511) / 512) : ENDOFCHAIN;
    u32 ndir = (w.nent + 3) / 4;
    u32 dir_start = chain_new(&w, ndir);
    u32 nmf = (w.mnext + 127) / 128;
    u32 mf_start = nmf ? chain_new(&w, nmf) : ENDOFCHAIN;
    if (mini_start == FREESECT || dir_start == FREESECT || mf_start == FREESECT)
        goto out;
    /* the FAT and DIFAT sectors themselves, at the end */
    u32 nfs = 0, nds = 0;
    for (;;) {
        u32 total = w.next + nfs + nds;
        u32 want_f = (total + 127) / 128, want_d = want_f > 109 ? (want_f - 109 + 126) / 127 : 0;
        if (want_f == nfs && want_d == nds)
            break;
        nfs = want_f;
        nds = want_d;
    }
    u32 fat_first = w.next, dif_first = w.next + nfs;
    if (!fat_grow(&w.fat, &w.nfat, (nfs + 0) * 128) || !fat_grow(&w.fat, &w.nfat, w.next + nfs + nds))
        goto out;
    for (u32 i = 0; i < nfs; i++)
        w.fat[fat_first + i] = FATSECT;
    for (u32 i = 0; i < nds; i++)
        w.fat[dif_first + i] = DIFSECT;
    u32 total = w.next + nfs + nds;
    hr = STG_E_WRITEFAULT;
    /* the data */
    for (u32 i = 1; i < w.nent; i++) {
        struct node *n = w.ent[i];
        if (n->type == T_STREAM && n->size >= MINI_CUTOFF && !write_bytes(&w, w.startv[i], n->data, n->size))
            goto out;
    }
    if (w.msize && !write_bytes(&w, mini_start, w.mini, w.msize))
        goto out;
    /* the directory */
    {
        u8 *d = zalloc(ndir * 512);
        if (!d) {
            hr = STG_E_INSUFFICIENTMEMORY;
            goto out;
        }
        for (u32 i = 0; i < ndir * 4; i++) {
            u8 *e = d + i * 128;
            if (i >= w.nent) {
                wr32(e + 68, NOSTREAM);
                wr32(e + 72, NOSTREAM);
                wr32(e + 76, NOSTREAM);
                continue;
            }
            struct node *n = w.ent[i];
            for (u32 j = 0; j < n->nlen; j++)
                wr16(e + j * 2, n->name[j]);
            wr16(e + 64, (u16)((n->nlen + 1) * 2));
            e[66] = i ? n->type : T_ROOT;
            e[67] = w.color[i];
            wr32(e + 68, w.left[i]);
            wr32(e + 72, w.right[i]);
            wr32(e + 76, n->type == T_STREAM ? NOSTREAM : w.child[i]);
            if (n->type != T_STREAM)
                memcpy(e + 80, &n->clsid, 16);
            wr32(e + 96, n->state);
            if (i && n->type == T_STORAGE) {
                wr32(e + 100, n->ctime.dwLowDateTime);
                wr32(e + 104, n->ctime.dwHighDateTime);
            }
            if (n->type != T_STREAM) {
                wr32(e + 108, n->mtime.dwLowDateTime);
                wr32(e + 112, n->mtime.dwHighDateTime);
            }
            if (!i) {
                wr32(e + 116, w.msize ? mini_start : ENDOFCHAIN);
                wr32(e + 120, w.msize);
            } else if (n->type == T_STREAM) {
                wr32(e + 116, n->size ? w.startv[i] : ENDOFCHAIN);
                wr32(e + 120, n->size);
            }
        }
        int ok = write_bytes(&w, dir_start, d, ndir * 512);
        zfree(d);
        if (!ok)
            goto out;
    }
    if (nmf) {
        u8 *m = zalloc(nmf * 512);
        if (!m) {
            hr = STG_E_INSUFFICIENTMEMORY;
            goto out;
        }
        memset(m, 0xFF, nmf * 512);
        memcpy(m, w.mfat, w.mnext * 4);
        int ok = write_bytes(&w, mf_start, m, nmf * 512);
        zfree(m);
        if (!ok)
            goto out;
    }
    /* the FAT sectors, written straight (they are not a chain) */
    for (u32 i = 0; i < nfs; i++)
        if (!dev_write(c, sec_off(c, fat_first + i), (u8 *)w.fat + i * 512, 512))
            goto out;
    /* the DIFAT sectors: FAT sector numbers past the header's 109 */
    for (u32 i = 0; i < nds; i++) {
        u8 b[512];
        memset(b, 0xFF, sizeof b);
        for (u32 j = 0; j < 127; j++) {
            u32 f = 109 + i * 127 + j;
            if (f < nfs)
                wr32(b + j * 4, fat_first + f);
        }
        wr32(b + 508, i + 1 < nds ? dif_first + i + 1 : ENDOFCHAIN);
        if (!dev_write(c, sec_off(c, dif_first + i), b, 512))
            goto out;
    }
    /* the header */
    {
        u8 h[512];
        memset(h, 0, sizeof h);
        memcpy(h, cf_sig, 8);
        wr16(h + 24, 0x3E);
        wr16(h + 26, 3);
        wr16(h + 28, 0xFFFE);
        wr16(h + 30, 9);
        wr16(h + 32, 6);
        wr32(h + 44, nfs);
        wr32(h + 48, dir_start);
        wr32(h + 56, MINI_CUTOFF);
        wr32(h + 60, mf_start);
        wr32(h + 64, nmf);
        wr32(h + 68, nds ? dif_first : ENDOFCHAIN);
        wr32(h + 72, nds);
        for (u32 i = 0; i < 109; i++)
            wr32(h + 76 + i * 4, i < nfs ? fat_first + i : FREESECT);
        if (!dev_write(c, 0, h, 512) || !dev_truncate(c, (u64)(total + 1) * 512))
            goto out;
        if (c->lb)
            ILockBytes_Flush(c->lb);
        else
            FlushFileBuffers(c->file);
    }
    c->dirty = 0;
    hr = S_OK;
out:
    zfree(w.ent);
    zfree(w.fat);
    zfree(w.mfat);
    zfree(w.mini);
    zfree(w.left);
    zfree(w.right);
    zfree(w.child);
    zfree(w.startv);
    zfree(w.color);
    return hr;
}

static void cf_release(struct cf *c)
{
    if (InterlockedDecrement(&c->refs))
        return;
    if (c->dirty && c->writable && !(c->mode & STGM_TRANSACTED))
        cf_flush(c);
    cf_unload(c);
    if (c->lb)
        ILockBytes_Release(c->lb);
    if (c->file && c->file != INVALID_HANDLE_VALUE)
        CloseHandle(c->file);
    if (c->delete_on_release && c->path[0])
        DeleteFileA(c->path);
    zfree(c);
}

/* ------------------------------------------------------------- objects */

struct stg {
    IStorage i;
    LONG refs;
    struct cf *c;
    struct node *n;
    DWORD mode;
};

struct stm {
    IStream i;
    LONG refs;
    struct cf *c;
    struct node *n;
    DWORD mode;
    u32 pos;
};

struct enm {
    IEnumSTATSTG i;
    LONG refs;
    struct cf *c;
    struct node *dir;
    u32 at;
};

static const IStorageVtbl stg_vt;
static const IStreamVtbl stm_vt;
static const IEnumSTATSTGVtbl enm_vt;

static int can_write(DWORD mode) { return (mode & 3) == STGM_WRITE || (mode & 3) == STGM_READWRITE; }

static HRESULT stg_new(struct cf *c, struct node *n, DWORD mode, IStorage **out)
{
    struct stg *s = zalloc(sizeof *s);
    if (!s)
        return STG_E_INSUFFICIENTMEMORY;
    s->i.lpVtbl = (IStorageVtbl *)&stg_vt;
    s->refs = 1;
    s->c = c;
    s->n = n;
    s->mode = mode;
    InterlockedIncrement(&c->refs);
    *out = &s->i;
    return S_OK;
}

static HRESULT stm_new(struct cf *c, struct node *n, DWORD mode, IStream **out)
{
    struct stm *s = zalloc(sizeof *s);
    if (!s)
        return STG_E_INSUFFICIENTMEMORY;
    s->i.lpVtbl = (IStreamVtbl *)&stm_vt;
    s->refs = 1;
    s->c = c;
    s->n = n;
    s->mode = mode;
    InterlockedIncrement(&c->refs);
    *out = &s->i;
    return S_OK;
}

static void fill_stat(struct node *n, STATSTG *st, DWORD flag, DWORD mode)
{
    memset(st, 0, sizeof *st);
    if (!(flag & STATFLAG_NONAME)) {
        st->pwcsName = CoTaskMemAlloc((n->nlen + 1) * 2);
        if (st->pwcsName) {
            memcpy(st->pwcsName, n->name, n->nlen * 2);
            st->pwcsName[n->nlen] = 0;
        }
    }
    st->type = n->type == T_STREAM ? STGTY_STREAM : STGTY_STORAGE;
    st->cbSize.QuadPart = n->type == T_STREAM ? n->size : 0;
    st->mtime = n->mtime;
    st->ctime = n->ctime;
    st->grfMode = mode;
    st->clsid = n->clsid;
    st->grfStateBits = n->state;
}

/* ---- IStorage */

#define STG(t) ((struct stg *)(t))

static HRESULT STDMETHODCALLTYPE s_qi(IStorage *t, REFIID r, void **o)
{
    if (!o)
        return E_POINTER;
    if (IsEqualGUID(r, &IID_IUnknown) || IsEqualGUID(r, &IID_IStorage)) {
        *o = t;
        IStorage_AddRef(t);
        return S_OK;
    }
    *o = NULL;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE s_addref(IStorage *t) { return (ULONG)InterlockedIncrement(&STG(t)->refs); }
static ULONG STDMETHODCALLTYPE s_release(IStorage *t)
{
    struct stg *s = STG(t);
    LONG r = InterlockedDecrement(&s->refs);
    if (!r) {
        cf_release(s->c);
        zfree(s);
    }
    return (ULONG)r;
}

static int valid_name(const WCHAR *n)
{
    if (!n || !n[0])
        return 0;
    u32 l = wlen(n);
    if (l > 31)
        return 0;
    for (u32 i = 0; i < l; i++)
        if (n[i] == '/' || n[i] == '\\' || n[i] == ':' || n[i] == '!')
            return 0;
    return 1;
}

static struct node *kid_new(struct stg *s, const WCHAR *name, u8 type)
{
    struct node *k = zalloc(sizeof *k);
    if (!k)
        return NULL;
    k->nlen = wlen(name);
    memcpy(k->name, name, k->nlen * 2);
    k->type = type;
    k->parent = s->n;
    k->loaded = type == T_STREAM;
    if (type == T_STORAGE) {
        now(&k->ctime);
        k->mtime = k->ctime;
    }
    k->next = s->n->kids;
    s->n->kids = k;
    s->c->dirty = 1;
    return k;
}

static void kid_unlink(struct node *k)
{
    struct node **p = &k->parent->kids;
    while (*p && *p != k)
        p = &(*p)->next;
    if (*p)
        *p = k->next;
    k->next = NULL;
}

static HRESULT STDMETHODCALLTYPE s_createstream(IStorage *t, LPCOLESTR name, DWORD mode, DWORD r1, DWORD r2, IStream **out)
{
    struct stg *s = STG(t);
    if (!out)
        return STG_E_INVALIDPOINTER;
    *out = NULL;
    if (!valid_name(name))
        return STG_E_INVALIDNAME;
    if (!can_write(s->mode) || !s->c->writable)
        return STG_E_ACCESSDENIED;
    struct node *k = kid_find(s->n, name);
    if (k) {
        if (!(mode & STGM_CREATE))
            return STG_E_FILEALREADYEXISTS;
        if (k->type != T_STREAM) {
            kid_unlink(k);
            node_free(k);
            k = NULL;
        } else {
            zfree(k->chain);
            k->chain = NULL;
            k->loaded = 1;
            k->size = 0;
            s->c->dirty = 1;
        }
    }
    if (!k && !(k = kid_new(s, name, T_STREAM)))
        return STG_E_INSUFFICIENTMEMORY;
    return stm_new(s->c, k, mode, out);
}

static HRESULT STDMETHODCALLTYPE s_openstream(IStorage *t, LPCOLESTR name, void *r1, DWORD mode, DWORD r2, IStream **out)
{
    struct stg *s = STG(t);
    if (!out)
        return STG_E_INVALIDPOINTER;
    *out = NULL;
    if (!name)
        return STG_E_INVALIDNAME;
    struct node *k = kid_find(s->n, name);
    if (!k || k->type != T_STREAM)
        return STG_E_FILENOTFOUND;
    if (can_write(mode) && (!can_write(s->mode) || !s->c->writable))
        return STG_E_ACCESSDENIED;
    return stm_new(s->c, k, mode, out);
}

static HRESULT STDMETHODCALLTYPE s_createstorage(IStorage *t, LPCOLESTR name, DWORD mode, DWORD r1, DWORD r2, IStorage **out)
{
    struct stg *s = STG(t);
    if (!out)
        return STG_E_INVALIDPOINTER;
    *out = NULL;
    if (!valid_name(name))
        return STG_E_INVALIDNAME;
    if (!can_write(s->mode) || !s->c->writable)
        return STG_E_ACCESSDENIED;
    struct node *k = kid_find(s->n, name);
    if (k) {
        if (!(mode & STGM_CREATE))
            return STG_E_FILEALREADYEXISTS;
        kid_unlink(k);
        node_free(k);
    }
    if (!(k = kid_new(s, name, T_STORAGE)))
        return STG_E_INSUFFICIENTMEMORY;
    return stg_new(s->c, k, mode, out);
}

static HRESULT STDMETHODCALLTYPE s_openstorage(IStorage *t, LPCOLESTR name, IStorage *prio, DWORD mode, SNB x, DWORD r,
                                               IStorage **out)
{
    struct stg *s = STG(t);
    if (!out)
        return STG_E_INVALIDPOINTER;
    *out = NULL;
    if (!name)
        return STG_E_INVALIDNAME;
    struct node *k = kid_find(s->n, name);
    if (!k || k->type != T_STORAGE)
        return STG_E_FILENOTFOUND;
    if (can_write(mode) && (!can_write(s->mode) || !s->c->writable))
        return STG_E_ACCESSDENIED;
    return stg_new(s->c, k, mode, out);
}

/* copies src's children into dst (a storage of the same or another file) */
static HRESULT copy_into(IStorage *src, IStorage *dst, const IID *exclude, DWORD nx, SNB snb)
{
    IEnumSTATSTG *e;
    HRESULT hr = IStorage_EnumElements(src, 0, NULL, 0, &e);
    if (FAILED(hr))
        return hr;
    STATSTG st;
    STATSTG me;
    if (SUCCEEDED(IStorage_Stat(src, &me, STATFLAG_NONAME))) {
        IStorage_SetClass(dst, &me.clsid);
        IStorage_SetStateBits(dst, me.grfStateBits, 0xFFFFFFFF);
    }
    int no_storages = 0, no_streams = 0;
    for (; exclude && nx; nx--, exclude++) {
        no_storages |= IsEqualGUID(exclude, &IID_IStorage);
        no_streams |= IsEqualGUID(exclude, &IID_IStream);
    }
    while (hr == S_OK && IEnumSTATSTG_Next(e, 1, &st, NULL) == S_OK) {
        int skip = 0;
        for (SNB p = snb; p && *p && !skip; p++)
            skip = !name_cmp(*p, wlen(*p), st.pwcsName, wlen(st.pwcsName));
        if (!skip && st.type == STGTY_STREAM && !no_streams) {
            IStream *a, *b;
            if (SUCCEEDED(hr = IStorage_OpenStream(src, st.pwcsName, NULL, STGM_READ | STGM_SHARE_EXCLUSIVE, 0, &a))) {
                hr = IStorage_CreateStream(dst, st.pwcsName, STGM_CREATE | STGM_WRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &b);
                if (SUCCEEDED(hr)) {
                    ULARGE_INTEGER all;
                    all.QuadPart = ~0ull;
                    hr = IStream_CopyTo(a, b, all, NULL, NULL);
                    IStream_Release(b);
                }
                IStream_Release(a);
            }
        } else if (!skip && st.type == STGTY_STORAGE && !no_storages) {
            IStorage *a, *b;
            if (SUCCEEDED(hr = IStorage_OpenStorage(src, st.pwcsName, NULL, STGM_READ | STGM_SHARE_EXCLUSIVE, NULL, 0, &a))) {
                hr = IStorage_CreateStorage(dst, st.pwcsName, STGM_CREATE | STGM_WRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &b);
                if (SUCCEEDED(hr)) {
                    hr = copy_into(a, b, NULL, 0, NULL);
                    IStorage_Release(b);
                }
                IStorage_Release(a);
            }
        }
        CoTaskMemFree(st.pwcsName);
        if (SUCCEEDED(hr))
            hr = S_OK;
    }
    IEnumSTATSTG_Release(e);
    return hr;
}

static HRESULT STDMETHODCALLTYPE s_copyto(IStorage *t, DWORD nx, const IID *x, SNB snb, IStorage *dst)
{
    if (!dst)
        return STG_E_INVALIDPOINTER;
    return copy_into(t, dst, x, nx, snb);
}

static HRESULT STDMETHODCALLTYPE s_moveelementto(IStorage *t, LPCOLESTR name, IStorage *dst, LPCOLESTR newname, DWORD flags)
{
    struct stg *s = STG(t);
    struct node *k = name ? kid_find(s->n, name) : NULL;
    if (!k)
        return STG_E_FILENOTFOUND;
    if (!dst || !newname)
        return STG_E_INVALIDPOINTER;
    HRESULT hr;
    if (k->type == T_STREAM) {
        IStream *a, *b;
        if (FAILED(hr = IStorage_OpenStream(t, name, NULL, STGM_READ | STGM_SHARE_EXCLUSIVE, 0, &a)))
            return hr;
        hr = IStorage_CreateStream(dst, newname, STGM_CREATE | STGM_WRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &b);
        if (SUCCEEDED(hr)) {
            ULARGE_INTEGER all;
            all.QuadPart = ~0ull;
            hr = IStream_CopyTo(a, b, all, NULL, NULL);
            IStream_Release(b);
        }
        IStream_Release(a);
    } else {
        IStorage *a, *b;
        if (FAILED(hr = IStorage_OpenStorage(t, name, NULL, STGM_READ | STGM_SHARE_EXCLUSIVE, NULL, 0, &a)))
            return hr;
        hr = IStorage_CreateStorage(dst, newname, STGM_CREATE | STGM_WRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &b);
        if (SUCCEEDED(hr)) {
            hr = copy_into(a, b, NULL, 0, NULL);
            IStorage_Release(b);
        }
        IStorage_Release(a);
    }
    if (SUCCEEDED(hr) && flags == STGMOVE_MOVE)
        hr = IStorage_DestroyElement(t, name);
    return hr;
}

static HRESULT STDMETHODCALLTYPE s_commit(IStorage *t, DWORD flags)
{
    struct stg *s = STG(t);
    if (s->n != s->c->root || !s->c->dirty)
        return S_OK;
    if (!s->c->writable)
        return STG_E_ACCESSDENIED;
    return cf_flush(s->c);
}

static HRESULT STDMETHODCALLTYPE s_revert(IStorage *t)
{
    struct stg *s = STG(t);
    struct cf *c = s->c;
    if (s->n != c->root || !(c->mode & STGM_TRANSACTED) || !c->dirty)
        return S_OK;
    /* our choice: only a root without other objects open on it reverts */
    if (c->refs > 1)
        return S_OK;
    cf_unload(c);
    HRESULT hr = cf_load(c);
    if (SUCCEEDED(hr)) {
        s->n = c->root;
        c->dirty = 0;
    }
    return hr;
}

static HRESULT STDMETHODCALLTYPE s_enum(IStorage *t, DWORD r1, void *r2, DWORD r3, IEnumSTATSTG **out)
{
    struct stg *s = STG(t);
    if (!out)
        return STG_E_INVALIDPOINTER;
    struct enm *e = zalloc(sizeof *e);
    if (!e)
        return STG_E_INSUFFICIENTMEMORY;
    e->i.lpVtbl = (IEnumSTATSTGVtbl *)&enm_vt;
    e->refs = 1;
    e->c = s->c;
    e->dir = s->n;
    InterlockedIncrement(&s->c->refs);
    *out = &e->i;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE s_destroy(IStorage *t, LPCOLESTR name)
{
    struct stg *s = STG(t);
    if (!name)
        return STG_E_INVALIDPOINTER;
    if (!can_write(s->mode) || !s->c->writable)
        return STG_E_ACCESSDENIED;
    struct node *k = kid_find(s->n, name);
    if (!k)
        return STG_E_FILENOTFOUND;
    /* objects still open on it keep the node: it is only unlinked */
    kid_unlink(k);
    k->parent = NULL;
    s->c->dirty = 1;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE s_rename(IStorage *t, LPCOLESTR old, LPCOLESTR nw)
{
    struct stg *s = STG(t);
    if (!old || !nw)
        return STG_E_INVALIDPOINTER;
    if (!valid_name(nw))
        return STG_E_INVALIDNAME;
    if (!can_write(s->mode) || !s->c->writable)
        return STG_E_ACCESSDENIED;
    struct node *k = kid_find(s->n, old);
    if (!k)
        return STG_E_FILENOTFOUND;
    if (kid_find(s->n, nw))
        return STG_E_FILEALREADYEXISTS;
    k->nlen = wlen(nw);
    memset(k->name, 0, sizeof k->name);
    memcpy(k->name, nw, k->nlen * 2);
    s->c->dirty = 1;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE s_settimes(IStorage *t, LPCOLESTR name, const FILETIME *c, const FILETIME *a,
                                            const FILETIME *m)
{
    struct stg *s = STG(t);
    struct node *k = name ? kid_find(s->n, name) : s->n;
    if (!k)
        return STG_E_FILENOTFOUND;
    if (c)
        k->ctime = *c;
    if (m)
        k->mtime = *m;
    s->c->dirty = 1;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE s_setclass(IStorage *t, REFCLSID cls)
{
    struct stg *s = STG(t);
    if (!can_write(s->mode) || !s->c->writable)
        return STG_E_ACCESSDENIED;
    s->n->clsid = *cls;
    s->c->dirty = 1;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE s_setstate(IStorage *t, DWORD bits, DWORD mask)
{
    struct stg *s = STG(t);
    if (!can_write(s->mode) || !s->c->writable)
        return STG_E_ACCESSDENIED;
    s->n->state = (s->n->state & ~mask) | (bits & mask);
    s->c->dirty = 1;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE s_stat(IStorage *t, STATSTG *st, DWORD flag)
{
    struct stg *s = STG(t);
    if (!st)
        return STG_E_INVALIDPOINTER;
    fill_stat(s->n, st, flag, s->mode);
    if (s->n == s->c->root && !(flag & STATFLAG_NONAME) && s->c->path[0]) {
        /* the root's name is the file's */
        CoTaskMemFree(st->pwcsName);
        int n = MultiByteToWideChar(CP_ACP, 0, s->c->path, -1, NULL, 0);
        st->pwcsName = CoTaskMemAlloc(n * 2);
        if (st->pwcsName)
            MultiByteToWideChar(CP_ACP, 0, s->c->path, -1, st->pwcsName, n);
    }
    return S_OK;
}

static const IStorageVtbl stg_vt = {
    s_qi, s_addref, s_release, s_createstream, s_openstream, s_createstorage, s_openstorage, s_copyto,
    s_moveelementto, s_commit, s_revert, s_enum, s_destroy, s_rename, s_settimes, s_setclass, s_setstate, s_stat,
};

/* ---- IStream */

#define STM(t) ((struct stm *)(t))

static HRESULT STDMETHODCALLTYPE m_qi(IStream *t, REFIID r, void **o)
{
    if (!o)
        return E_POINTER;
    if (IsEqualGUID(r, &IID_IUnknown) || IsEqualGUID(r, &IID_IStream) || IsEqualGUID(r, &IID_ISequentialStream)) {
        *o = t;
        IStream_AddRef(t);
        return S_OK;
    }
    *o = NULL;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE m_addref(IStream *t) { return (ULONG)InterlockedIncrement(&STM(t)->refs); }
static ULONG STDMETHODCALLTYPE m_release(IStream *t)
{
    struct stm *s = STM(t);
    LONG r = InterlockedDecrement(&s->refs);
    if (!r) {
        cf_release(s->c);
        zfree(s);
    }
    return (ULONG)r;
}

static HRESULT STDMETHODCALLTYPE m_read(IStream *t, void *buf, ULONG n, ULONG *got)
{
    struct stm *s = STM(t);
    if (got)
        *got = 0;
    if (!buf && n)
        return STG_E_INVALIDPOINTER;
    if ((s->mode & 3) == STGM_WRITE)
        return STG_E_ACCESSDENIED;
    u32 left = s->pos < s->n->size ? s->n->size - s->pos : 0;
    if (n > left)
        n = left;
    if (n && !node_read(s->c, s->n, s->pos, buf, n))
        return STG_E_READFAULT;
    s->pos += n;
    if (got)
        *got = n;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE m_write(IStream *t, const void *buf, ULONG n, ULONG *put)
{
    struct stm *s = STM(t);
    if (put)
        *put = 0;
    if (!buf && n)
        return STG_E_INVALIDPOINTER;
    if (!can_write(s->mode) || !s->c->writable)
        return STG_E_ACCESSDENIED;
    if (!n)
        return S_OK;
    u32 end = s->pos + n;
    if (end < s->pos)
        return STG_E_MEDIUMFULL;
    if (!node_load(s->c, s->n, end))
        return STG_E_INSUFFICIENTMEMORY;
    if (s->pos > s->n->size)
        memset(s->n->data + s->n->size, 0, s->pos - s->n->size);
    memcpy(s->n->data + s->pos, buf, n);
    if (end > s->n->size)
        s->n->size = end;
    s->pos = end;
    s->c->dirty = 1;
    if (put)
        *put = n;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE m_seek(IStream *t, LARGE_INTEGER d, DWORD from, ULARGE_INTEGER *np)
{
    struct stm *s = STM(t);
    s64 base;
    switch (from) {
    case STREAM_SEEK_SET: base = 0; break;
    case STREAM_SEEK_CUR: base = s->pos; break;
    case STREAM_SEEK_END: base = s->n->size; break;
    default: return STG_E_INVALIDFUNCTION;
    }
    s64 p = base + d.QuadPart;
    if (p < 0)
        return STG_E_INVALIDFUNCTION;
    if (p > 0xFFFFFFFFll)
        p = 0xFFFFFFFFll;
    s->pos = (u32)p;
    if (np)
        np->QuadPart = s->pos;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE m_setsize(IStream *t, ULARGE_INTEGER sz)
{
    struct stm *s = STM(t);
    if (!can_write(s->mode) || !s->c->writable)
        return STG_E_ACCESSDENIED;
    if (sz.QuadPart > 0xFFFFFFFFull)
        return STG_E_MEDIUMFULL;
    u32 n = (u32)sz.QuadPart;
    if (n == s->n->size)
        return S_OK;
    if (!node_load(s->c, s->n, n))
        return STG_E_INSUFFICIENTMEMORY;
    if (n > s->n->size)
        memset(s->n->data + s->n->size, 0, n - s->n->size);
    s->n->size = n;
    s->c->dirty = 1;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE m_copyto(IStream *t, IStream *dst, ULARGE_INTEGER n, ULARGE_INTEGER *rd,
                                          ULARGE_INTEGER *wr)
{
    if (!dst)
        return STG_E_INVALIDPOINTER;
    u8 *b = zalloc(4096);
    if (!b)
        return STG_E_INSUFFICIENTMEMORY;
    u64 left = n.QuadPart, r = 0, w = 0;
    HRESULT hr = S_OK;
    while (left) {
        ULONG k = left > 4096 ? 4096 : (ULONG)left, got = 0, put = 0;
        if (FAILED(hr = IStream_Read(t, b, k, &got)) || !got)
            break;
        r += got;
        hr = IStream_Write(dst, b, got, &put);
        w += put;
        if (FAILED(hr))
            break;
        left -= got;
    }
    zfree(b);
    if (rd)
        rd->QuadPart = r;
    if (wr)
        wr->QuadPart = w;
    return FAILED(hr) ? hr : S_OK;
}

static HRESULT STDMETHODCALLTYPE m_commit(IStream *t, DWORD f) { return S_OK; }
static HRESULT STDMETHODCALLTYPE m_revert(IStream *t) { return S_OK; }
static HRESULT STDMETHODCALLTYPE m_lock(IStream *t, ULARGE_INTEGER o, ULARGE_INTEGER n, DWORD type)
{
    return STG_E_INVALIDFUNCTION;
}

static HRESULT STDMETHODCALLTYPE m_stat(IStream *t, STATSTG *st, DWORD flag)
{
    struct stm *s = STM(t);
    if (!st)
        return STG_E_INVALIDPOINTER;
    fill_stat(s->n, st, flag, s->mode);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE m_clone(IStream *t, IStream **out)
{
    struct stm *s = STM(t);
    if (!out)
        return STG_E_INVALIDPOINTER;
    HRESULT hr = stm_new(s->c, s->n, s->mode, out);
    if (SUCCEEDED(hr))
        STM(*out)->pos = s->pos;
    return hr;
}

static const IStreamVtbl stm_vt = {
    m_qi, m_addref, m_release, m_read, m_write, m_seek, m_setsize, m_copyto, m_commit, m_revert, m_lock, m_lock,
    m_stat, m_clone,
};

/* ---- IEnumSTATSTG */

#define ENM(t) ((struct enm *)(t))

static HRESULT STDMETHODCALLTYPE e_qi(IEnumSTATSTG *t, REFIID r, void **o)
{
    if (!o)
        return E_POINTER;
    if (IsEqualGUID(r, &IID_IUnknown) || IsEqualGUID(r, &IID_IEnumSTATSTG)) {
        *o = t;
        IEnumSTATSTG_AddRef(t);
        return S_OK;
    }
    *o = NULL;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE e_addref(IEnumSTATSTG *t) { return (ULONG)InterlockedIncrement(&ENM(t)->refs); }
static ULONG STDMETHODCALLTYPE e_release(IEnumSTATSTG *t)
{
    struct enm *e = ENM(t);
    LONG r = InterlockedDecrement(&e->refs);
    if (!r) {
        cf_release(e->c);
        zfree(e);
    }
    return (ULONG)r;
}

static struct node *nth_kid(struct node *dir, u32 i)
{
    struct node *k = dir->kids;
    while (k && i--)
        k = k->next;
    return k;
}

static HRESULT STDMETHODCALLTYPE e_next(IEnumSTATSTG *t, ULONG n, STATSTG *out, ULONG *got)
{
    struct enm *e = ENM(t);
    ULONG k = 0;
    if (!out)
        return STG_E_INVALIDPOINTER;
    while (k < n) {
        struct node *x = nth_kid(e->dir, e->at);
        if (!x)
            break;
        fill_stat(x, &out[k++], STATFLAG_DEFAULT, 0);
        e->at++;
    }
    if (got)
        *got = k;
    return k == n ? S_OK : S_FALSE;
}
static HRESULT STDMETHODCALLTYPE e_skip(IEnumSTATSTG *t, ULONG n)
{
    struct enm *e = ENM(t);
    while (n && nth_kid(e->dir, e->at)) {
        e->at++;
        n--;
    }
    return n ? S_FALSE : S_OK;
}
static HRESULT STDMETHODCALLTYPE e_reset(IEnumSTATSTG *t) { ENM(t)->at = 0; return S_OK; }
static HRESULT STDMETHODCALLTYPE e_clone(IEnumSTATSTG *t, IEnumSTATSTG **out)
{
    struct enm *e = ENM(t), *x = zalloc(sizeof *x);
    if (!out)
        return STG_E_INVALIDPOINTER;
    if (!x)
        return STG_E_INSUFFICIENTMEMORY;
    *x = *e;
    x->refs = 1;
    InterlockedIncrement(&e->c->refs);
    *out = &x->i;
    return S_OK;
}

static const IEnumSTATSTGVtbl enm_vt = { e_qi, e_addref, e_release, e_next, e_skip, e_reset, e_clone };

/* -------------------------------------------------------- entry points */

static int to_ansi(const WCHAR *w, char *a, u32 n)
{
    return w && WideCharToMultiByte(CP_ACP, 0, w, -1, a, (int)n, NULL, NULL) > 0;
}

static struct cf *cf_new(DWORD mode)
{
    struct cf *c = zalloc(sizeof *c);
    if (!c)
        return NULL;
    c->refs = 1;
    c->mode = mode;
    c->writable = can_write(mode);
    c->ssz = 512;
    c->file = INVALID_HANDLE_VALUE;
    return c;
}

static HRESULT empty_root(struct cf *c)
{
    c->root = zalloc(sizeof *c->root);
    if (!c->root)
        return STG_E_INSUFFICIENTMEMORY;
    static const WCHAR rn[] = { 'R', 'o', 'o', 't', ' ', 'E', 'n', 't', 'r', 'y', 0 };
    memcpy(c->root->name, rn, sizeof rn);
    c->root->nlen = 10;
    c->root->type = T_ROOT;
    c->root->loaded = 1;
    now(&c->root->mtime);
    c->dirty = 1;
    return S_OK;
}

/* the root object over c (whose one reference it takes over) */
static HRESULT root_object(struct cf *c, IStorage **out)
{
    HRESULT hr = stg_new(c, c->root, c->mode, out);
    InterlockedDecrement(&c->refs);       /* stg_new took one of its own */
    if (FAILED(hr))
        cf_release(c);
    return hr;
}

static HRESULT file_error(void)
{
    switch (GetLastError()) {
    case ERROR_FILE_NOT_FOUND: return STG_E_FILENOTFOUND;
    case ERROR_PATH_NOT_FOUND: return STG_E_PATHNOTFOUND;
    case ERROR_ACCESS_DENIED: return STG_E_ACCESSDENIED;
    case ERROR_SHARING_VIOLATION: return STG_E_SHAREVIOLATION;
    case ERROR_FILE_EXISTS: case ERROR_ALREADY_EXISTS: return STG_E_FILEALREADYEXISTS;
    case ERROR_TOO_MANY_OPEN_FILES: return STG_E_TOOMANYOPENFILES;
    default: return STG_E_UNKNOWN;
    }
}

EXPORT HRESULT WINAPI StgOpenStorage(const OLECHAR *name, IStorage *prio, DWORD mode, SNB x, DWORD r, IStorage **out)
{
    if (!out)
        return STG_E_INVALIDPOINTER;
    *out = NULL;
    struct cf *c = cf_new(mode);
    if (!c)
        return STG_E_INSUFFICIENTMEMORY;
    if (!to_ansi(name, c->path, sizeof c->path)) {
        zfree(c);
        return STG_E_INVALIDNAME;
    }
    c->file = CreateFileA(c->path, c->writable ? GENERIC_READ | GENERIC_WRITE : GENERIC_READ,
                          FILE_SHARE_READ | (c->writable ? 0 : FILE_SHARE_WRITE), NULL, OPEN_EXISTING, 0, NULL);
    if (c->file == INVALID_HANDLE_VALUE) {
        HRESULT hr = file_error();
        zfree(c);
        return hr;
    }
    HRESULT hr = cf_load(c);
    if (FAILED(hr)) {
        cf_release(c);
        return hr;
    }
    return root_object(c, out);
}

EXPORT HRESULT WINAPI StgCreateDocfile(const OLECHAR *name, DWORD mode, DWORD r, IStorage **out)
{
    if (!out)
        return STG_E_INVALIDPOINTER;
    *out = NULL;
    if (!can_write(mode))
        return STG_E_INVALIDFLAG;
    struct cf *c = cf_new(mode);
    if (!c)
        return STG_E_INSUFFICIENTMEMORY;
    if (name) {
        if (!to_ansi(name, c->path, sizeof c->path)) {
            zfree(c);
            return STG_E_INVALIDNAME;
        }
    } else {
        char dir[MAX_PATH];
        if (!GetTempPathA(sizeof dir, dir) || !GetTempFileNameA(dir, "STO", 0, c->path)) {
            zfree(c);
            return STG_E_UNKNOWN;
        }
        mode |= STGM_CREATE;
        c->delete_on_release = 1;
    }
    if (mode & STGM_DELETEONRELEASE)
        c->delete_on_release = 1;
    c->file = CreateFileA(c->path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, NULL,
                          (mode & STGM_CREATE) ? CREATE_ALWAYS : CREATE_NEW, 0, NULL);
    if (c->file == INVALID_HANDLE_VALUE) {
        HRESULT hr = file_error();
        zfree(c);
        return hr;
    }
    HRESULT hr = empty_root(c);
    if (SUCCEEDED(hr))
        hr = cf_flush(c);       /* a valid file from the start */
    if (FAILED(hr)) {
        cf_release(c);
        return hr;
    }
    return root_object(c, out);
}

EXPORT HRESULT WINAPI StgOpenStorageOnILockBytes(ILockBytes *lb, IStorage *prio, DWORD mode, SNB x, DWORD r,
                                                  IStorage **out)
{
    if (!out || !lb)
        return STG_E_INVALIDPOINTER;
    *out = NULL;
    struct cf *c = cf_new(mode);
    if (!c)
        return STG_E_INSUFFICIENTMEMORY;
    c->lb = lb;
    ILockBytes_AddRef(lb);
    HRESULT hr = cf_load(c);
    if (FAILED(hr)) {
        cf_release(c);
        return hr;
    }
    return root_object(c, out);
}

EXPORT HRESULT WINAPI StgCreateDocfileOnILockBytes(ILockBytes *lb, DWORD mode, DWORD r, IStorage **out)
{
    if (!out || !lb)
        return STG_E_INVALIDPOINTER;
    *out = NULL;
    if (!can_write(mode))
        return STG_E_INVALIDFLAG;
    struct cf *c = cf_new(mode);
    if (!c)
        return STG_E_INSUFFICIENTMEMORY;
    c->lb = lb;
    ILockBytes_AddRef(lb);
    HRESULT hr = empty_root(c);
    if (SUCCEEDED(hr))
        hr = cf_flush(c);
    if (FAILED(hr)) {
        cf_release(c);
        return hr;
    }
    return root_object(c, out);
}

EXPORT HRESULT WINAPI StgIsStorageFile(const OLECHAR *name)
{
    char path[MAX_PATH];
    if (!to_ansi(name, path, sizeof path))
        return STG_E_INVALIDNAME;
    HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return file_error();
    u8 b[8];
    DWORD got = 0;
    BOOL ok = ReadFile(h, b, 8, &got, NULL);
    CloseHandle(h);
    return ok && got == 8 && !memcmp(b, cf_sig, 8) ? S_OK : S_FALSE;
}

EXPORT HRESULT WINAPI StgIsStorageILockBytes(ILockBytes *lb)
{
    if (!lb)
        return STG_E_INVALIDPOINTER;
    u8 b[8];
    ULONG got = 0;
    ULARGE_INTEGER o;
    o.QuadPart = 0;
    if (FAILED(ILockBytes_ReadAt(lb, o, b, 8, &got)))
        return S_FALSE;
    return got == 8 && !memcmp(b, cf_sig, 8) ? S_OK : S_FALSE;
}

EXPORT HRESULT WINAPI ReadClassStg(IStorage *s, CLSID *cls)
{
    if (!s || !cls)
        return E_INVALIDARG;
    STATSTG st;
    HRESULT hr = IStorage_Stat(s, &st, STATFLAG_NONAME);
    if (SUCCEEDED(hr))
        *cls = st.clsid;
    return hr;
}

EXPORT HRESULT WINAPI WriteClassStg(IStorage *s, REFCLSID cls)
{
    if (!s || !cls)
        return E_INVALIDARG;
    return IStorage_SetClass(s, cls);
}

/* ---- the "\1CompObj" stream: the clipboard format and user type of a
 * storage's object (MS-OLEDS 2.3.8 CompObjStream) */
#define COMPOBJ_MARK 0x71B239F4u        /* the wide strings follow */
static const WCHAR compobj_name[] = { 1, 'C', 'o', 'm', 'p', 'O', 'b', 'j', 0 };

static HRESULT put(IStream *st, const void *p, ULONG n)
{
    ULONG did = 0;
    HRESULT hr = n ? IStream_Write(st, p, n, &did) : S_OK;
    return FAILED(hr) ? hr : did == n ? S_OK : STG_E_MEDIUMFULL;
}

static HRESULT get(IStream *st, void *p, ULONG n)
{
    ULONG did = 0;
    HRESULT hr = n ? IStream_Read(st, p, n, &did) : S_OK;
    return FAILED(hr) ? hr : did == n ? S_OK : STG_E_READFAULT;
}

/* a string with its length, the NUL counted (none: length 0); of size
 * wide ? 2 : 1 bytes a character */
static HRESULT put_str(IStream *st, const void *s, DWORD chars, int wide)
{
    HRESULT hr = put(st, &chars, 4);
    return FAILED(hr) ? hr : put(st, s, chars << wide);
}

/* a string out of the stream in task memory, always ended by a NUL */
static HRESULT get_str(IStream *st, void **out, DWORD n, int wide)
{
    *out = NULL;
    if (n > 0x10000)
        return STG_E_DOCFILECORRUPT;
    u8 *p = CoTaskMemAlloc((n + 1) << wide);
    if (!p)
        return E_OUTOFMEMORY;
    memset(p, 0, (n + 1) << wide);
    HRESULT hr = get(st, p, n << wide);
    if (FAILED(hr))
        CoTaskMemFree(p);
    else
        *out = p;
    return hr;
}

EXPORT HRESULT WINAPI WriteFmtUserTypeStg(IStorage *s, CLIPFORMAT cf, LPOLESTR type)
{
    if (!s)
        return E_INVALIDARG;
    STATSTG ss;
    HRESULT hr = IStorage_Stat(s, &ss, STATFLAG_NONAME);
    if (FAILED(hr))
        return hr;
    char fmt[256], prog[256], *utype = NULL;
    WCHAR wfmt[256];
    LPOLESTR wprog = NULL;
    /* a registered format goes by its name, a predefined one by its number */
    int nfmt = cf >= 0xC000 ? GetClipboardFormatNameA(cf, fmt, sizeof fmt) : 0;
    DWORD none = 0, std[2] = { 0xFFFFFFFFu, cf }, mark = COMPOBJ_MARK;
    if (cf >= 0xC000 && !nfmt)
        return DV_E_CLIPFORMAT;
    int ntype = type ? WideCharToMultiByte(CP_ACP, 0, type, -1, NULL, 0, NULL, NULL) : 0;
    if (ntype > 0) {
        utype = CoTaskMemAlloc((ULONG)ntype);
        if (!utype)
            return E_OUTOFMEMORY;
        WideCharToMultiByte(CP_ACP, 0, type, -1, utype, ntype, NULL, NULL);
    }
    if (FAILED(ProgIDFromCLSID(&ss.clsid, &wprog)))
        wprog = NULL;
    int nprog = wprog ? WideCharToMultiByte(CP_ACP, 0, wprog, -1, prog, sizeof prog, NULL, NULL) : 0;
    IStream *st = NULL;
    hr = IStorage_CreateStream(s, compobj_name, STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &st);
    if (SUCCEEDED(hr)) {
        static const DWORD head[3] = { 0xFFFE0001u, 0x00000A03u, 0xFFFFFFFFu };
        hr = put(st, head, sizeof head);
        if (SUCCEEDED(hr)) hr = put(st, &ss.clsid, sizeof ss.clsid);
        if (SUCCEEDED(hr)) hr = put_str(st, utype, (DWORD)ntype, 0);
        if (SUCCEEDED(hr)) hr = nfmt ? put_str(st, fmt, (DWORD)nfmt + 1, 0) : cf ? put(st, std, 8) : put(st, &none, 4);
        if (SUCCEEDED(hr)) hr = put_str(st, prog, (DWORD)nprog, 0);
        if (SUCCEEDED(hr)) hr = put(st, &mark, 4);
        if (SUCCEEDED(hr)) hr = put_str(st, type, ntype > 0 ? (DWORD)lstrlenW(type) + 1 : 0, 1);
        if (SUCCEEDED(hr)) {
            int n = nfmt ? MultiByteToWideChar(CP_ACP, 0, fmt, -1, wfmt, 256) : 0;
            hr = nfmt ? put_str(st, wfmt, (DWORD)n, 1) : cf ? put(st, std, 8) : put(st, &none, 4);
        }
        if (SUCCEEDED(hr)) hr = put_str(st, wprog, nprog ? (DWORD)lstrlenW(wprog) + 1 : 0, 1);
        IStream_Release(st);
    }
    CoTaskMemFree(utype);
    CoTaskMemFree(wprog);
    return hr;
}

EXPORT HRESULT WINAPI ReadFmtUserTypeStg(IStorage *s, CLIPFORMAT *cf, LPOLESTR *type)
{
    if (!s)
        return E_INVALIDARG;
    IStream *st = NULL;
    HRESULT hr = IStorage_OpenStream(s, compobj_name, NULL, STGM_READ | STGM_SHARE_EXCLUSIVE, 0, &st);
    if (FAILED(hr))
        return hr;
    u8 head[28];
    char *a = NULL, *fmt = NULL;
    WCHAR *w = NULL;
    DWORD n = 0, id = 0;
    CLIPFORMAT f = 0;
    hr = get(st, head, sizeof head);
    if (SUCCEEDED(hr)) hr = get(st, &n, 4);
    if (SUCCEEDED(hr)) hr = get_str(st, (void **)&a, n, 0);
    if (SUCCEEDED(hr)) hr = get(st, &n, 4);
    if (SUCCEEDED(hr) && n >= 0xFFFFFFFEu) {
        hr = get(st, &id, 4);
        f = (CLIPFORMAT)id;
    } else if (SUCCEEDED(hr) && n) {
        hr = get_str(st, (void **)&fmt, n, 0);
        if (SUCCEEDED(hr) && !(f = (CLIPFORMAT)RegisterClipboardFormatA(fmt)))
            hr = DV_E_CLIPFORMAT;
    }
    /* the wide name when the stream has one (older files end sooner) */
    if (SUCCEEDED(hr) && SUCCEEDED(get(st, &n, 4)) && n <= 0x10000) {
        char *prog = NULL;
        DWORD mark = 0;
        if (SUCCEEDED(get_str(st, (void **)&prog, n, 0)) && SUCCEEDED(get(st, &mark, 4)) && mark == COMPOBJ_MARK &&
            SUCCEEDED(get(st, &n, 4)) && n)
            get_str(st, (void **)&w, n, 1);
        CoTaskMemFree(prog);
    }
    IStream_Release(st);
    if (SUCCEEDED(hr) && !w && a) {
        int k = MultiByteToWideChar(CP_ACP, 0, a, -1, NULL, 0);
        w = CoTaskMemAlloc((ULONG)k * sizeof(WCHAR));
        if (w)
            MultiByteToWideChar(CP_ACP, 0, a, -1, w, k);
        else
            hr = E_OUTOFMEMORY;
    }
    CoTaskMemFree(a);
    CoTaskMemFree(fmt);
    if (SUCCEEDED(hr) && cf)
        *cf = f;
    if (SUCCEEDED(hr) && type)
        *type = w;
    else
        CoTaskMemFree(w);
    return hr;
}

EXPORT HRESULT WINAPI ReadClassStm(IStream *s, CLSID *cls)
{
    if (!s || !cls)
        return E_INVALIDARG;
    ULONG got = 0;
    HRESULT hr = IStream_Read(s, cls, sizeof *cls, &got);
    if (FAILED(hr))
        return hr;
    return got == sizeof *cls ? S_OK : STG_E_READFAULT;
}

EXPORT HRESULT WINAPI WriteClassStm(IStream *s, REFCLSID cls)
{
    if (!s || !cls)
        return E_INVALIDARG;
    return IStream_Write(s, cls, sizeof *cls, NULL);
}

EXPORT HRESULT WINAPI StgSetTimes(const OLECHAR *name, const FILETIME *c, const FILETIME *a, const FILETIME *m)
{
    char path[MAX_PATH];
    if (!to_ansi(name, path, sizeof path))
        return STG_E_INVALIDNAME;
    HANDLE h = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return file_error();
    BOOL ok = SetFileTime(h, c, a, m);
    CloseHandle(h);
    return ok ? S_OK : STG_E_ACCESSDENIED;
}

/* ------------------------------------------- a stream on global memory */

struct hgs {
    IStream i;
    LONG refs;
    HGLOBAL h;
    BOOL del;
    u32 size, pos;
    LONG *shared;               /* references to h, among the clones */
};

static const IStreamVtbl hgs_vt;
#define HGS(t) ((struct hgs *)(t))

static HRESULT STDMETHODCALLTYPE h_qi(IStream *t, REFIID r, void **o) { return m_qi(t, r, o); }
static ULONG STDMETHODCALLTYPE h_addref(IStream *t) { return (ULONG)InterlockedIncrement(&HGS(t)->refs); }
static ULONG STDMETHODCALLTYPE h_release(IStream *t)
{
    struct hgs *s = HGS(t);
    LONG r = InterlockedDecrement(&s->refs);
    if (!r) {
        if (!InterlockedDecrement(s->shared)) {
            if (s->del)
                GlobalFree(s->h);
            zfree(s->shared);
        }
        zfree(s);
    }
    return (ULONG)r;
}

/* the size lives in the block: GlobalSize can be larger (our choice: the
 * logical size is the stream's own, kept in each clone) */
static HRESULT STDMETHODCALLTYPE h_read(IStream *t, void *buf, ULONG n, ULONG *got)
{
    struct hgs *s = HGS(t);
    u32 sz = (u32)GlobalSize(s->h);
    if (s->size > sz)
        s->size = sz;
    u32 left = s->pos < s->size ? s->size - s->pos : 0;
    if (n > left)
        n = left;
    if (n) {
        u8 *p = GlobalLock(s->h);
        if (!p)
            return STG_E_READFAULT;
        memcpy(buf, p + s->pos, n);
        GlobalUnlock(s->h);
    }
    s->pos += n;
    if (got)
        *got = n;
    return S_OK;
}

static HRESULT h_grow(struct hgs *s, u32 n)
{
    if (n > GlobalSize(s->h)) {
        HGLOBAL x = GlobalReAlloc(s->h, n, GMEM_MOVEABLE);
        if (!x)
            return E_OUTOFMEMORY;
        s->h = x;
    }
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE h_write(IStream *t, const void *buf, ULONG n, ULONG *put)
{
    struct hgs *s = HGS(t);
    if (put)
        *put = 0;
    if (!n)
        return S_OK;
    if (!buf)
        return STG_E_INVALIDPOINTER;
    u32 end = s->pos + n;
    if (FAILED(h_grow(s, end)))
        return STG_E_MEDIUMFULL;
    u8 *p = GlobalLock(s->h);
    if (!p)
        return STG_E_WRITEFAULT;
    if (s->pos > s->size)
        memset(p + s->size, 0, s->pos - s->size);
    memcpy(p + s->pos, buf, n);
    GlobalUnlock(s->h);
    s->pos = end;
    if (end > s->size)
        s->size = end;
    if (put)
        *put = n;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE h_seek(IStream *t, LARGE_INTEGER d, DWORD from, ULARGE_INTEGER *np)
{
    struct hgs *s = HGS(t);
    s64 base = from == STREAM_SEEK_SET ? 0 : from == STREAM_SEEK_CUR ? (s64)s->pos : from == STREAM_SEEK_END ? (s64)s->size : -1;
    if (base < 0)
        return STG_E_INVALIDFUNCTION;
    s64 p = base + d.QuadPart;
    if (p < 0 || p > 0x7FFFFFFF)
        return STG_E_INVALIDFUNCTION;
    s->pos = (u32)p;
    if (np)
        np->QuadPart = s->pos;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE h_setsize(IStream *t, ULARGE_INTEGER sz)
{
    struct hgs *s = HGS(t);
    if (sz.QuadPart > 0x7FFFFFFF)
        return STG_E_MEDIUMFULL;
    if (FAILED(h_grow(s, (u32)sz.QuadPart)))
        return STG_E_MEDIUMFULL;
    s->size = (u32)sz.QuadPart;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE h_stat(IStream *t, STATSTG *st, DWORD flag)
{
    struct hgs *s = HGS(t);
    if (!st)
        return STG_E_INVALIDPOINTER;
    memset(st, 0, sizeof *st);
    st->type = STGTY_STREAM;
    st->cbSize.QuadPart = s->size;
    st->grfMode = STGM_READWRITE;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE h_clone(IStream *t, IStream **out)
{
    struct hgs *s = HGS(t), *x = zalloc(sizeof *x);
    if (!out)
        return STG_E_INVALIDPOINTER;
    if (!x)
        return E_OUTOFMEMORY;
    *x = *s;
    x->refs = 1;
    InterlockedIncrement(s->shared);
    *out = &x->i;
    return S_OK;
}

static const IStreamVtbl hgs_vt = {
    h_qi, h_addref, h_release, h_read, h_write, h_seek, h_setsize, m_copyto, m_commit, m_revert, m_lock, m_lock,
    h_stat, h_clone,
};

EXPORT HRESULT WINAPI CreateStreamOnHGlobal(HGLOBAL h, BOOL del, LPSTREAM *out)
{
    if (!out)
        return E_INVALIDARG;
    *out = NULL;
    struct hgs *s = zalloc(sizeof *s);
    LONG *sh = zalloc(sizeof *sh);
    if (!s || !sh) {
        zfree(s);
        zfree(sh);
        return E_OUTOFMEMORY;
    }
    if (!h) {
        h = GlobalAlloc(GMEM_MOVEABLE | GMEM_NODISCARD | GMEM_SHARE, 0);
        if (!h) {
            zfree(s);
            zfree(sh);
            return E_OUTOFMEMORY;
        }
        s->size = 0;
    } else {
        s->size = (u32)GlobalSize(h);
    }
    s->i.lpVtbl = (IStreamVtbl *)&hgs_vt;
    s->refs = 1;
    s->h = h;
    s->del = del;
    *sh = 1;
    s->shared = sh;
    *out = &s->i;
    return S_OK;
}

EXPORT HRESULT WINAPI GetHGlobalFromStream(LPSTREAM t, HGLOBAL *h)
{
    if (!t || !h)
        return E_INVALIDARG;
    if (t->lpVtbl != &hgs_vt) {
        *h = NULL;
        return E_INVALIDARG;
    }
    *h = HGS(t)->h;
    return S_OK;
}

/* ------------------------------------------- ILockBytes on an HGLOBAL
 * What MFC's COleDocument (and so WA.EXE) builds a compound file in
 * memory on: StgCreateDocfileOnILockBytes(CreateILockBytesOnHGlobal()). */

struct hlb {
    ILockBytes i;
    LONG refs;
    HGLOBAL h;
    BOOL del;
    u32 size;
};

static const ILockBytesVtbl hlb_vt;
#define HLB(t) ((struct hlb *)(t))

static HRESULT STDMETHODCALLTYPE l_qi(ILockBytes *t, REFIID r, void **o)
{
    if (!o)
        return E_POINTER;
    if (IsEqualIID(r, &IID_IUnknown) || IsEqualIID(r, &IID_ILockBytes)) {
        *o = t;
        InterlockedIncrement(&HLB(t)->refs);
        return S_OK;
    }
    *o = NULL;
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE l_addref(ILockBytes *t) { return (ULONG)InterlockedIncrement(&HLB(t)->refs); }

static ULONG STDMETHODCALLTYPE l_release(ILockBytes *t)
{
    struct hlb *l = HLB(t);
    LONG r = InterlockedDecrement(&l->refs);
    if (!r) {
        if (l->del)
            GlobalFree(l->h);
        zfree(l);
    }
    return (ULONG)r;
}

static HRESULT l_grow(struct hlb *l, u32 n)
{
    if (n > GlobalSize(l->h)) {
        HGLOBAL x = GlobalReAlloc(l->h, n, GMEM_MOVEABLE);
        if (!x)
            return E_OUTOFMEMORY;
        l->h = x;
    }
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE l_readat(ILockBytes *t, ULARGE_INTEGER at, void *buf, ULONG n, ULONG *got)
{
    struct hlb *l = HLB(t);
    if (got)
        *got = 0;
    if (!buf)
        return STG_E_INVALIDPOINTER;
    if (at.QuadPart >= l->size)
        return S_OK;
    u32 o = (u32)at.QuadPart;
    if (n > l->size - o)
        n = l->size - o;
    u8 *p = GlobalLock(l->h);
    if (!p)
        return STG_E_READFAULT;
    memcpy(buf, p + o, n);
    GlobalUnlock(l->h);
    if (got)
        *got = n;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE l_writeat(ILockBytes *t, ULARGE_INTEGER at, const void *buf, ULONG n, ULONG *put)
{
    struct hlb *l = HLB(t);
    if (put)
        *put = 0;
    if (!buf)
        return STG_E_INVALIDPOINTER;
    if (at.QuadPart + n > 0x7FFFFFFF)
        return STG_E_MEDIUMFULL;
    u32 o = (u32)at.QuadPart, end = o + n;
    if (FAILED(l_grow(l, end)))
        return STG_E_MEDIUMFULL;
    u8 *p = GlobalLock(l->h);
    if (!p)
        return STG_E_WRITEFAULT;
    if (o > l->size)
        memset(p + l->size, 0, o - l->size);
    memcpy(p + o, buf, n);
    GlobalUnlock(l->h);
    if (end > l->size)
        l->size = end;
    if (put)
        *put = n;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE l_flush(ILockBytes *t) { return S_OK; }

static HRESULT STDMETHODCALLTYPE l_setsize(ILockBytes *t, ULARGE_INTEGER sz)
{
    struct hlb *l = HLB(t);
    if (sz.QuadPart > 0x7FFFFFFF || FAILED(l_grow(l, (u32)sz.QuadPart)))
        return STG_E_MEDIUMFULL;
    l->size = (u32)sz.QuadPart;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE l_lock(ILockBytes *t, ULARGE_INTEGER o, ULARGE_INTEGER n, DWORD type)
{
    return STG_E_INVALIDFUNCTION;       /* as Windows: no region locks in memory */
}

static HRESULT STDMETHODCALLTYPE l_stat(ILockBytes *t, STATSTG *st, DWORD flag)
{
    if (!st)
        return STG_E_INVALIDPOINTER;
    memset(st, 0, sizeof *st);
    st->type = STGTY_LOCKBYTES;
    st->cbSize.QuadPart = HLB(t)->size;
    st->grfMode = STGM_READWRITE;
    return S_OK;
}

static const ILockBytesVtbl hlb_vt = {
    l_qi, l_addref, l_release, l_readat, l_writeat, l_flush, l_setsize, l_lock, l_lock, l_stat,
};

EXPORT HRESULT WINAPI CreateILockBytesOnHGlobal(HGLOBAL h, BOOL del, ILockBytes **out)
{
    if (!out)
        return E_INVALIDARG;
    *out = NULL;
    struct hlb *l = zalloc(sizeof *l);
    if (!l)
        return E_OUTOFMEMORY;
    if (!h && !(h = GlobalAlloc(GMEM_MOVEABLE | GMEM_NODISCARD | GMEM_SHARE, 0))) {
        zfree(l);
        return E_OUTOFMEMORY;
    }
    l->i.lpVtbl = (ILockBytesVtbl *)&hlb_vt;
    l->refs = 1;
    l->h = h;
    l->del = del;
    l->size = (u32)GlobalSize(h);
    *out = &l->i;
    return S_OK;
}

EXPORT HRESULT WINAPI GetHGlobalFromILockBytes(ILockBytes *t, HGLOBAL *h)
{
    if (!t || !h)
        return E_INVALIDARG;
    if (t->lpVtbl != &hlb_vt) {
        *h = NULL;
        return E_INVALIDARG;
    }
    *h = HLB(t)->h;
    return S_OK;
}

/* ------------------------------------- handing an interface to a thread
 * There is one apartment per process here (com.c), so marshalling an
 * interface for another thread only passes the pointer: the stream holds
 * it with a reference of its own. */

EXPORT HRESULT WINAPI CoMarshalInterThreadInterfaceInStream(REFIID riid, LPUNKNOWN unk, LPSTREAM *out)
{
    if (!out || !unk)
        return E_INVALIDARG;
    *out = NULL;
    IUnknown *p;
    HRESULT hr = IUnknown_QueryInterface(unk, riid, (void **)&p);
    if (FAILED(hr))
        return hr;
    IStream *s;
    if (FAILED(hr = CreateStreamOnHGlobal(NULL, TRUE, &s))) {
        IUnknown_Release(p);
        return hr;
    }
    hr = IStream_Write(s, &p, sizeof p, NULL);
    if (FAILED(hr)) {
        IUnknown_Release(p);
        IStream_Release(s);
        return hr;
    }
    LARGE_INTEGER z;
    z.QuadPart = 0;
    IStream_Seek(s, z, STREAM_SEEK_SET, NULL);
    *out = s;
    return S_OK;
}

EXPORT HRESULT WINAPI CoGetInterfaceAndReleaseStream(LPSTREAM s, REFIID riid, LPVOID *out)
{
    if (!s || !out)
        return E_INVALIDARG;
    *out = NULL;
    IUnknown *p = NULL;
    ULONG got = 0;
    HRESULT hr = IStream_Read(s, &p, sizeof p, &got);
    IStream_Release(s);
    if (FAILED(hr) || got != sizeof p || !p)
        return FAILED(hr) ? hr : E_INVALIDARG;
    hr = IUnknown_QueryInterface(p, riid, out);
    IUnknown_Release(p);
    return hr;
}

EXPORT HRESULT WINAPI CoMarshalInterface(LPSTREAM s, REFIID riid, LPUNKNOWN unk, DWORD ctx, LPVOID r, DWORD flags)
{
    if (!s || !unk)
        return E_INVALIDARG;
    IUnknown *p;
    HRESULT hr = IUnknown_QueryInterface(unk, riid, (void **)&p);
    if (FAILED(hr))
        return hr;
    hr = IStream_Write(s, &p, sizeof p, NULL);
    if (FAILED(hr))
        IUnknown_Release(p);
    return hr;
}

EXPORT HRESULT WINAPI CoUnmarshalInterface(LPSTREAM s, REFIID riid, LPVOID *out)
{
    if (!s || !out)
        return E_INVALIDARG;
    *out = NULL;
    IUnknown *p = NULL;
    ULONG got = 0;
    HRESULT hr = IStream_Read(s, &p, sizeof p, &got);
    if (FAILED(hr) || got != sizeof p || !p)
        return FAILED(hr) ? hr : STG_E_READFAULT;
    hr = IUnknown_QueryInterface(p, riid, out);
    IUnknown_Release(p);
    return hr;
}

EXPORT HRESULT WINAPI CoReleaseMarshalData(LPSTREAM s)
{
    IUnknown *p = NULL;
    ULONG got = 0;
    HRESULT hr = IStream_Read(s, &p, sizeof p, &got);
    if (SUCCEEDED(hr) && got == sizeof p && p)
        IUnknown_Release(p);
    return hr;
}
