/* SPDX-License-Identifier: GPL-2.0-or-later
 * Windows 95/98 registry files (CREG: SYSTEM.DAT, USER.DAT) to and from
 * the registry tree of reg.c.
 *
 * The format is that of a data file (docs/CLEANROOM.md, "Formats of data
 * files"). Public descriptions: "The Windows 95 Registry File Format" by
 * B.D. (WinReg.txt) and the Windows 95 registry loader of Wine
 * (misc/registry.c in the Wine releases of 1998-2002, LGPL). Our reader
 * and writer were checked by loading a real SYSTEM.DAT and writing it
 * back unchanged; no such file is in the repository.
 *
 * Layout:
 *   0x00  "CREG", version 0x00010000, offset of the first RGDB block,
 *         checksum, number of RGDB blocks (word), flags (word)
 *   0x20  "RGKN", size, offset of the root entry (from "RGKN"), ...,
 *         then 28-byte key entries: type, name hash, next free, parent,
 *         first child, next sibling (offsets from "RGKN" or -1), key
 *         number (word: number in its block, block number). The root
 *         entry has no record (key number FFFF:FFFF).
 *   ...   RGDB blocks: "RGDB", size, unused bytes, flags (8), block
 *         number, ..., then records: record size, key number (2 words),
 *         bytes used, name length (word), number of values (word), 0,
 *         name; each value: type, 0, name length (word), data length
 *         (word), name, data.
 * Strings are stored without their terminating zero. */
#include "init.h"
#include "creg.h"

static uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t rd16(const uint8_t *p) { return (uint32_t)(p[0] | p[1] << 8); }
static void wr32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static void wr16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static INIT int tag(const uint8_t *p, const char *t) { return p[0] == t[0] && p[1] == t[1] && p[2] == t[2] && p[3] == t[3]; }

#define NONE 0xFFFFFFFFu
#define DKE 0x1Cu
#define NAME_MAX_ 255u

/* ------------------------------------------------------------ reading */

struct blk { uint32_t off, size, nids; uint32_t *ids; };

static INIT int load_values(struct rkey *k, const uint8_t *d, const uint8_t *end)
{
    uint32_t nl = rd16(d + 12), nv = rd16(d + 14);
    const uint8_t *v = d + 0x14 + nl;
    char name[NAME_MAX_ + 1];
    for (uint32_t i = 0; i < nv; i++) {
        if (v + 12 > end)
            return CREG_BAD;
        uint32_t vn = rd16(v + 8), dl = rd16(v + 10);
        if (vn > NAME_MAX_ || v + 12 + vn + dl > end)
            return CREG_BAD;
        cfg_memcpy(name, v + 12, vn);
        name[vn] = 0;
        if (reg_set(k, name, rd32(v), v + 12 + vn, dl))
            return CREG_MEMORY;
        v += 12 + vn + dl;
    }
    return 0;
}

