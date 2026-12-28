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

static void peek11(u32 lin, u8 *name)
{
    for (u32 i = 0; i < 11; i++)
        name[i] = peek8(V(lin + i));
}

static void poke11(u32 lin, const u8 *name)
{
    for (u32 i = 0; i < 11; i++)
        poke8(V(lin + i), name[i]);
}

/* whose drive the full path at lin is on: the FAT code's here, a file
 * system driver's (through IFSMgr), or DOS's */
enum { DOS_DRIVE, FAT_DRIVE, FSD_DRIVE };
static int path_on(u32 lin)
{
    u32 d = peek8(V(lin)) - 'A';
    if (peek8(V(lin + 1)) != ':' || d >= 26)
        return DOS_DRIVE;
    return ifs_drive(d) ? FSD_DRIVE : kfs_on && kfs_vol(d) ? FAT_DRIVE : DOS_DRIVE;
}

#define SFT_KEEP_USED 0x1A          /* in an entry of ours not 0: a program set the last use, the close leaves it */
static struct fnode *sft_node(u32 sft)
{
    if (!(peek16(V(sft + 5)) & 0x8000) || peek16(V(sft + 9)) != SFT_MAGIC)
        return NULL;
    u32 i = peek16(V(sft + 7));
    if (!i || i > MAX_NODES || !nodes[i - 1].used)
        return NULL;
    return &nodes[i - 1];
}

/* an SFT entry for the file at the start of full: ours, the index-th of
 * what magic says */
void kfs_sft_fill(u32 sft, const char *full, u32 drive, u16 magic, u32 index, u32 attr, u32 datetime, u32 size)
{
    struct path p;
    u8 name[11];
    memset(name, ' ', 11);
    if (!fat_parse(full[2] ? full + 3 : "", &p, 0) && p.n)
        memcpy(name, p.c[p.n - 1], 11);
    poke8(V(sft + 4), (u8)attr);
    poke16(V(sft + 5), (u16)(0x8040 | drive));
    poke16(V(sft + 7), (u16)index);
    poke16(V(sft + 9), magic);
    poke16(V(sft + 0x0B), 0);
    poke32(V(sft + 0x0D), datetime);
    poke32(V(sft + 0x11), size);
    poke32(V(sft + 0x15), 0);
    poke16(V(sft + 0x19), 0);
    poke32(V(sft + 0x1B), 0);
    poke8(V(sft + 0x1F), 0);
    poke11(sft + 0x20, name);
}

/* the same for a file of the FAT code's, with what DOS's own entries have */
static void sft_node_fill(u32 sft, const char *full, struct fnode *f, u32 mode)
{
    kfs_sft_fill(sft, full, vols[f->vol].drive, SFT_MAGIC, (u32)(f - nodes + 1), f->attr,
             (u32)f->date << 16 | f->time, f->size);
    poke16(V(sft + 0x0B), (u16)f->first);
    poke16(V(sft + 0x19), (u16)mode);  /* the cluster read last, which nobody asks for: how it was opened */
    poke32(V(sft + 0x1B), f->pos.sec);
    poke8(V(sft + 0x1F), (u8)(f->pos.off / 32));
}

static void put_dirent(u32 lin, const struct dirent *e)
{
    const u8 *s = (const u8 *)e;
    for (u32 i = 0; i < 32; i++)
        poke8(V(lin + i), s[i]);
}

/* find: the SDB keeps drive | 80h, the pattern, the attributes, a word and
 * a dword of ours (the next entry and the directory's cluster) and our mark */
static void sdb_fill(u32 sdb, u32 drive, const u8 *pat, u8 attr, u32 at, u32 key, u16 magic)
{
    poke8(V(sdb), (u8)(0x80 | drive));
    poke11(sdb + 1, pat);
    poke8(V(sdb + 12), attr);
    poke16(V(sdb + 13), (u16)at);
    poke32(V(sdb + 15), key);
    poke16(V(sdb + 19), magic);
}

