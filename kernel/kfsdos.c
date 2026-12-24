/* SPDX-License-Identifier: GPL-2.0-or-later
 * DOS's files on the kernel's drives: the redirector calls (INT 2Fh
 * AH=11h, docs/cleanroom/disk.md) for the FAT drives and for those of file
 * system drivers (ifsmgr.c). */
#include "kernel.h"
#include "kfs.h"
#include "kfsint.h"
#include "ifs.h"
#include "ios.h"

static void get_name(u32 lin, char *buf, u32 size)
{
    u32 i = 0;
    for (; i < size - 1; i++)
        if (!(buf[i] = (char)peek8(V(lin + i))))
            break;
    buf[i] = 0;
}

static int ours_path(u32 lin)
{
    u8 d = peek8(V(lin));
    return peek8(V(lin + 1)) == ':' && d >= 'A' && d <= 'Z' && kfs_vol(d - 'A');
}

static struct fnode *sft_node(u32 sft)
{
    if (!(peek16(V(sft + 5)) & 0x8000) || peek16(V(sft + 9)) != SFT_MAGIC)
        return NULL;
    u32 i = peek16(V(sft + 7));
    if (!i || i > MAX_NODES || !nodes[i - 1].used)
        return NULL;
    return &nodes[i - 1];
}

static void sft_fill(u32 sft, struct fnode *f, const u8 *name, u32 mode)
{
    struct vol *v = &vols[f->vol];
    poke8(V(sft + 4), f->attr);
    poke16(V(sft + 5), (u16)(0x8040 | v->drive));
    poke16(V(sft + 7), (u16)(f - nodes + 1));
    poke16(V(sft + 9), SFT_MAGIC);
    poke16(V(sft + 0x0B), (u16)f->first);
    poke16(V(sft + 0x0D), f->time);
    poke16(V(sft + 0x0F), f->date);
    poke32(V(sft + 0x11), f->size);
    poke32(V(sft + 0x15), 0);
    poke32(V(sft + 0x1B), f->pos.sec);
    poke16(V(sft + 0x19), (u16)mode);  /* the cluster read last, which nobody asks for: how it was opened */
    poke8(V(sft + 0x1F), (u8)(f->pos.off / 32));
    for (u32 i = 0; i < 11; i++)
        poke8(V(sft + 0x20 + i), name[i]);
}

/* the 8.3 name of a full path's last part, for the SFT */
static void last_name(const char *full, u8 *name)
{
    struct path p;
    memset(name, ' ', 11);
    if (!fat_parse(full[2] ? full + 3 : "", &p, 0) && p.n)
        memcpy(name, p.c[p.n - 1], 11);
}

static void put_dirent(u32 lin, const struct dirent *e)
{
    const u8 *s = (const u8 *)e;
    for (u32 i = 0; i < 32; i++)
        poke8(V(lin + i), s[i]);
}

/* find: the SDB keeps drive | 80h, the pattern, the attributes, the next
 * entry, the directory's cluster and our mark */
static int find_next(u32 sdb, u32 out)
{
    u32 d = peek8(V(sdb)) & 0x1F;
    struct vol *v = kfs_vol(d);
    if (!v || v->none || peek16(V(sdb + 19)) != SDB_MAGIC)
        return E_NOMORE;
    u8 pat[11];
    for (u32 i = 0; i < 11; i++)
        pat[i] = peek8(V(sdb + 1 + i));
    u8 attr = peek8(V(sdb + 12));
    u32 idx = peek16(V(sdb + 13)), dir = peek32(V(sdb + 15));
    if (idx == 0xFFFF)
        return E_NOMORE;
    struct dirent e;
    struct dpos pos;
    int k = fat_dir_next(v, dir, &idx, pat, attr, &e, &pos);
    if (k) {
        poke16(V(sdb + 13), 0xFFFF);
        return E_NOMORE;
    }
    struct fnode *f = node_find((u32)(v - vols), &pos);
    if (f) {
        e.size = f->size;
        e.date = f->date;
        e.time = f->time;
    }
    poke16(V(sdb + 13), idx > 0xFFFE ? 0xFFFF : (u16)idx);
    put_dirent(out, &e);
    return 0;
}