INIT int creg_load(struct rkey *top, const uint8_t *img, uint32_t len)
{
    if (!top || len < 0x40 || !tag(img, "CREG") || !tag(img + 0x20, "RGKN"))
        return CREG_BAD;
    const uint8_t *kn = img + 0x20;
    uint32_t kn_size = rd32(kn + 4), root = rd32(kn + 8);
    uint32_t rgdb = rd32(img + 8), nblocks = rd16(img + 0x10);
    if (kn_size > len - 0x20 || root > kn_size || kn_size - root < DKE)
        return CREG_BAD;

    /* the RGDB blocks, and in each where every key number's record is */
    struct blk *b = cfg_alloc((nblocks ? nblocks : 1) * sizeof *b);
    if (!b)
        return CREG_MEMORY;
    int err = 0;
    uint32_t nb = 0;
    for (uint32_t o = rgdb; nb < nblocks && o <= len - 0x20 && o >= rgdb; nb++) {
        uint32_t sz = rd32(img + o + 4), maxid = 0;
        b[nb].ids = 0;
        b[nb].nids = 0;
        if (!tag(img + o, "RGDB") || sz < 0x20 || sz > len - o) {
            err = CREG_BAD;
            break;
        }
        b[nb].off = o;
        b[nb].size = sz;
        for (int pass = 0; pass < 2; pass++) {
            for (uint32_t r = o + 0x20; r + 0x14 <= o + sz;) {
                uint32_t rs = rd32(img + r), id = rd16(img + r + 4);
                if (id != 0xFFFF) {
                    if (!pass && id + 1 > maxid)
                        maxid = id + 1;
                    if (pass && rd16(img + r + 12) <= o + sz - r - 0x14)
                        b[nb].ids[id] = r;
                }
                if (rs < 0x14)
                    break;
                r += rs;
            }
            if (!pass && maxid) {
                if (!(b[nb].ids = cfg_alloc(maxid * 4))) {
                    err = CREG_MEMORY;
                    break;
                }
                for (uint32_t i = 0; i < maxid; i++)
                    b[nb].ids[i] = 0;
                b[nb].nids = maxid;
            }
            if (!maxid)
                break;
        }
        if (err)
            break;
        o += sz;
    }
    if (err)
        nb++;                       /* free what the failed block took */

    /* depth first over the key entries, without recursion */
    uint32_t o = root, seen = 0, limit = kn_size / DKE + 1;
    struct rkey *cur = top;
    while (!err) {
        if (++seen > limit) {       /* a loop in the links */
            err = CREG_BAD;
            break;
        }
        const uint8_t *e = kn + o;
        uint32_t id = rd16(e + 0x18), bn = rd16(e + 0x1A);
        const uint8_t *d = bn < nb && id < b[bn].nids && b[bn].ids[id] ? img + b[bn].ids[id] : 0;
        const uint8_t *end = d ? img + b[bn].off + b[bn].size : 0;
        if (o != root) {
            uint32_t nl = d ? rd16(d + 12) : 0;
            char name[NAME_MAX_ + 1];
            if (!d || !nl || nl > NAME_MAX_) {
                err = CREG_BAD;
                break;
            }
            cfg_memcpy(name, d + 0x14, nl);
            name[nl] = 0;
            for (uint32_t i = 0; i < nl; i++)
                if (name[i] == '\\')
                    name[i] = '/';  /* a separator for reg.c */
            struct rkey *k = reg_open(cur, name, 1);
            if (!k) {
                err = CREG_MEMORY;
                break;
            }
            cur = k;
        }
        if (d && (err = load_values(cur, d, end)))
            break;
        /* next: first child, else next sibling, else up until a sibling */
        uint32_t nx = rd32(e + 0x10);
        if (nx != NONE && nx <= kn_size - DKE) {
            o = nx;
            continue;
        }
        if (o == root)
            break;
        for (;;) {
            nx = rd32(kn + o + 0x14);
            cur = cur->parent;
            if (nx != NONE && nx <= kn_size - DKE) {
                o = nx;
                break;
            }
            uint32_t p = rd32(kn + o + 0x0C);
            if (p == NONE || p > kn_size - DKE || p == root || cur == top) {
                o = root;
                break;
            }
            o = p;
        }
        if (o == root)
            break;
    }
    for (uint32_t i = 0; i < nb; i++)
        cfg_free(b[i].ids);
    cfg_free(b);
    return err;
}

/* ------------------------------------------------------------ writing */

#define BLK_MAX 0x8000u             /* bytes per RGDB block, as 9x */

static int is_str(uint32_t t) { return t == REG_SZ || t == REG_EXPAND_SZ; }

static uint32_t data_len(const struct rval *v)
{
    return is_str(v->type) && v->len && !v->data[v->len - 1] ? v->len - 1 : v->len;
}

static uint32_t rec_size(const struct rkey *k)
{
    uint32_t n = 0x14 + cfg_strlen(k->name);
    for (const struct rval *v = k->vals; v; v = v->next)
        n += 12 + cfg_strlen(v->name) + data_len(v);
    return n;
}

struct wr {
    uint8_t *buf;                   /* 0 while measuring */
    uint32_t n;                     /* key entries so far */
    uint32_t nblocks, bo, bfill, id, size, rgdb;
};

static uint32_t name_hash(const char *s)
{
    uint32_t h = 0;
    for (; *s; s++)
        h += (uint32_t)(*s >= 'a' && *s <= 'z' ? *s - 32 : *s);
    return h;
}