static int find_next(u32 sdb, u32 out)
{
    u32 d = peek8(V(sdb)) & 0x1F;
    struct vol *v = kfs_vol(d);
    if (!v || v->none || peek16(V(sdb + 19)) != SDB_MAGIC)
        return E_NOMORE;
    u8 pat[11];
    peek11(sdb + 1, pat);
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
    if (f)
        node_entry(f, &e);
    poke16(V(sdb + 13), idx > 0xFFFE ? 0xFFFF : (u16)idx);
    put_dirent(out, &e);
    return 0;
}

static void probe_dnext(u32 sdb)
{
    u8 pat[11];
    if (peek16(V(sdb + 19)) != SDB_MAGIC)
        return;
    peek11(sdb + 1, pat);
    probe_next(kfs_vol(peek8(V(sdb)) & 0x1F), peek32(V(sdb + 15)), peek16(V(sdb + 13)), pat, peek8(V(sdb + 12)));
}

static int find_first(const char *full, u8 attr, u32 sdb, u32 out)
{
    struct target t;
    int k = resolve(full, &t, 1, E_NOMORE);
    if (k)
        return k;
    const u8 *pat = t.name ? t.name : fat_any;
    if (attr == A_VOL) {
        if (subst_dir(((u8)full[0] | 0x20) - 'a'))
            return E_NOMORE;        /* as on Windows 98 */
        t.dir = 0;                  /* the label is in the root */
    }
    sdb_fill(sdb, t.v->drive, pat, attr, 0, t.dir, SDB_MAGIC);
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
        SET16(r->eax, err);
    } else
        f &= (u16)~1;
    poke16(V(st + 4), f);
    v86_iret(r);
}

/* ------------------------------ DOS: the redirector for an FSD's drives */

#define SFT_IFS 0x4649              /* "IF" at SFT+09h: the ifs handle - IFS_HANDLE0 + 1 at +07h */
#define SDB_IFS 0x4649              /* at SDB+13h; +0Dh the search slot, +0Fh its number */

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
    range_who_gone((u32)(v - vms) + 1);
    ifs_release(-1, (u32)(v - vms) + 1);
}

static void ifs_dirent(u32 out, const struct ifs_found *f)
{
    struct dirent e;
    memset(&e, 0, sizeof e);
    memcpy(e.name, f->name83, 11);
    e.attr = (u8)f->attr;
    e.time = (u16)f->datetime;
    e.date = (u16)(f->datetime >> 16);
    e.size = f->size;
    put_dirent(out, &e);
}

/* -1, as of ifs_dfirst: r is someone else now, and the call is made again */
static int ifs_dnext(struct regs *r, struct fsd_job *j, u32 sdb, u32 out)
{
    u32 slot = peek16(V(sdb + 13)), seq = peek32(V(sdb + 15));
    if (slot >= IFS_DFIND || dfind[slot].seq != seq || !dfind[slot].h)
        return E_NOMORE;
    fsd_job_init(j, JOB_NEXT, IFS_DOS);
    j->h = dfind[slot].h;
    j->match = 1;
    j->want = peek8(V(sdb + 12));
    peek11(sdb + 1, j->pat);
    if (fsd_job(r, j))
        return -1;
    if (j->k) {
        ifs_close(dfind[slot].h);
        dfind[slot].h = 0;
        return E_NOMORE;
    }
    ifs_dirent(out, &j->f);
    return 0;
}