static void probe_dnext(u32 sdb)
{
    u8 pat[11];
    if (peek16(V(sdb + 19)) != SDB_MAGIC)
        return;
    for (u32 i = 0; i < 11; i++)
        pat[i] = peek8(V(sdb + 1 + i));
    probe_next(kfs_vol(peek8(V(sdb)) & 0x1F), peek32(V(sdb + 15)), peek16(V(sdb + 13)), pat, peek8(V(sdb + 12)));
}

static int find_first(const char *full, u8 attr, u32 sdb, u32 out)
{
    struct target t;
    int k = resolve(full, &t, 1);
    if (k)
        return k == E_NAME ? E_NOMORE : k;
    u8 all[11];
    memset(all, '?', 11);
    const u8 *pat = t.name ? t.name : all;
    if (attr == A_VOL) {
        if (subst_dir(((u8)full[0] | 0x20) - 'a'))
            return E_NOMORE;        /* as on Windows 98 */
        t.dir = 0;                  /* the label is in the root */
    }
    poke8(V(sdb), (u8)(0x80 | t.v->drive));
    for (u32 i = 0; i < 11; i++)
        poke8(V(sdb + 1 + i), pat[i]);
    poke8(V(sdb + 12), attr);
    poke16(V(sdb + 13), 0);
    poke32(V(sdb + 15), t.dir);
    poke16(V(sdb + 19), SDB_MAGIC);
    return find_next(sdb, out);
}

/* the INT frame of the INT 2Fh hook: CF into its flags, then IRET */
static void ret_cf(struct regs *r, int err)
{
    u32 st = LIN(r->ss, r->esp);
    u16 f = peek16(V(st + 4));
    if (err) {
        f |= 1;
        /* no room, on the disk or in a directory: "access denied" to a
         * DOS program */
        if (err == E_FULL || err == E_DIRFULL || err == 0x70)
            err = E_ACC;
        r->eax = (r->eax & 0xFFFF0000u) | (u16)err;
    } else
        f &= (u16)~1;
    poke16(V(st + 4), f);
    v86_iret(r);
}

/* ------------------------------ DOS: the redirector for an FSD's drives */

#define SFT_IFS 0x4649              /* "IF" at SFT+09h: the ifs handle - IFS_HANDLE0 + 1 at +07h */
#define SDB_IFS 0x4649              /* at SDB+13h; +0Dh the search slot, +0Fh its number */

static int ifs_path(u32 lin)
{
    u8 d = peek8(V(lin));
    return peek8(V(lin + 1)) == ':' && d >= 'A' && d <= 'Z' && ifs_drive(d - 'A');
}

static u32 sft_ifs(u32 sft)
{
    if (!(peek16(V(sft + 5)) & 0x8000) || peek16(V(sft + 9)) != SFT_IFS)
        return 0;
    return IFS_HANDLE0 + peek16(V(sft + 7)) - 1;
}

/* DOS searches: the FSD's searches, a few at a time (DOS never says it
 * is done with one): the oldest gives way, and a program's end with it */
#define IFS_DFIND 8
static struct { u32 h, seq, used; struct vm *vm; u16 psp; } dfind[IFS_DFIND];
static u32 dfind_seq;

static void dfind_end(struct vm *v, int all, u16 psp)
{
    for (u32 k = 0; k < IFS_DFIND; k++)
        if (dfind[k].h && dfind[k].vm == v && (all || dfind[k].psp == psp)) {
            ifs_close(dfind[k].h);
            dfind[k].h = 0;
        }
}

/* a DOS program ended: its FSD searches go (its files DOS closes itself) */
void kfs_prog_end(u16 psp) { dfind_end(vm_cur, 0, psp); }

/* a DOS VM ended: what it had open on FSD drives goes, its searches, the
 * files of its SFT and what KERNEL32 or a DOS extender opened there */
void kfs_vm_gone(struct vm *v)
{
    dfind_end(v, 1, 0);
    lfn_vm_gone(v);
    ifs_release(-1, (u32)(v - vms) + 1);
}