static void blk_close(struct wr *w)
{
    if (!w->nblocks)
        return;
    if (w->buf) {
        uint8_t *b = w->buf + w->bo;
        wr32(b + 4, w->bfill);
        wr16(b + 0x0C, 8);
        wr16(b + 0x0E, w->nblocks - 1);
        wr16(b + 0x14, w->id);
        wr16(b + 0x16, w->id);
    }
    w->bo += w->bfill;
}

/* the entry of k (number idx, parent entry pidx) and its subtree;
 * returns the number of entries written */
static uint32_t emit(struct wr *w, const struct rkey *k, uint32_t idx, uint32_t pidx, int is_root)
{
    uint8_t *e = w->buf ? w->buf + 0x20 + 0x20 + idx * DKE : 0;
    w->n++;
    if (e) {
        wr32(e + 4, name_hash(k->name));
        wr32(e + 8, NONE);
        wr32(e + 0x0C, pidx == NONE ? NONE : 0x20 + pidx * DKE);
        wr32(e + 0x10, NONE);
        wr32(e + 0x14, NONE);
        wr16(e + 0x18, 0xFFFF);
        wr16(e + 0x1A, 0xFFFF);
    }
    if (!is_root) {
        uint32_t rs = rec_size(k);
        if (!w->nblocks || (w->bfill + rs > BLK_MAX && w->bfill > 0x20)) {
            blk_close(w);
            w->nblocks++;
            w->id = 0;
            w->bfill = 0x20;
            if (w->buf) {
                uint8_t *b = w->buf + w->bo;
                b[0] = 'R'; b[1] = 'G'; b[2] = 'D'; b[3] = 'B';
            }
        }
        if (w->buf) {
            uint8_t *r = w->buf + w->bo + w->bfill, *p;
            uint32_t nl = cfg_strlen(k->name), nv = 0;
            wr16(e + 0x18, w->id);
            wr16(e + 0x1A, w->nblocks - 1);
            wr32(r, rs);
            wr16(r + 4, w->id);
            wr16(r + 6, w->nblocks - 1);
            wr32(r + 8, rs);
            wr16(r + 12, nl);
            cfg_memcpy(r + 0x14, k->name, nl);
            p = r + 0x14 + nl;
            for (const struct rval *v = k->vals; v; v = v->next, nv++) {
                uint32_t vn = cfg_strlen(v->name), dl = data_len(v);
                wr32(p, v->type);
                wr16(p + 8, vn);
                wr16(p + 10, dl);
                cfg_memcpy(p + 12, v->name, vn);
                cfg_memcpy(p + 12 + vn, v->data, dl);
                p += 12 + vn + dl;
            }
            wr16(r + 14, nv);
        }
        w->bfill += rs;
        w->id++;
    }
    uint32_t total = 1, prev = NONE;
    for (const struct rkey *c = k->child; c; c = c->next) {
        uint32_t ci = idx + total;
        if (w->buf)
            wr32(w->buf + 0x40 + (prev == NONE ? idx * DKE + 0x10 : prev * DKE + 0x14), 0x20 + ci * DKE);
        total += emit(w, c, ci, idx, 0);
        prev = ci;
    }
    return total;
}

uint32_t creg_save(const struct rkey *top, uint8_t *buf, uint32_t cap)
{
    struct wr w = { 0, 0, 0, 0, 0, 0, 0, 0 };
    if (!top)
        return 0;
    emit(&w, top, 0, NONE, 1);      /* measure */
    uint32_t kn_size = 0x20 + w.n * DKE, rgdb = 0x20 + kn_size;
    blk_close(&w);
    uint32_t size = rgdb + w.bo;
    if (!buf || cap < size || w.nblocks > 0xFFFF)
        return w.nblocks > 0xFFFF ? 0 : size;
    for (uint32_t i = 0; i < size; i++)
        buf[i] = 0;
    cfg_memcpy(buf, "CREG", 4);
    wr32(buf + 4, 0x00010000u);
    wr32(buf + 8, rgdb);
    wr16(buf + 0x10, w.nblocks);
    cfg_memcpy(buf + 0x20, "RGKN", 4);
    wr32(buf + 0x24, kn_size);
    wr32(buf + 0x28, 0x20);
    wr32(buf + 0x2C, NONE);
    struct wr w2 = { buf, 0, 0, rgdb, 0, 0, 0, rgdb };
    emit(&w2, top, 0, NONE, 1);
    blk_close(&w2);
    return size;
}