static int ifs_dfirst(struct regs *r, struct fsd_job *j, const char *full, u8 attr, u32 sdb, u32 out)
{
    u32 n = (u32)strlen(full), cut = 3;
    for (u32 i = 0; i < n; i++)
        if (full[i] == '\\')
            cut = i + 1;
    if (n >= 130 || cut < 3)
        return E_PNF;
    struct path p;
    if (fat_parse(full[cut] ? full + cut : "????????.???", &p, 1) || p.n != 1)
        return E_PNF;
    fsd_job_init(j, JOB_FIRST, IFS_DOS);
    memcpy(j->a, full, cut);
    j->a[cut] = '*';
    j->a[cut + 1] = 0;
    j->arg[0] = attr == A_VOL ? A_VOL : 0x37;
    j->match = 1;
    j->want = attr;
    memcpy(j->pat, p.c[0], 11);
    if (fsd_job(r, j))
        return -1;
    if (j->k)
        return j->k == E_FNF ? E_NOMORE : j->k;
    u32 k = 0;
    for (u32 i = 1; i < IFS_DFIND; i++)
        if (!dfind[i].h || dfind[i].used < dfind[k].used)
            k = i;
    if (dfind[k].h)
        ifs_close(dfind[k].h);
    dfind[k].h = j->h;
    dfind[k].seq = ++dfind_seq;
    dfind[k].used = dfind_seq;
    dfind[k].vm = vm_cur;
    dfind[k].psp = vm_psp();
    sdb_fill(sdb, (u32)(full[0] - 'A'), j->pat, attr, k, dfind[k].seq, SDB_IFS);
    ifs_dirent(out, &j->f);
    return 0;
}

/* free space in clusters, by counts of 16 bits */
static void space16(u32 spc, u32 bps, u32 total, u32 fr, struct regs *r)
{
    while (total > 0xFFF6 && spc < 0x80) {
        spc *= 2, total /= 2, fr /= 2;
    }
    if (total > 0xFFF6)
        total = 0xFFF6;
    if (fr > total)
        fr = total;
    SET16(r->eax, spc);
    SET16(r->ebx, total);
    SET16(r->ecx, bps);
    SET16(r->edx, fr);
}

/* open, create, extended open (16h, 17h, 2Eh): how, from the word on the
 * stack at argp or the SDA */
static void open_args(u8 fn, u32 argp, u32 *mode, u32 *action, u8 *attr)
{
    u32 s = sda();
    u16 a = peek16(V(argp));
    *attr = 0;
    if (fn == 0x16) {
        *mode = a & 0xFF;
        *action = 0x01;
    } else if (fn == 0x17) {
        *attr = (u8)a;
        *mode = 2;
        *action = (a & 0x100) ? 0x10 : 0x12;    /* 100h: create new only */
    } else {
        *mode = peek16(V(s + SDA_EXT_MODE));
        *action = peek16(V(s + SDA_EXT_ACTION));
        *attr = (u8)peek16(V(s + SDA_EXT_ATTR));
    }
}

/* The program was refused bytes that another one locked. DOS looks at the
 * extended error (INT 21h AH=59h) in its data area and keeps one it finds:
 * lock violation, class "locked", action "retry later", a block device.
 * Reads and writes themselves give "access denied" (Windows 98 SE). */
static int refused(int transfer)
{
    u32 s = sda();
    poke8(V(s + 3), 2);
    poke16(V(s + 4), E_LOCK);
    poke8(V(s + 6), 2);
    poke8(V(s + 7), 0x0A);
    return transfer ? E_ACC : E_LOCK;
}

/* n bytes of the FAT file f, or an FSD's file h when f is NULL */
static int read_file(struct fnode *f, u32 h, u32 pos, u8 *buf, u32 n, u32 *done)
{
    return f ? node_read(f, pos, buf, n, done) : ifs_rw(h, pos, buf, n, 0, done);
}

/* CX bytes read into the DTA; planar video memory (Dangerous Dave 2's
 * levels) through the VGA's write logic */
static int read_dta(struct fnode *f, u32 h, u32 pos, u32 dta, u32 n, u32 *done)
{
    if (!vvga_planar((uptr)dta, n))
        return read_file(f, h, pos, (u8 *)V(dta), n, done);
    u8 tmp[512];
    int k = 0;
    while (!k && *done < n) {
        u32 m = n - *done > sizeof tmp ? sizeof tmp : n - *done, got = 0;
        k = read_file(f, h, pos + *done, tmp, m, &got);
        vvga_kwrite((uptr)dta + *done, tmp, got);
        *done += got;
        if (got < m)
            break;
    }
    return k;
}