static int fcb_match(const u8 *pat, const u8 *name)
{
    for (u32 i = 0; i < 11; i++)
        if (pat[i] != '?' && pat[i] != name[i])
            return 0;
    return 1;
}

static int dos_attr_ok(u8 want, u32 have)
{
    if (want == A_VOL)
        return (have & A_VOL) != 0;
    if (have & A_VOL)
        return 0;
    return !(have & (A_HID | A_SYS | A_DIR) & ~want);
}

static int ifs_dnext(u32 sdb, u32 out, struct ifs_found *f, int first)
{
    u32 slot = peek16(V(sdb + 13)), seq = peek32(V(sdb + 15));
    if (slot >= IFS_DFIND || dfind[slot].seq != seq || !dfind[slot].h)
        return E_NOMORE;
    u8 pat[11], want = peek8(V(sdb + 12));
    for (u32 i = 0; i < 11; i++)
        pat[i] = peek8(V(sdb + 1 + i));
    for (int n = 0;; n++) {
        if ((n || !first) && ifs_find_next(dfind[slot].h, f)) {
            ifs_close(dfind[slot].h);
            dfind[slot].h = 0;
            return E_NOMORE;
        }
        if (fcb_match(pat, f->name83) && dos_attr_ok(want, f->attr))
            break;
    }
    struct dirent e;
    memset(&e, 0, sizeof e);
    memcpy(e.name, f->name83, 11);
    e.attr = (u8)f->attr;
    e.time = (u16)f->datetime;
    e.date = (u16)(f->datetime >> 16);
    e.size = f->size;
    put_dirent(out, &e);
    return 0;
}

static int ifs_dfirst(const char *full, u8 attr, u32 sdb, u32 out)
{
    char dir[132];
    u32 n = (u32)strlen(full), cut = 3;
    for (u32 i = 0; i < n; i++)
        if (full[i] == '\\')
            cut = i + 1;
    if (n >= sizeof dir - 2 || cut < 3)
        return E_PNF;
    memcpy(dir, full, cut);
    dir[cut] = '*';
    dir[cut + 1] = 0;
    u8 pat[11];
    struct path p;
    if (fat_parse(full[cut] ? full + cut : "????????.???", &p, 1) || p.n != 1)
        return E_PNF;
    memcpy(pat, p.c[0], 11);
    u32 k = 0;
    for (u32 i = 1; i < IFS_DFIND; i++)
        if (!dfind[i].h || dfind[i].used < dfind[k].used)
            k = i;
    if (dfind[k].h) {
        ifs_close(dfind[k].h);
        dfind[k].h = 0;
    }
    struct ifs_found f;
    int e = ifs_find_first(dir, attr == A_VOL ? A_VOL : 0x37, &dfind[k].h, &f);
    if (e) {
        dfind[k].h = 0;
        return e == E_FNF ? E_NOMORE : e;
    }
    dfind[k].seq = ++dfind_seq;
    dfind[k].used = dfind_seq;
    dfind[k].vm = vm_cur;
    dfind[k].psp = vm_psp();
    poke8(V(sdb), (u8)(0x80 | (full[0] - 'A')));
    for (u32 i = 0; i < 11; i++)
        poke8(V(sdb + 1 + i), pat[i]);
    poke8(V(sdb + 12), attr);
    poke16(V(sdb + 13), (u16)k);
    poke32(V(sdb + 15), dfind[k].seq);
    poke16(V(sdb + 19), SDB_IFS);
    return ifs_dnext(sdb, out, &f, 1);
}

static void ifs_sft_fill(u32 sft, u32 h, const char *full)
{
    struct ifs_stat st;
    ifs_stat(h, &st);
    u8 name[11];
    last_name(full, name);
    poke8(V(sft + 4), (u8)st.attr);
    poke16(V(sft + 5), (u16)(0x8040 | (full[0] - 'A')));
    poke16(V(sft + 7), (u16)(h - IFS_HANDLE0 + 1));
    poke16(V(sft + 9), SFT_IFS);
    poke16(V(sft + 0x0B), 0);
    poke16(V(sft + 0x0D), (u16)st.datetime);
    poke16(V(sft + 0x0F), (u16)(st.datetime >> 16));
    poke32(V(sft + 0x11), st.size);
    poke32(V(sft + 0x15), 0);
    poke16(V(sft + 0x19), 0);
    poke32(V(sft + 0x1B), 0);
    poke8(V(sft + 0x1F), 0);
    for (u32 i = 0; i < 11; i++)
        poke8(V(sft + 0x20 + i), name[i]);
}

static void space16(u32 spc, u32 bps, u32 total, u32 fr, struct regs *r)
{
    while (total > 0xFFF6 && spc < 0x80) {
        spc *= 2, total /= 2, fr /= 2;
    }
    if (total > 0xFFF6) total = 0xFFF6;
    if (fr > total) fr = total;
    SET16(r->eax, spc);
    SET16(r->ebx, total);
    SET16(r->ecx, bps);
    SET16(r->edx, fr);
}

static int ifs_redir(struct regs *r)
{
    u8 fn = (u8)r->eax;
    u32 s = sda(), fn1 = s + SDA_FN1, esdi = LIN(r->v86_es, r->edi);
    u32 argp = LIN(r->ss, r->esp) + 6;
    char full[128], full2[128];
    u32 h = 0;
    int k = 0;
    switch (fn) {
    case 0x01: case 0x03: case 0x05: case 0x0E: case 0x0F: case 0x11: case 0x13:
    case 0x16: case 0x17: case 0x1B: case 0x2E:
        if (!ifs_path(fn1))
            return 0;
        get_name(fn1, full, sizeof full);
        break;
    case 0x06: case 0x07: case 0x08: case 0x09: case 0x0A: case 0x0B: case 0x21:
        if (!(h = sft_ifs(esdi)))
            return 0;
        break;
    case 0x0C: case 0xA3:
        if (!ifs_path(esdi))
            return 0;
        break;
    case 0x1C:
        if (!(peek8(V(esdi)) & 0x80) || peek16(V(esdi + 19)) != SDB_IFS)
            return 0;
        break;
    case 0x20:
        ifs_flush();
        return 0;
    default:
        return 0;
    }
    switch (fn) {
    case 0x01: k = ifs_dir(full, 1, 0); break;
    case 0x03: k = ifs_dir(full, 0, 0); break;
    case 0x05: k = ifs_dir(full, 2, 0); if (k == E_FNF) k = E_PNF; break;
    case 0x0E: k = ifs_setattr(full, peek16(V(argp)) & 0xFF); break;
    case 0x0F: {
        u32 at, sz, dt;
        if (!(k = ifs_getattr(full, &at, &sz, &dt))) {
            SET16(r->eax, at);
            SET16(r->ebx, sz >> 16);
            SET16(r->edi, sz);
            SET16(r->ecx, dt);
            SET16(r->edx, dt >> 16);
        }
        break;
    }
    case 0x11:
        get_name(s + SDA_FN2, full2, sizeof full2);
        k = ifs_path(s + SDA_FN2) ? ifs_rename(full, full2, 0) : 0x11;
        break;
    case 0x13: k = ifs_delete(full, 0); break;
    case 0x16: case 0x17: case 0x2E: {
        u32 mode, action, taken = 0, attr = 0;
        if (fn == 0x16) {
            mode = peek16(V(argp)) & 0xFF;
            action = 0x01;
        } else if (fn == 0x17) {
            u16 a = peek16(V(argp));
            attr = (u8)a;
            mode = 2;
            action = (a & 0x100) ? 0x10 : 0x12;
        } else {
            mode = peek16(V(s + SDA_EXT_MODE));
            action = peek16(V(s + SDA_EXT_ACTION));
            attr = (u8)peek16(V(s + SDA_EXT_ATTR));
        }
        if (path_device(full))
            return 0;
        k = ifs_open(full, mode & 0x7F, action, attr, 0, &h, &taken);
        /* MSCDEX opens a CD's file for writing too, and writes fail (DOS
         * installers open their CD files read/write) */
        if (k == 5 && (mode & 3) && action == 0x01 && full[0] >= 'A' && full[0] <= 'Z' &&
            ios_drive_cd((u32)(full[0] - 'A')))
            k = ifs_open(full, mode & 0x7C, action, attr, 0, &h, &taken);
        if (!k) {
            ifs_sft_fill(esdi, h, full);
            if (fn == 0x2E)
                SET16(r->ecx, taken);
        }
        break;
    }
    case 0x1B: {
        struct ifs_found f;
        (void)f;
        k = ifs_dfirst(full, peek8(V(s + SDA_SATTR)), s + SDA_SDB, s + SDA_DIRENT);
        break;
    }
    case 0x1C: {
        struct ifs_found f;
        k = ifs_dnext(esdi, s + SDA_DIRENT, &f, 0);
        break;
    }
    case 0x06: {
        u16 n = peek16(V(esdi));
        if (n)
            poke16(V(esdi), --n);
        if (peek16(V(esdi + 5)) & 0x4000) {
            ifs_set_time(h, (u32)peek16(V(esdi + 0x0F)) << 16 | peek16(V(esdi + 0x0D)));
            poke16(V(esdi + 5), (u16)(peek16(V(esdi + 5)) & ~0x4000));
        }
        if (!n) {
            poke16(V(esdi + 9), 0);
            ifs_close(h);
        } else
            ifs_commit(h);
        break;
    }
    case 0x07: k = ifs_commit(h); break;
    case 0x08: case 0x09: {
        u32 pos = peek32(V(esdi + 0x15)), n = r->ecx & 0xFFFF, done = 0, sz = 0;
        u32 dta = LIN(peek16(V(s + SDA_DTA + 2)), peek16(V(s + SDA_DTA)));
        if (fn == 0x08)
            KIO_GATE(r, ifs_probe_rw(h, pos, n), return 1);
        k = ifs_rw(h, pos, (void *)V(dta), n, fn == 0x09, &done);
        if (!k) {
            poke32(V(esdi + 0x15), pos + done);
            SET16(r->ecx, done);
            if (fn == 0x09)
                poke16(V(esdi + 5), (u16)(peek16(V(esdi + 5)) & ~0x40));
        }
        ifs_size(h, &sz);
        poke32(V(esdi + 0x11), sz);
        break;
    }
    case 0x0A: case 0x0B: break;
    case 0x0C: case 0xA3: {
        u32 spc, bps, total, fr;
        if ((k = ifs_space(peek8(V(esdi)) - 'A', &spc, &bps, &total, &fr)) != 0)
            break;
        if (fn == 0x0C)
            space16(spc, bps, total, fr, r);
        else {
            u32 ts = total * spc, fs = fr * spc;
            SET16(r->eax, ts >> 16);
            SET16(r->ebx, ts);
            SET16(r->ecx, fs >> 16);
            SET16(r->edx, fs);
            SET16(r->esi, bps);
        }
        break;
    }
    case 0x21: {
        u32 sz = 0;
        ifs_size(h, &sz);
        s32 off = (s32)((r->ecx & 0xFFFF) << 16 | (r->edx & 0xFFFF));
        u32 np = sz + (u32)off;
        poke32(V(esdi + 0x15), np);
        poke32(V(esdi + 0x11), sz);
        SET16(r->eax, np);
        SET16(r->edx, np >> 16);
        break;
    }
    }
    /* A drive's error (13h to 1Fh: no disc, another disc, a bad one) is
     * what the program sees after INT 24h's "fail": no file for a search,
     * access denied for the rest (Windows 98 SE, CDSWAPD) */
    if (k >= 0x13 && k <= 0x1F)
        k = fn == 0x1B || fn == 0x1C ? 0x12 : 5;
    ret_cf(r, k);
    return 1;
}