/* the calls that read a FAT drive: probed first (kio.c); 0: given up */
static int probed(struct regs *r, u8 fn, const char *full, struct fnode *f, u32 dta)
{
    u32 esdi = LIN(r->v86_es, r->edi), n = r->ecx & 0xFFFF;
    switch (fn) {
    case 0x05: case 0x0F: case 0x16: case 0x17: case 0x2E:
        KIO_GATE(r, probe_path(full, 0, 0), return 0);
        break;
    case 0x1B:
        KIO_GATE(r, probe_path(full, 1, peek8(V(sda() + SDA_SATTR))), return 0);
        break;
    case 0x1C:
        KIO_GATE(r, probe_dnext(esdi), return 0);
        break;
    case 0x08:
        if (!vvga_planar((uptr)dta, n))
            KIO_GATE(r, probe_read(f, peek32(V(esdi + 0x15)), n), return 0);
        break;
    }
    return 1;
}

static void path_job(struct fsd_job *j, u32 op, const char *full, u32 arg)
{
    fsd_job_init(j, op, IFS_DOS);
    memcpy(j->a, full, strlen(full) + 1);
    j->arg[0] = arg;
}

/* The redirector's calls (INT 2Fh AH=11h) for the drives of the FAT code
 * and of file system drivers: 1 if answered, 0 for DOS's own */