static int kfs_int2f_(struct regs *r);

/* INT 2Fh from V86 (the redirector, MSCDEX): a call that waits for the
 * disk gives the VM up and is made again (kio.c); the hook's stub is
 * where it traps, so the VM simply runs it again */
int kfs_int2f(struct regs *r)
{
    if (!(r->eflags & EFL_VM) || kio_ctx.kind)
        return kfs_int2f_(r);
    kio_ctx.kind = KIO_VMK;
    kio_ctx.rewind = 0;
    kio_ctx.eax = r->eax;
    int k = kfs_int2f_(r);
    kio_ctx.kind = KIO_NONE;
    return k;
}

static int kfs_int2f_(struct regs *r)
{
    if (((r->eax >> 8) & 0xFF) == 0x15 && (r->eflags & EFL_VM)) {
        int m = mscdex(r);
        if (!m)
            return 0;
        if (m == 2)
            return 1;               /* given up for a read (kio.c): another VM runs */
        u32 st = LIN(r->ss, r->esp);    /* the carry flag of the answer */
        poke16(V(st + 4), (u16)((peek16(V(st + 4)) & ~1u) | (r->eflags & EFL_CF)));
        v86_iret(r);                /* answered: back to the caller of INT 2Fh */
        return 1;
    }
    if (((r->eax >> 8) & 0xFF) != 0x11 || !boot.sda_seg)
        return 0;
    if (ifs_redir(r))
        return 1;
    if (!kfs_on)
        return 0;
    u8 fn = (u8)r->eax;
    u32 s = sda(), fn1 = s + SDA_FN1, esdi = LIN(r->v86_es, r->edi);
    u32 argp = LIN(r->ss, r->esp) + 6;          /* the word DOS pushed before the INT */
    char full[128], full2[128];
    struct fnode *f;
    int k = 0;
    switch (fn) {
    case 0x01: case 0x03: case 0x05: case 0x0E: case 0x0F: case 0x11: case 0x13:
    case 0x16: case 0x17: case 0x1B: case 0x2E:
        if (!ours_path(fn1))
            return 0;
        get_name(fn1, full, sizeof full);
        break;
    case 0x06: case 0x07: case 0x08: case 0x09: case 0x0A: case 0x0B: case 0x21:
        if (!(f = sft_node(esdi)))
            return 0;
        break;
    case 0x0C: case 0xA3:
        if (!ours_path(esdi))
            return 0;
        break;
    case 0x1C:
        if (!(peek8(V(esdi)) & 0x80) || !kfs_vol(peek8(V(esdi)) & 0x1F) || peek16(V(esdi + 19)) != SDB_MAGIC)
            return 0;
        break;
    case 0x20:                      /* DOS writes out its buffers (INT 21h AH=0Dh): so do we */
        flush_all();
        return 0;
    default:
        return 0;
    }
    switch (fn) {                   /* the calls that read: probed first (kio.c) */
    case 0x05: case 0x0F: case 0x16: case 0x17: case 0x2E:
        KIO_GATE(r, probe_path(full, 0, 0), return 1);
        break;
    case 0x1B:
        KIO_GATE(r, probe_path(full, 1, peek8(V(s + SDA_SATTR))), return 1);
        break;
    case 0x1C:
        KIO_GATE(r, probe_dnext(esdi), return 1);
        break;
    case 0x08: {
        u32 dta = LIN(peek16(V(s + SDA_DTA + 2)), peek16(V(s + SDA_DTA)));
        if (!vvga_planar((uptr)dta, r->ecx & 0xFFFF))
            KIO_GATE(r, probe_read(f, peek32(V(esdi + 0x15)), r->ecx & 0xFFFF), return 1);
        break;
    }
    }
    switch (fn) {
    case 0x01:                      /* remove directory */
        k = op_mkdir(full, 0, NULL);
        break;
    case 0x03:                      /* make directory */
        k = op_mkdir(full, 1, NULL);
        break;
    case 0x05:                      /* change directory: does it exist? */
        k = op_isdir(full);
        break;
    case 0x0E:                      /* set attributes (the word on the stack) */
        k = op_setattr(full, (u8)peek16(V(argp)));
        break;
    case 0x0F: {                    /* get attributes */
        struct dirent e;
        if (!(k = op_getattr(full, &e))) {
            SET16(r->eax, e.attr);
            SET16(r->ebx, e.size >> 16);
            SET16(r->edi, e.size);
            SET16(r->ecx, e.time);
            SET16(r->edx, e.date);
        }
        break;
    }
    case 0x11:                      /* rename FN1 to FN2 */
        get_name(s + SDA_FN2, full2, sizeof full2);
        k = ours_path(s + SDA_FN2) ? op_rename(full, full2, NULL, 0) : 0x11;
        break;
    case 0x13:
        k = op_delete(full);
        break;
    case 0x16: case 0x17: case 0x2E: {     /* open, create, extended open */
        u32 mode, action, taken = 0;
        u8 attr = 0;
        if (fn == 0x16) {
            mode = peek16(V(argp)) & 0xFF;
            action = 0x01;
        } else if (fn == 0x17) {
            u16 a = peek16(V(argp));
            attr = (u8)a;
            mode = 2;
            action = (a & 0x100) ? 0x10 : 0x12;    /* 100h: create new only */
        } else {
            mode = peek16(V(s + SDA_EXT_MODE));
            action = peek16(V(s + SDA_EXT_ACTION));
            attr = (u8)peek16(V(s + SDA_EXT_ATTR));
        }
        if (path_device(full))
            return 0;               /* a device name: DOS's own */
        k = op_open(full, mode | OPEN_SHARED, action, attr, NULL, &f, &taken);
        if (!k) {
            share_count(f, mode, 1);
            u8 name[11];
            last_name(full, name);
            sft_fill(esdi, f, name, mode & 0xFF);
            if (fn == 0x2E)
                SET16(r->ecx, taken);
        }
        break;
    }
    case 0x1B: {                    /* find first: SDB and entry in the SDA */
        k = find_first(full, peek8(V(s + SDA_SATTR)), s + SDA_SDB, s + SDA_DIRENT);
        break;
    }
    case 0x1C:                      /* find next: ES:DI is the SDB */
        k = find_next(esdi, s + SDA_DIRENT);
        break;
    case 0x06: {                    /* close */
        u16 n = peek16(V(esdi));
        if (n)
            poke16(V(esdi), --n);
        if (peek16(V(esdi + 5)) & 0x4000) {     /* time set by INT 21h AX=5701h */
            f->date = peek16(V(esdi + 0x0F));
            f->time = peek16(V(esdi + 0x0D));
            node_hold(f);           /* if it cannot be, node_sync below reads it once more */
            f->flags |= F_DIRTY | F_STAMP; nodes_dirty = 1;
            poke16(V(esdi + 5), (u16)(peek16(V(esdi + 5)) & ~0x4000));
        }
        if (!n) {
            poke16(V(esdi + 9), 0);
            share_count(f, peek16(V(esdi + 0x19)), -1);
            node_put(f);
        } else
            node_sync(f);
        break;
    }
    case 0x07:                      /* commit */
        if ((flush_all() & 1u << vols[f->vol].dev) || vols[f->vol].dead)
            k = E_GEN;
        break;
    case 0x08: case 0x09: {         /* read, write CX bytes at the DTA */
        u32 pos = peek32(V(esdi + 0x15)), n = r->ecx & 0xFFFF, done = 0;
        u32 dta = LIN(peek16(V(s + SDA_DTA + 2)), peek16(V(s + SDA_DTA)));
        u8 *buf = (u8 *)V(dta);
        if (fn == 0x08 && vvga_planar((uptr)dta, n)) {
            u8 tmp[512];            /* into planar video memory (Dangerous Dave 2's levels) */
            for (k = 0; !k && done < n;) {
                u32 m = n - done > sizeof tmp ? sizeof tmp : n - done, got = 0;
                k = node_read(f, pos + done, tmp, m, &got);
                vvga_kwrite((uptr)dta + done, tmp, got);
                done += got;
                if (got < m)
                    break;
            }
        } else if (fn == 0x08)
            k = node_read(f, pos, buf, n, &done);
        else if (n) {
            k = node_write(f, pos, buf, n, &done);
            write_paced(done);
        } else
            k = node_truncate(f, pos);
        if (!k) {
            poke32(V(esdi + 0x15), pos + done);
            SET16(r->ecx, done);
            if (fn == 0x09)
                poke16(V(esdi + 5), (u16)(peek16(V(esdi + 5)) & ~0x40));
        }
        poke32(V(esdi + 0x11), f->size);
        break;
    }
    case 0x0A: case 0x0B:           /* lock, unlock: nothing to share with (as without SHARE) */
        break;
    case 0x0C: {                    /* free space (16-bit counts) */
        struct vol *v = kfs_vol(peek8(V(esdi)) - 'A');
        u32 spc, total, fr;
        if (v->none) {
            k = kfs_none_err(v);
            break;
        }
        op_space(v, &spc, &total, &fr);
        while (total > 0xFFF6 && spc < 0x80) {
            spc *= 2, total /= 2, fr /= 2;
        }
        if (total > 0xFFF6) total = 0xFFF6;
        if (fr > total) fr = total;
        SET16(r->eax, spc);
        SET16(r->ebx, total);
        SET16(r->ecx, 512);
        SET16(r->edx, fr);
        break;
    }
    case 0xA3: {                    /* free space in sectors (FreeDOS's extension) */
        struct vol *v = kfs_vol(peek8(V(esdi)) - 'A');
        u32 spc, total, fr;
        if (v->none) {
            k = kfs_none_err(v);
            break;
        }
        op_space(v, &spc, &total, &fr);
        u32 ts = total * spc, fs = fr * spc;
        SET16(r->eax, ts >> 16);
        SET16(r->ebx, ts);
        SET16(r->ecx, fs >> 16);
        SET16(r->edx, fs);
        SET16(r->esi, 512);
        break;
    }
    case 0x21: {                    /* seek from the end: CX:DX */
        s32 off = (s32)((r->ecx & 0xFFFF) << 16 | (r->edx & 0xFFFF));
        u32 np = f->size + (u32)off;
        poke32(V(esdi + 0x15), np);
        poke32(V(esdi + 0x11), f->size);
        SET16(r->eax, np);
        SET16(r->edx, np >> 16);
        break;
    }
    }
    ret_cf(r, k);
    return 1;
}