static int redirector(struct regs *r)
{
    u8 fn = (u8)r->eax;
    u32 s = sda(), fn1 = s + SDA_FN1, esdi = LIN(r->v86_es, r->edi);
    u32 argp = LIN(r->ss, r->esp) + 6;          /* the word DOS pushed before the INT */
    char full[128], full2[128];
    struct fnode *f = NULL;                     /* the file of a call with an SFT entry: a FAT drive's */
    u32 h = 0;                                  /* or IFSMgr's handle */
    int on, k = 0;
    struct fsd_job j;                           /* an FSD's call that reads directories */
    switch (fn) {
    case 0x01: case 0x03: case 0x05: case 0x0E: case 0x0F: case 0x11: case 0x13:
    case 0x16: case 0x17: case 0x1B: case 0x2E:
        if ((on = path_on(fn1)) != DOS_DRIVE)
            get_name(fn1, full, sizeof full);
        break;
    case 0x06: case 0x07: case 0x08: case 0x09: case 0x0A: case 0x0B: case 0x21:
        if (dstd_redir(r, fn, esdi, LIN(peek16(V(s + SDA_DTA + 2)), peek16(V(s + SDA_DTA))), &k)) {
            ret_cf(r, k);
            return 1;
        }
        h = sft_ifs(esdi);
        if (!h && kfs_on)
            f = sft_node(esdi);
        on = h ? FSD_DRIVE : f ? FAT_DRIVE : DOS_DRIVE;
        break;
    case 0x0C: case 0xA3:
        on = path_on(esdi);
        break;
    case 0x1C: {                    /* ES:DI is the SDB */
        u32 d = peek8(V(esdi));
        u16 magic = peek16(V(esdi + 19));
        on = !(d & 0x80) ? DOS_DRIVE : magic == SDB_IFS ? FSD_DRIVE :
             magic == SDB_MAGIC && kfs_on && kfs_vol(d & 0x1F) ? FAT_DRIVE : DOS_DRIVE;
        break;
    }
    case 0x20:                      /* DOS writes out its buffers (INT 21h AH=0Dh): so do we */
        /* The other drivers' volumes first: on an IDE disk what they write
         * goes to the kernel's cache */
        if (!vm_cur->commit) {
            fsd_job_init(&j, JOB_FLUSH, IFS_DOS);
            j.arg[0] = ifs_driver_drives();
            if (j.arg[0] && fsd_job(r, &j))
                return 1;
        }
        /* what waits for the first disk's round is written for all ATA
         * disks; the others run meanwhile, and little is left for the rest */
        if (kfs_on && ata_count && commit(r, &vm_cur->commit, 1, &k))
            return 1;
        ifs_flush_own();
        if (kfs_on)
            kfs_flush();
        return 0;
    default:
        return 0;
    }
    if (on == DOS_DRIVE)
        return 0;
    int fsd = on == FSD_DRIVE, own = fsd && h && !ifs_driver(h);
    /* a file system driver at work on another's call comes first; what may
     * wait for the driver looks for itself */
    if (h && (own || fn == 0x0A || fn == 0x0B || fn == 0x21) && fsd_gate(r))
        return 1;
    u32 dta = LIN(peek16(V(s + SDA_DTA + 2)), peek16(V(s + SDA_DTA)));
    if (!fsd && !probed(r, fn, full, f, dta))
        return 1;
    switch (fn) {
    case 0x01: case 0x03:           /* remove, make directory */
        if (fsd) {
            path_job(&j, JOB_DIR, full, fn == 0x01);
            if (fsd_job(r, &j))
                return 1;
            k = j.k;
        } else
            k = op_mkdir(full, fn == 0x03, NULL);
        break;
    case 0x05:                      /* change directory: does it exist? */
        if (fsd) {
            path_job(&j, JOB_DIR, full, 2);
            if (fsd_job(r, &j))
                return 1;
            k = j.k;
        } else
            k = op_isdir(full);
        if (fsd && k == E_FNF)
            k = E_PNF;
        break;
    case 0x0E: {                    /* set attributes (the word on the stack) */
        u8 attr = (u8)peek16(V(argp));
        if (fsd) {
            path_job(&j, JOB_SETATTR, full, attr);
            if (fsd_job(r, &j))
                return 1;
            k = j.k;
        } else
            k = op_setattr(full, attr);
        break;
    }
    case 0x0F: {                    /* get attributes */
        struct dirent e;
        u32 at = 0, sz = 0, dt = 0;
        if (fsd) {
            path_job(&j, JOB_GETATTR, full, 0);
            if (fsd_job(r, &j))
                return 1;
            k = j.k;
            at = j.f.attr;
            sz = j.f.size;
            dt = j.f.datetime;
        } else if (!(k = op_getattr(full, &e))) {
            at = e.attr;
            sz = e.size;
            dt = (u32)e.date << 16 | e.time;
        }
        if (!k) {
            SET16(r->eax, at);
            SET16(r->ebx, sz >> 16);
            SET16(r->edi, sz);
            SET16(r->ecx, dt);
            SET16(r->edx, dt >> 16);
        }
        break;
    }
    case 0x11:                      /* rename FN1 to FN2 */
        get_name(s + SDA_FN2, full2, sizeof full2);
        if (path_on(s + SDA_FN2) != on)
            k = 0x11;
        else if (fsd) {
            path_job(&j, JOB_RENAME, full, 0);
            memcpy(j.b, full2, strlen(full2) + 1);
            if (fsd_job(r, &j))
                return 1;
            k = j.k;
        } else
            k = op_rename(full, full2, NULL, 0);
        break;
    case 0x13:
        if (fsd) {
            path_job(&j, JOB_DELETE, full, 0);
            if (fsd_job(r, &j))
                return 1;
            k = j.k;
        } else
            k = op_delete(full);
        break;
    case 0x16: case 0x17: case 0x2E: {     /* open, create, extended open */
        u32 mode, action, taken = 0;
        u8 attr;
        open_args(fn, argp, &mode, &action, &attr);
        if (path_device(full))
            return 0;               /* a device name: DOS's own */
        if (fsd) {
            path_job(&j, JOB_OPEN, full, mode & 0x7F);
            j.arg[1] = action;
            j.arg[2] = attr;
            if (fsd_job(r, &j))
                return 1;
            k = j.k;
            h = j.h;
            taken = j.out[0];
        } else
            k = op_open(full, mode | OPEN_SHARED, action, attr, NULL, &f, &taken);
        if (k)
            break;
        if (fsd) {
            struct ifs_stat st;
            ifs_stat(h, &st);
            kfs_sft_fill(esdi, full, (u32)(full[0] - 'A'), SFT_IFS, h - IFS_HANDLE0 + 1, st.attr, st.datetime, st.size);
        } else {
            share_count(f, mode, 1);
            sft_node_fill(esdi, full, f, mode & 0xFF);
        }
        if (fn == 0x2E)
            SET16(r->ecx, taken);
        break;
    }
    case 0x1B: {                    /* find first: SDB and entry in the SDA */
        u8 attr = peek8(V(s + SDA_SATTR));
        k = fsd ? ifs_dfirst(r, &j, full, attr, s + SDA_SDB, s + SDA_DIRENT) :
            find_first(full, attr, s + SDA_SDB, s + SDA_DIRENT);
        if (k < 0)
            return 1;
        break;
    }
    case 0x1C:                      /* find next */
        k = fsd ? ifs_dnext(r, &j, esdi, s + SDA_DIRENT) : find_next(esdi, s + SDA_DIRENT);
        if (k < 0)
            return 1;
        break;
    case 0x06: {                    /* close */
        u16 n = peek16(V(esdi)), flags = peek16(V(esdi + 5));
        const struct fnode *file = fsd ? ifs_node(h) : f;
        int dev = n == 1 && file ? close_writes(file) : -1;
        if (dev >= 0 && commit_parts(r, &vm_cur->commit, (u32)dev, 0, &k))
            return 1;
        if (fsd && !own && n == 1 && (fsd_has(FSD_COMMIT, h) || ifs_close_writes(h))) {
            u32 got;
            if (fsd_call(r, FSD_COMMIT, h, 0, NULL, 0, &got, &k, NULL))
                return 1;
        }
        k = 0;                      /* the close tries again */
        if (n)
            poke16(V(esdi), --n);
        if (flags & 0x4000 && (fsd || !read_only(&vols[f->vol]))) {     /* time set by INT 21h AX=5701h */
            u32 dt = peek32(V(esdi + 0x0D));
            if (fsd)
                ifs_set_time(h, FT_WRITTEN, dt, 0);
            else {
                f->date = (u16)(dt >> 16);
                f->time = (u16)dt;
                node_hold(f);       /* if it cannot be, node_sync below reads it once more */
                node_dirty(f, 1);
            }
            poke16(V(esdi + 5), (u16)(flags & ~0x4000));
        }
        if (!n)
            poke16(V(esdi + 9), 0);
        if (fsd) {
            if (n)
                ifs_commit(h);
            else
                ifs_close(h);
        } else if (n)
            node_sync(f);
        else {
            range_drop(&f->ranges, esdi, range_dos());
            share_count(f, peek8(V(esdi + 0x19)), -1);
            if (!peek8(V(esdi + SFT_KEEP_USED)))
                node_used(f);
            if (f->refs > 1)
                node_sync(f);       /* others have it open: the directory tells its size and times now */
            node_put(f);
        }
        break;
    }
    case 0x07: {                    /* commit: the other VMs run while the disk works */
        struct fnode *file = fsd ? ifs_node(h) : f;
        u32 *keep = &vm_cur->commit;
        if (!file) {
            if (own)
                k = ifs_commit(h);
            else if (driver_commit(r, h, keep, &k))
                return 1;
            break;
        }
        u32 dev = vols[file->vol].dev;
        if (fsd ? commit_parts(r, keep, dev, 0, &k) : commit(r, keep, 1u << dev, &k))
            return 1;
        if (vols[file->vol].dead)
            k = E_GEN;
        if (fsd)
            k = k ? 0x1D : ifs_commit(h);
        break;
    }
    case 0x08: case 0x09: {         /* read, write CX bytes at the DTA */
        u32 pos = peek32(V(esdi + 0x15)), n = r->ecx & 0xFFFF, done = 0, size = 0;
        if (!fsd && vols[f->vol].rm && (k = file_media(f)) != 0)
            break;
        if (fsd && !own && !(fn == 0x08 && vvga_planar((uptr)dta, n))) {
            if (fsd_call(r, fn == 0x08 ? FSD_READ : FSD_WRITE, h, pos, (void *)V(dta), n, &done, &k, NULL))
                return 1;
        } else if (fn == 0x08) {
            if (fsd)
                KIO_GATE(r, ifs_probe_rw(h, pos, n), return 1);
            if (fsd || (k = range_no(f, esdi, range_dos(), pos, n, 0)) == 0)
                k = read_dta(fsd ? NULL : f, h, pos, dta, n, &done);
        } else if (fsd)
            k = ifs_rw(h, pos, (void *)V(dta), n, 1, &done);
        else if ((k = range_no(f, esdi, range_dos(), pos, n, 1)) != 0)
            ;
        else if (n) {
            bc_others(n >= 8192 && vm_peer_computes());
            if (room_wait(r, &vm_cur->room, vols[f->vol].dev, n)) {
                bc_others(0);
                return 1;
            }
            vm_cur->room = 0;
            k = node_write(f, pos, (u8 *)V(dta), n, &done);
            bc_others(0);
            write_paced(vols[f->vol].dev, done);
        } else
            k = node_truncate(f, pos);
        if (!k && !fsd && fn == 0x09 && vols[f->vol].rm)
            k = kfs_fsd_commit(f);
        if (!k) {
            poke32(V(esdi + 0x15), pos + done);
            SET16(r->ecx, done);
            if (fn == 0x09)
                poke16(V(esdi + 5), (u16)(peek16(V(esdi + 5)) & ~0x40));
        }
        if (fsd)
            ifs_size(h, &size);
        poke32(V(esdi + 0x11), fsd ? size : f->size);
        if (k == E_LOCK)
            k = refused(1);
        break;
    }
    case 0x0A: case 0x0B: {         /* lock, unlock (BL = 1, or 0Bh): DS:DX -> the first byte, how many */
        u32 p = LIN(r->v86_ds, r->edx), at = peek32(V(p)), n = peek32(V(p + 4));
        int un = fn == 0x0B || (r->ebx & 0xFF);
        k = fsd ? ifs_lock(h, un, 0, at, n) :
            un ? range_unlock(&f->ranges, esdi, range_dos(), at, n, 0) :
            range_lock(&f->ranges, esdi, range_dos(), at, n, 0);
        if (k == E_LOCK)
            k = refused(0);
        break;
    }
    case 0x0C: case 0xA3: {         /* free space (16-bit counts); in sectors (FreeDOS's extension) */
        u32 d = peek8(V(esdi)) - 'A', spc, bps = 512, total, fr;
        if (fsd) {
            fsd_job_init(&j, JOB_SPACE, IFS_DOS);
            j.arg[0] = d;
            if (fsd_job(r, &j))
                return 1;
            k = j.k;
            spc = j.out[0];
            bps = j.out[1];
            total = j.out[2];
            fr = j.out[3];
        } else {
            struct vol *v = kfs_vol(d);
            if (v->none)
                k = kfs_none_err(v);
            else
                op_space(v, &spc, &total, &fr);
        }
        if (k)
            break;
        if (fn == 0x0C) {
            space16(spc, bps, total, fr, r);
            break;
        }
        total *= spc;
        fr *= spc;
        SET16(r->eax, total >> 16);
        SET16(r->ebx, total);
        SET16(r->ecx, fr >> 16);
        SET16(r->edx, fr);
        SET16(r->esi, bps);
        break;
    }
    case 0x21: {                    /* seek from the end: CX:DX */
        u32 size = 0;
        if (fsd)
            ifs_size(h, &size);
        else
            size = f->size;
        u32 np = size + ((r->ecx & 0xFFFF) << 16 | (r->edx & 0xFFFF));
        poke32(V(esdi + 0x15), np);
        poke32(V(esdi + 0x11), size);
        SET16(r->eax, np);
        SET16(r->edx, np >> 16);
        break;
    }
    }
    /* A drive's error (13h to 1Fh: no disc, another disc, a bad one) is
     * what the program sees after INT 24h's "fail": no file for a search,
     * access denied for the rest (Windows 98 SE, CDSWAPD) */
    if (fsd && k >= 0x13 && k <= 0x1F)
        k = fn == 0x1B || fn == 0x1C ? E_NOMORE : E_ACC;
    ret_cf(r, k);
    return 1;
}

static int int2f(struct regs *r)
{
    u8 ah = (u8)(r->eax >> 8);
    if (ah == 0x11 && boot.sda_seg) {
        int k;
        if (!fsd_used)
            return redirector(r);
        if (fsd_flushed(r, &k))
            return k;
        struct regs in = *r;
        fsd_flush_begin(0);
        k = redirector(r);
        return fsd_flush_end(r, &in, k);
    }
    if (ah != 0x15 || !(r->eflags & EFL_VM))
        return 0;
    int m = mscdex(r);
    if (m == 1) {                   /* answered: back to the caller of INT 2Fh, with the carry flag of the answer */
        u32 st = LIN(r->ss, r->esp);
        poke16(V(st + 4), (u16)((peek16(V(st + 4)) & ~1u) | (r->eflags & EFL_CF)));
        v86_iret(r);
    }
    return m != 0;                  /* 2: given up for a read (kio.c), another VM runs */
}

/* INT 2Fh from V86 (the redirector, MSCDEX): a call that waits for the
 * disk gives the VM up and is made again (kio.c); the hook's stub is
 * where it traps, so the VM simply runs it again */
int kfs_int2f(struct regs *r)
{
    if (!(r->eflags & EFL_VM) || kio_ctx.kind)
        return int2f(r);
    kio_ctx.kind = KIO_VMK;
    kio_ctx.rewind = 0;
    kio_ctx.eax = r->eax;
    int k = int2f(r);
    kio_ctx.kind = KIO_NONE;
    return k;
}