/* DOS file handle h of the current program: its SFT entry (linear), 0 if
 * it is not open */
u32 kfs_lfn_sft(u32 h)
{
    if (!boot.sda_seg || h > 0xFF)
        return 0;
    u32 psp = (u32)peek16(V(sda() + 0x10)) << 4;
    if (!psp || h >= peek16(V(psp + 0x32)))
        return 0;
    u32 jft = LIN(peek16(V(psp + 0x36)), peek16(V(psp + 0x34)));
    u32 idx = peek8(V(jft + h));
    if (idx == 0xFF)
        return 0;
    u32 l = lol(), t = LIN(dget(l + 6, 2), dget(l + 4, 2)), guard = 64;
    while (guard-- && t && (t & 0xFFFF) != 0xFFFF) {
        u32 n = dget(t + 4, 2);
        if (idx < n)
            return t + 6 + idx * 0x3B;
        idx -= n;
        u32 off = dget(t, 2), seg = dget(t + 2, 2);
        if (off == 0xFFFF)
            break;
        t = LIN(seg, off);
    }
    return 0;
}

/* the file behind an SFT entry: 1 the kernel's (FAT), 2 an FSD's (*ih its
 * ifs handle), 0 DOS's */
int kfs_lfn_file(u32 sft, struct dirent *e, u32 *serial, u32 *index, u32 *ih)
{
    struct fnode *f = sft_node(sft);
    if (f) {
        struct vol *v = &vols[f->vol];
        if (fat_get_dirent(v, &f->pos, e))
            memset(e, 0, sizeof *e);
        e->attr = f->attr;
        e->size = f->size;
        e->date = f->date;
        e->time = f->time;
        *serial = v->serial;
        *index = f->pos.clus << 16 ^ f->pos.idx;
        return 1;
    }
    u32 h = sft_ifs(sft);
    if (h) {
        *ih = h;
        return 2;
    }
    return 0;
}

/* DOS's current directory of drive d ("X:\DIR"), linear; 0 if none */
u32 kfs_lfn_cds(u32 d) { return cds_lin && d < ncds ? cds_lin + d * 0x58 : 0; }
u32 kfs_lfn_curdrive(void) { return boot.sda_seg ? peek8(V(sda() + 0x16)) : 2; }