/* DOS file handle h of the current program: its SFT entry (linear), 0 if
 * it is not open */
COLD u32 kfs_lfn_sft(u32 h)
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
COLD int kfs_lfn_file(u32 sft, struct dirent *e, u32 *serial, u32 *index, u32 *ih)
{
    struct fnode *f = sft_node(sft);
    if (f) {
        struct vol *v = &vols[f->vol];
        if (fat_get_dirent(v, &f->pos, e))
            memset(e, 0, sizeof *e);
        e->attr = f->attr;
        node_entry(f, e);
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

/* INT 21h AH=57h (al) for the file or device of an SFT entry: 0, DOS's
 * error, or -1 for a file of DOS's. *dt: date << 16 | time. A handle that
 * only reads may set them too, as in Windows 98 SE. */
COLD int kfs_dos_times(u32 sft, u32 al, u32 *dt, u32 *ms)
{
    struct fnode *f = sft_node(sft);
    u32 h = f ? 0 : sft_ifs(sft);
    int k;
    if (!f && !h) {
        if (!(peek16(V(sft + 5)) & 0x80))
            return -1;
        if (al >= 6)
            return E_BADFN;
        if (al == 1) {
            poke32(V(sft + 0x0D), *dt);
            return KFS_DEV_SET;
        }
        if (al & 1)
            return 0;
        if (!(*dt = peek32(V(sft + 0x0D)))) {       /* now, until a program sets it */
            u16 date, time;
            fat_stamp(&date, &time);
            *dt = (u32)date << 16 | time;
        }
        if (al == 4)
            *dt &= 0xFFFF0000u;
        return 0;
    }
    if (al & 1) {
        if ((k = dos_time_ok(al, dt, ms)) != 0)
            return k;
        if (f)
            k = node_set_time(f, al, *dt, *ms);
        else if ((k = ifs_set_time(h, al, *dt, *ms)) == E_BADFN && al == FT_WRITTEN)
            k = 0;                  /* a CD's file: it stays what it is, and no error */
        if (!k && f && al == FT_USED)
            poke8(V(sft + SFT_KEEP_USED), 1);
        return k;
    }
    if (!f)
        return ifs_get_time(h, al, dt, ms);
    node_get_time(f, al, dt, ms);
    return 0;
}

/* DOS's current directory of drive d ("X:\DIR"), linear; 0 if none */
u32 kfs_lfn_cds(u32 d) { return cds_lin && d < ncds ? cds_lin + d * 0x58 : 0; }
u32 kfs_lfn_curdrive(void) { return boot.sda_seg ? peek8(V(sda() + 0x16)) : 2; }
