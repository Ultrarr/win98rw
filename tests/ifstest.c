/* IFSTEST.VXD, the C part: a small read-mostly file system driver on the
 * DDK's FSD interface, and the ring-0 checks (tests/ifstest.asm).
 *
 * The volume format is our own (scripts/mkimages.sh writes it into a
 * partition of type 7Fh of build/ifs.img): sector 0 of the partition holds
 * "W98RWIFS", the number of entries and the first sector no file has
 * yet; 64-byte entries follow from sector 1: the name (ASCII, up to 35
 * characters; empty: a deleted entry), the 8.3 alias if the name is not
 * one, the attributes, the parent (0 the root, else the directory's entry
 * number + 1), the sectors the file may fill, the first sector, the size
 * and the DOS time stamp. A new file gets 16 sectors after the last
 * file's; its size grows and shrinks within them (a longer write is
 * short, then fails with ERROR_DISK_FULL). Deleted files leave their
 * sectors unused. Files are created, deleted and renamed, directories made
 * and removed; the directory goes back to the disk at once.
 *
 * IFSSTAT.TXT in the root is not in the directory: it reads as
 * "F=nn S=nn\r\n", the files (not itself) and searches open on the FSD,
 * so that programs can see what their ends released.
 *
 * Locked byte ranges and share modes are kept with IFSMgr's services
 * (IFSMgr_LockFile and the others), as a real FSD does.
 *
 * The FSD reads and writes its sectors with IOS_SendCommand on the
 * volume's VRP, as a real FSD does; name matching is IFSMgr_MetaMatch's.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma GCC diagnostic ignored "-Waddress-of-packed-member"
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef unsigned long long u64;
#define PK __attribute__((packed))

struct PK ioreq {
    u32 length;
    u8 flags, user;
    u16 sfn;
    u32 pid, ppath, aux1, data;
    u16 options;
    short error;
    u32 rh, fh, pos, aux2, aux3, pev;
    u32 fsd[16];
};
struct hndlfunc { u32 read, write, misc; };
struct PK hndlmisc { u16 version; u8 revision, size; u32 fn[8]; };
struct PK volfunc { u16 version; u8 revision, size; u32 fn[15]; };
struct PK vrp {
    u32 demand_flags, event_flags;
    u16 max_sgd, max_req_size;
    u32 delta_to_ior, block_size, fsd_hvol, fsd_entry, device_handle;
    u32 partition_offset, next_vrp, logical_handle, res;
};
struct PK ior {
    u32 next;
    u16 func, status;
    u32 flags, callback;
    u32 start_addr[2];
    u32 xfer_count, buffer_ptr;
    u32 private_client, private_ios, private_port;
    u32 ureq[5];
    u32 req_req_handle, req_vol_handle, sgd_lin_phys;
    u8 num_sgds, vol_designtr;
    u16 ios_private_1;
    u32 res2[2];
};
struct PK w32find {
    u32 attr;
    u32 ctime[2], atime[2], wtime[2];
    u32 size_hi, size_lo, r0, r1;
    u16 name[260], alt[14];
};
struct PK byhandle {
    u32 attr, ctime[2], atime[2], wtime[2], serial, size_hi, size_lo, links, idx_hi, idx_lo;
};
struct PK dent {
    char name[36];
    char alt[13];
    u8 attr, parent, cap;
    u32 start, size, datetime;
};
_Static_assert(sizeof(struct dent) == 64, "entry");
struct rr { u32 eax, ebx, ecx, edx, esi, edi, cf; };

/* ifstest.asm */
void dbg(const char *s);
u32 ifs_register_mount(u32 fn, u32 ver, u32 type);
void *ifs_get_heap(u32 n);
void ifs_ret_heap(void *p);
u64 ifs_dos_to_win32(u32 dt);
u32 ifs_meta_match(const u16 *pat, const u16 *name, u32 sem);
struct PK fmode { u32 uid, cookie0, cookie1; u16 mode, attr; };
typedef u32 rlist;                  /* a file's locked ranges: the list is IFSMgr's */
u32 ifs_conflict(u32 hard, const struct fmode *want, int (*next)(struct fmode *, u32), u32 cookie);
u32 ifs_lock(rlist *l, u32 lo, u32 n, u32 owner, u32 inst, u32 how);
u32 ifs_unlock(rlist *l, u32 lo, u32 n, u32 owner, u32 inst, u32 how);
u32 ifs_remove_locks(rlist *l, u32 owner, u32 inst);
u32 ifs_check_locks(rlist l, u32 lo, u32 n, u32 owner, u32 inst, u32 op);
u32 ifs_count_locks(rlist l, u32 inst);
u32 ifs_reassign_locks(rlist l, u32 was, u32 now);
u32 ifs_unassign_locks(rlist l);
void ifs_get_version(struct rr *r);
void ifs_ring0_io(struct rr *r);
void ifs_dos_time(struct rr *r);
void ios_send_command(struct rr *r);
void vc_get_version(struct rr *r);
void vc_register(struct rr *r);
void vc_find_block(struct rr *r);
void vc_free_block(struct rr *r);
void vc_unhold(struct rr *r);
void vc_discard(void);

#define IFSMGRVERSION 0x22
#define IFS_VERSION 0x030A
#define IFS_REVISION 0x10
#define FILE_FLAG_KEEP_CASE 0x10000000u
#define UFLG_META 1
#define UFLG_NT 2
#define E_FNF 2
#define E_PNF 3
#define E_ACC 5
#define E_NOMORE 18
#define E_SHARE 0x20
#define E_LOCK 0x21
#define E_EXISTS 0x50
#define E_FULL 0x70
#define VOL_SECTORS (2048 - 63)
#define NEW_CAP 16
#define STAT_ENT 0xFFFFu

void *memset(void *d, int c, u32 n)
{
    u8 *p = d;
    while (n--)
        *p++ = (u8)c;
    return d;
}
void *memcpy(void *d, const void *s, u32 n)
{
    u8 *p = d;
    const u8 *q = s;
    while (n--)
        *p++ = *q++;
    return d;
}

static char hex(u32 v) { return (char)(v < 10 ? '0' + v : 'A' + v - 10); }
static void dbgn(const char *s, u32 v)
{
    char b[80];
    u32 i = 0;
    while (*s && i < 60)
        b[i++] = *s++;
    for (int k = 28; k >= 0; k -= 4)
        b[i++] = hex((v >> k) & 15);
    b[i++] = '\r';
    b[i++] = '\n';
    b[i] = 0;
    dbg(b);
}

/* ------------------------------------------------------------ the volume */

#define MAX_ENT 32
static struct vol {
    struct vrp *vrp;
    u32 drive, n, next;
    struct dent e[MAX_ENT];
} vol;
static u32 open_files, open_finds;  /* what IFSSTAT.TXT tells */
static u8 nopen[MAX_ENT];           /* each entry's open files */
static rlist ranges[MAX_ENT];       /* each entry's locked ranges */
static int mounted;
static u8 *iop;                     /* one request packet: VRP_max_req_size bytes */

static int sectors(u32 lba, u32 n, void *buf, int write)
{
    struct ior *r = (struct ior *)(iop + vol.vrp->delta_to_ior);
    memset(iop, 0, vol.vrp->max_req_size);
    r->func = (u16)write;
    r->flags = 0x00000400u | 0x00000100u | 0x00080000u;    /* VERSION_002, SYNC_COMMAND, LOGICAL_START_SECTOR */
    if (!mounted)
        r->flags |= 8;              /* BYPASS_VOLTRK: no volume yet for VOLTRACK to verify (an empty CD-ROM drive) */
    r->start_addr[0] = lba;
    r->xfer_count = n;
    r->buffer_ptr = (u32)buf;
    r->req_vol_handle = (u32)vol.vrp;
    r->vol_designtr = (u8)vol.drive;
    struct rr c = { 0, 0, 0, 0, (u32)r, vol.vrp->device_handle, 0 };
    ios_send_command(&c);
    return r->status ? -1 : 0;
}

static u8 sec[512];

static u16 up(u16 c) { return c >= 'a' && c <= 'z' ? (u16)(c - 32) : c; }

/* a path element (Unicode, upper case, n characters) is entry e's name */
static int named(const struct dent *e, const u16 *s, u32 n)
{
    for (int k = 0; k < 2; k++) {
        const char *nm = k ? e->alt : e->name;
        u32 i = 0;
        while (i < n && nm[i] && up((u8)nm[i]) == up(s[i]))
            i++;
        if (i == n && !nm[i] && n)
            return 1;
    }
    return 0;
}

/* the entry (index + 1) of the path's first `upto` elements; 0 the root,
 * -1 if not found */
static int walk(const u8 *pp, u32 upto)
{
    u32 total = *(const u16 *)pp, off = 4, dir = 0;
    while (off < total && off < upto) {
        u32 len = *(const u16 *)(pp + off);
        const u16 *s = (const u16 *)(pp + off + 2);
        u32 i = 0;
        while (i < vol.n && !(vol.e[i].name[0] && vol.e[i].parent == dir && named(&vol.e[i], s, (len - 2) / 2)))
            i++;
        if (i == vol.n)
            return -1;
        dir = i + 1;
        off += len;
    }
    return (int)dir;
}

/* the header and the directory back to the disk */
static int dir_flush(void)
{
    if (sectors(0, 1, sec, 0))
        return -1;
    *(u32 *)(sec + 8) = vol.n;
    *(u32 *)(sec + 12) = vol.next;
    if (sectors(0, 1, sec, 1))
        return -1;
    return sectors(1, (vol.n * 64 + 511) / 512, vol.e, 1);
}

static u32 cap_of(const struct dent *e) { return e->cap ? e->cap : (e->size + 511) / 512; }

/* the last element of a parsed path: its offset, 0 for the root */
static u32 last_elem(const u8 *pp)
{
    u32 last = *(const u16 *)(pp + 2);
    return last < *(const u16 *)pp ? last : 0;
}

static int is_stat(const u8 *pp)
{
    static const char nm[] = "IFSSTAT.TXT";
    u32 off = last_elem(pp);
    if (off != 4 || *(const u16 *)(pp + off) != 2 + 2 * (sizeof nm - 1))
        return 0;
    const u16 *s = (const u16 *)(pp + off + 2);
    for (u32 i = 0; i < sizeof nm - 1; i++)
        if (up(s[i]) != (u8)nm[i])
            return 0;
    return 1;
}

/* a name (Unicode, n characters) and its 8.3 alias in a new entry e of
 * directory dir: 0, or a DOS error */
static int set_name(struct dent *e, const u16 *s, u32 n, u32 dir)
{
    if (!n || n > 35)
        return E_ACC;
    u32 dot = n, lower = 0, bad = 0;
    for (u32 i = 0; i < n; i++) {
        if (s[i] >= 0x80)
            return E_ACC;
        e->name[i] = (char)s[i];
        if (s[i] == '.') {
            if (dot != n)
                bad = 1;
            dot = i;
        }
        lower |= s[i] >= 'a' && s[i] <= 'z';
        bad |= s[i] == ' ' || s[i] == '+' || s[i] == ',' || s[i] == ';' || s[i] == '=' || s[i] == '[' || s[i] == ']';
    }
    e->name[n] = 0;
    memset(e->alt, 0, sizeof e->alt);
    u32 ext = dot < n ? n - dot - 1 : 0;
    if (!bad && dot >= 1 && dot <= 8 && ext <= 3) {
        if (lower)                  /* 8.3 but for its case: the alias in upper case */
            for (u32 i = 0; i < n; i++)
                e->alt[i] = (char)up(s[i]);
        return 0;
    }
    /* a long name: the first six characters that may be in an alias, ~k
     * and the first three of its extension, the lowest k free */
    char base[8];
    u32 b = 0;
    for (u32 i = 0; i < (dot < n ? dot : n) && b < 6; i++)
        if (s[i] != ' ' && s[i] != '.' && s[i] != '+' && s[i] != ',' && s[i] != ';' && s[i] != '=' && s[i] != '[' && s[i] != ']')
            base[b++] = (char)up(s[i]);
    if (!b)
        base[b++] = '_';
    for (u32 k = 1; k < 10; k++) {
        char a[13];
        u32 j = 0;
        for (u32 i = 0; i < b; i++)
            a[j++] = base[i];
        a[j++] = '~';
        a[j++] = (char)('0' + k);
        if (ext) {
            a[j++] = '.';
            for (u32 i = dot + 1; i < n && i < dot + 4; i++)
                a[j++] = (char)up(s[i]);
        }
        a[j] = 0;
        u16 au[13];
        for (u32 i = 0; i <= j; i++)
            au[i] = (u8)a[i];
        u32 i = 0;
        while (i < vol.n && !(vol.e[i].name[0] && vol.e[i].parent == dir && named(&vol.e[i], au, j)))
            i++;
        if (i == vol.n) {
            memcpy(e->alt, a, j + 1);
            return 0;
        }
    }
    return E_ACC;
}

/* a new entry for the path's last element in its directory, named as the
 * caller wrote it (ir_uFName): the entry, or -1 with the error in *err */
static int make_entry(const u8 *pp, const u16 *uname, u8 attr, u32 datetime, int *err)
{
    u32 off = last_elem(pp);
    int dir = walk(pp, off ? off : 0xFFFF);
    if (!off || dir < 0 || (dir && !(vol.e[dir - 1].attr & 0x10))) {
        *err = E_PNF;
        return -1;
    }
    u32 i = 0;
    while (i < vol.n && vol.e[i].name[0])
        i++;
    if (i == MAX_ENT) {
        *err = E_ACC;               /* the directory is full */
        return -1;
    }
    struct dent ne;
    memset(&ne, 0, sizeof ne);
    u32 un = 0, en = (*(const u16 *)(pp + off) - 2) / 2;
    while (uname && uname[un])
        un++;
    if (un != en)
        uname = (const u16 *)(pp + off + 2);     /* not the same element: the parsed one */
    if ((*err = set_name(&ne, uname, en, (u32)dir)) != 0)
        return -1;
    ne.attr = attr;
    ne.parent = (u8)dir;
    ne.datetime = datetime;
    if (!(attr & 0x10) && vol.next + NEW_CAP <= VOL_SECTORS) {
        ne.start = vol.next;
        ne.cap = NEW_CAP;
        vol.next += NEW_CAP;
    }
    vol.e[i] = ne;
    if (i == vol.n)
        vol.n++;
    if (dir_flush()) {
        *err = 0x1D;
        return -1;
    }
    return (int)i;
}

/* ------------------------------------------------------- handle functions */

struct fil { u32 ent; u16 mode; struct fil *next; };
static struct fil *fils;            /* the open files, but IFSSTAT.TXT */
struct srch { u32 dir, next, attr; u16 pat[64]; };

static int fail(struct ioreq *ir, int e) { ir->error = (short)e; return e; }

#define STAT_LEN 11
#define LOCKF_WR 0
#define LOCKF_RD 1
#define LOCKF_NW 2

static int f_read(struct ioreq *ir)
{
    struct fil *f = (struct fil *)ir->fh;
    if (f->ent == STAT_ENT) {
        char t[STAT_LEN] = { 'F', '=', 0, 0, ' ', 'S', '=', 0, 0, '\r', '\n' };
        u32 fc = open_files > 99 ? 99 : open_files, sc = open_finds > 99 ? 99 : open_finds;
        t[2] = (char)('0' + fc / 10), t[3] = (char)('0' + fc % 10);
        t[7] = (char)('0' + sc / 10), t[8] = (char)('0' + sc % 10);
        u32 n = ir->pos >= STAT_LEN ? 0 : STAT_LEN - ir->pos;
        if (n > ir->length)
            n = ir->length;
        memcpy((u8 *)ir->data, t + ir->pos, n);
        ir->length = n;
        ir->pos += n;
        return 0;
    }
    struct dent *e = &vol.e[f->ent];
    u32 pos = ir->pos, n = ir->length, done = 0;
    if (pos >= e->size)
        n = 0;
    else if (n > e->size - pos)
        n = e->size - pos;
    if (n && ifs_check_locks(ranges[f->ent], pos, n, ir->pid, ir->fh, LOCKF_RD))
        return fail(ir, E_LOCK);
    while (done < n) {
        u32 s = (pos + done) / 512, o = (pos + done) % 512, k = 512 - o;
        if (k > n - done)
            k = n - done;
        if (sectors(e->start + s, 1, sec, 0))
            return fail(ir, 0x1E);
        memcpy((u8 *)ir->data + done, sec + o, k);
        done += k;
    }
    ir->length = done;
    ir->pos = pos + done;
    return 0;
}

static int f_write(struct ioreq *ir)
{
    struct fil *f = (struct fil *)ir->fh;
    if (f->ent == STAT_ENT)
        return fail(ir, E_ACC);
    struct dent *e = &vol.e[f->ent];
    u32 pos = ir->pos, n = ir->length, done = 0, room = cap_of(e) * 512;
    u32 lo = n || pos < e->size ? pos : e->size, len = n ? n : pos < e->size ? e->size - pos : pos - e->size;
    if (ifs_check_locks(ranges[f->ent], lo, len, ir->pid, ir->fh, LOCKF_WR))
        return fail(ir, E_LOCK);
    if (!n) {                       /* the end of the file at pos */
        if (pos > room)
            return fail(ir, E_FULL);
        if (pos != e->size) {
            e->size = pos;
            if (dir_flush())
                return fail(ir, 0x1D);
        }
        return 0;
    }
    if (pos >= room)
        return fail(ir, E_FULL);
    if (n > room - pos)
        n = room - pos;             /* as much as fits */
    while (done < n) {
        u32 s = (pos + done) / 512, o = (pos + done) % 512, k = 512 - o;
        if (k > n - done)
            k = n - done;
        if (sectors(e->start + s, 1, sec, 0))
            return fail(ir, 0x1D);
        memcpy(sec + o, (const u8 *)ir->data + done, k);
        if (sectors(e->start + s, 1, sec, 1))
            return fail(ir, 0x1D);
        done += k;
    }
    ir->length = done;
    ir->pos = pos + done;
    if (pos + done > e->size) {
        e->size = pos + done;
        if (dir_flush())
            return fail(ir, 0x1D);
    }
    return 0;
}

static int f_seek(struct ioreq *ir)
{
    struct fil *f = (struct fil *)ir->fh;
    u32 size = f->ent == STAT_ENT ? STAT_LEN : vol.e[f->ent].size;
    ir->pos = ir->flags == 2 ? size + ir->pos : ir->pos;
    return 0;
}

static int f_lock(struct ioreq *ir)
{
    struct fil *f = (struct fil *)ir->fh;
    if (f->ent == STAT_ENT)
        return fail(ir, 1);
    return fail(ir, (int)(ir->flags ? ifs_unlock : ifs_lock)(&ranges[f->ent], ir->pos, ir->aux2, ir->pid, ir->fh, ir->options));
}

static int f_close(struct ioreq *ir)
{
    struct fil *f = (struct fil *)ir->fh;
    if (ir->flags == 1 && f->ent != STAT_ENT)   /* CLOSE_FOR_PROCESS */
        ifs_remove_locks(&ranges[f->ent], ir->pid, ir->fh);
    if (ir->flags == 2) {           /* CLOSE_FINAL */
        if (f->ent != STAT_ENT && open_files) {
            open_files--;
            nopen[f->ent]--;
            ifs_remove_locks(&ranges[f->ent], 0, ir->fh);
            for (struct fil **p = &fils; *p; p = &(*p)->next)
                if (*p == f) {
                    *p = f->next;
                    break;
                }
        }
        ifs_ret_heap(f);
    }
    return 0;
}

static int f_ok(struct ioreq *ir) { (void)ir; return 0; }

static int f_times(struct ioreq *ir)
{
    u32 k = ((struct fil *)ir->fh)->ent;
    if (k == STAT_ENT) {
        ir->aux2 = 0;
        return 0;
    }
    struct dent *e = &vol.e[k];
    if (ir->flags == 0)
        ir->aux2 = e->datetime;     /* dt_time low, dt_date high, as ours */
    else if (ir->flags == 1 && e->datetime != ir->aux2) {
        e->datetime = ir->aux2;
        if (dir_flush())
            return fail(ir, 0x1D);
    }
    return 0;
}

static void ft(u32 *dst, u32 dt)
{
    u64 t = ifs_dos_to_win32(dt);
    dst[0] = (u32)t;
    dst[1] = (u32)(t >> 32);
}

static int f_enum(struct ioreq *ir)
{
    struct fil *f = (struct fil *)ir->fh;
    if (ir->flags != 0)             /* ENUMH_GETFILEINFO only */
        return fail(ir, 1);
    struct byhandle *b = (struct byhandle *)ir->data;
    memset(b, 0, sizeof *b);
    if (f->ent == STAT_ENT) {
        b->attr = 0x20;
        b->size_lo = STAT_LEN;
        b->links = 1;
        b->idx_lo = STAT_ENT;
        return 0;
    }
    struct dent *e = &vol.e[f->ent];
    b->attr = e->attr;
    ft(b->wtime, e->datetime);
    b->ctime[0] = b->atime[0] = b->wtime[0];
    b->ctime[1] = b->atime[1] = b->wtime[1];
    b->serial = 0x1F5;
    b->size_lo = e->size;
    b->links = 1;
    b->idx_lo = f->ent;
    return 0;
}

static const struct hndlmisc file_misc = {
    IFS_VERSION, IFS_REVISION, 8,
    { (u32)f_seek, (u32)f_close, (u32)f_ok, (u32)f_lock, (u32)f_times, 0, 0, (u32)f_enum },
};

static int attr_ok(u32 want, u32 have)
{
    u32 mm = (want >> 8) & 0x3F;
    if (((mm & have) ^ mm) & 0x3F)
        return 0;
    if ((have & 0x08) && !(want & 0x08))
        return 0;
    return !(have & 0x16 & ~want);
}

static void fill_find(struct w32find *fd, const struct dent *e)
{
    memset(fd, 0, sizeof *fd);
    fd->attr = e->attr;
    ft(fd->wtime, e->datetime);
    fd->ctime[0] = fd->atime[0] = fd->wtime[0];
    fd->ctime[1] = fd->atime[1] = fd->wtime[1];
    fd->size_lo = e->size;
    for (u32 i = 0; i < 35 && e->name[i]; i++)
        fd->name[i] = (u8)e->name[i];
    for (u32 i = 0; i < 12 && e->alt[i]; i++)
        fd->alt[i] = (u8)e->alt[i];
}

static int find_next(struct ioreq *ir)
{
    struct srch *s = (struct srch *)ir->fh;
    while (s->next < vol.n) {
        struct dent *e = &vol.e[s->next++];
        if (!e->name[0] || e->parent != s->dir || !attr_ok(s->attr, e->attr))
            continue;
        u16 nm[40], al[14];
        u32 i = 0;
        for (; i < 35 && e->name[i]; i++)
            nm[i] = up((u8)e->name[i]);
        nm[i] = 0;
        for (i = 0; i < 12 && e->alt[i]; i++)
            al[i] = up((u8)e->alt[i]);
        al[i] = 0;
        if (ifs_meta_match(s->pat, nm, UFLG_NT | UFLG_META) || (al[0] && ifs_meta_match(s->pat, al, UFLG_NT | UFLG_META))) {
            fill_find((struct w32find *)ir->data, e);
            return 0;
        }
    }
    return fail(ir, E_NOMORE);
}

static int find_close(struct ioreq *ir)
{
    if (open_finds)
        open_finds--;
    ifs_ret_heap((void *)ir->fh);
    return 0;
}

static const struct hndlmisc find_misc = {
    IFS_VERSION, IFS_REVISION, 8,
    { 0, (u32)find_close, 0, 0, 0, 0, 0, 0 },
};

/* ------------------------------------------------------- volume functions */

/* the opens of a file, one after the other, for IFSMgr_CheckAccessConflict */
struct walk { u32 ent; struct fil *at; };
static int next_mode(struct fmode *m, u32 cookie)
{
    struct walk *w = (struct walk *)cookie;
    while (w->at && w->at->ent != w->ent)
        w->at = w->at->next;
    if (!w->at)
        return 0;
    m->mode = w->at->mode;
    m->attr = vol.e[w->ent].attr;
    w->at = w->at->next;
    return 1;
}

static int v_open(struct ioreq *ir)
{
    const u8 *pp = (const u8 *)ir->ppath;
    u32 act = ir->options & 0xFF, taken = 1;    /* ACTION_OPENED */
    struct hndlfunc *h = (struct hndlfunc *)ir->aux1;
    if (is_stat(pp)) {
        if (ir->flags & 3)
            return fail(ir, E_ACC);
        struct fil *f = ifs_get_heap(sizeof *f);
        if (!f)
            return fail(ir, 8);
        f->ent = STAT_ENT;
        h->read = (u32)f_read;
        h->write = (u32)f_write;
        h->misc = (u32)&file_misc;
        ir->fh = (u32)f;
        ir->pos = STAT_LEN;
        ir->length = 0x20;
        ir->aux2 = 0;
        ir->options = 1;
        return 0;
    }
    int k = walk(pp, 0xFFFF);
    if (k < 0) {
        if (walk(pp, *(const u16 *)(pp + 2)) < 0)
            return fail(ir, E_PNF);
        if (!(act & 0x10))
            return fail(ir, E_FNF);
        int err;
        if ((k = make_entry(pp, (const u16 *)ir->aux2, (u8)((ir->length & 0x27) | 0x20), 0, &err)) < 0)
            return fail(ir, err);
        k++;
        taken = 2;                  /* ACTION_CREATED */
    } else {
        if (!k || (vol.e[k - 1].attr & 0x18))
            return fail(ir, E_ACC);
        if (!(act & 0x0F))
            return fail(ir, E_EXISTS);
        if ((ir->flags & 3) && (vol.e[k - 1].attr & 0x01))
            return fail(ir, E_ACC);     /* read-only */
        struct fmode want = { 0, 0, 0, ir->flags, vol.e[k - 1].attr };
        struct walk w = { (u32)k - 1, fils };
        if (ifs_conflict(0, &want, next_mode, (u32)&w))
            return fail(ir, E_SHARE);
        if ((act & 0x0F) == 2) {        /* replace: empty again */
            vol.e[k - 1].size = 0;
            if (dir_flush())
                return fail(ir, 0x1D);
            taken = 3;              /* ACTION_REPLACED */
        }
    }
    struct fil *f = ifs_get_heap(sizeof *f);
    if (!f)
        return fail(ir, 8);
    struct dent *e = &vol.e[k - 1];
    f->ent = (u32)k - 1;
    f->mode = ir->flags;
    f->next = fils;
    fils = f;
    h->read = (u32)f_read;
    h->write = (u32)f_write;
    h->misc = (u32)&file_misc;
    ir->fh = (u32)f;
    ir->pos = e->size;
    ir->length = e->attr;
    ir->aux2 = e->datetime;
    ir->options = (u16)taken;
    open_files++;
    nopen[k - 1]++;
    return 0;
}

static int v_findopen(struct ioreq *ir)
{
    const u8 *pp = (const u8 *)ir->ppath;
    u32 last = *(const u16 *)(pp + 2), total = *(const u16 *)pp;
    int dir = walk(pp, last);
    if (dir < 0 || (dir && !(vol.e[dir - 1].attr & 0x10)))
        return fail(ir, E_PNF);
    struct srch *s = ifs_get_heap(sizeof *s);
    if (!s)
        return fail(ir, 8);
    memset(s, 0, sizeof *s);
    s->dir = (u32)dir;
    s->attr = ir->length & 0xFFFF;
    if (last < total) {
        u32 n = (*(const u16 *)(pp + last) - 2) / 2;
        if (n > 63)
            n = 63;
        memcpy(s->pat, pp + last + 2, 2 * n);
    } else
        s->pat[0] = '*';
    struct hndlfunc *h = (struct hndlfunc *)ir->aux1;
    h->read = (u32)find_next;
    h->write = 0;
    h->misc = (u32)&find_misc;
    ir->fh = (u32)s;
    if (find_next(ir)) {
        ifs_ret_heap(s);
        return fail(ir, E_FNF);
    }
    open_finds++;
    return 0;
}

static int v_attrib(struct ioreq *ir)
{
    int k = walk((const u8 *)ir->ppath, 0xFFFF);
    if (k <= 0)
        return fail(ir, E_FNF);
    struct dent *e = &vol.e[k - 1];
    if (ir->flags == 0) {           /* GET_ATTRIBUTES */
        ir->length = e->attr;
        return 0;
    }
    if (ir->flags == 1) {           /* SET_ATTRIBUTES */
        e->attr = (u8)((e->attr & 0x18) | (ir->length & 0x27));
        return dir_flush() ? fail(ir, 0x1D) : 0;
    }
    return fail(ir, 1);
}

static int has_children(u32 dir)
{
    for (u32 i = 0; i < vol.n; i++)
        if (vol.e[i].name[0] && vol.e[i].parent == dir)
            return 1;
    return 0;
}

static int v_dir(struct ioreq *ir)
{
    const u8 *pp = (const u8 *)ir->ppath;
    int k = is_stat(pp) ? -1 : walk(pp, 0xFFFF);
    if (ir->flags == 2)             /* CHECK_DIR */
        return k == 0 || (k > 0 && (vol.e[k - 1].attr & 0x10)) ? 0 : fail(ir, E_PNF);
    if (ir->flags == 0) {           /* CREATE_DIR */
        if (k >= 0 || is_stat(pp))
            return fail(ir, E_ACC);
        int err;
        return make_entry(pp, (const u16 *)ir->aux2, 0x10, 0, &err) < 0 ? fail(ir, err) : 0;
    }
    if (ir->flags == 1) {           /* DELETE_DIR */
        if (k < 0)
            return fail(ir, walk(pp, *(const u16 *)(pp + 2)) < 0 ? E_PNF : E_FNF);
        if (!k || !(vol.e[k - 1].attr & 0x10) || has_children((u32)k))
            return fail(ir, E_ACC);
        vol.e[k - 1].name[0] = 0;
        return dir_flush() ? fail(ir, 0x1D) : 0;
    }
    return fail(ir, 1);
}

static int v_delete(struct ioreq *ir)
{
    const u8 *pp = (const u8 *)ir->ppath;
    if (ir->length & 0x80000000u)   /* FILE_FLAG_WILDCARDS: one file at a time here */
        return fail(ir, E_FNF);
    int k = is_stat(pp) ? 0 : walk(pp, 0xFFFF);
    if (k < 0)
        return fail(ir, walk(pp, *(const u16 *)(pp + 2)) < 0 ? E_PNF : E_FNF);
    struct dent *e = k ? &vol.e[k - 1] : (struct dent *)0;
    if (!e || (e->attr & 0x19))     /* a directory, the label, read-only */
        return fail(ir, E_ACC);
    if (nopen[k - 1])
        return fail(ir, E_SHARE);
    e->name[0] = 0;
    return dir_flush() ? fail(ir, 0x1D) : 0;
}

static int v_rename(struct ioreq *ir)
{
    const u8 *pp = (const u8 *)ir->ppath, *p2 = (const u8 *)ir->aux1;
    if ((ir->length | ir->pos) & 0x80000000u)
        return fail(ir, E_FNF);
    int k = is_stat(pp) ? 0 : walk(pp, 0xFFFF);
    if (k < 0)
        return fail(ir, walk(pp, *(const u16 *)(pp + 2)) < 0 ? E_PNF : E_FNF);
    if (!k || (vol.e[k - 1].attr & 0x08) || is_stat(p2))
        return fail(ir, E_ACC);
    if (nopen[k - 1])
        return fail(ir, E_SHARE);
    u32 off = last_elem(p2);
    int dir = walk(p2, off ? off : 0xFFFF);
    if (!off || dir < 0 || (dir && !(vol.e[dir - 1].attr & 0x10)))
        return fail(ir, E_PNF);
    int t = walk(p2, 0xFFFF);
    if (t > 0 && t != k)
        return fail(ir, E_ACC);     /* the new name is taken */
    for (int d = dir; d; d = vol.e[d - 1].parent)
        if (d == k)
            return fail(ir, E_ACC); /* a directory into itself */
    struct dent *e = &vol.e[k - 1], old = *e;
    e->name[0] = 0;                 /* not in the way of its own alias */
    int err = set_name(e, (const u16 *)(p2 + off + 2), (*(const u16 *)(p2 + off) - 2) / 2, (u32)dir);
    if (err) {
        *e = old;
        return fail(ir, err);
    }
    e->parent = (u8)dir;
    return dir_flush() ? fail(ir, 0x1D) : 0;
}

static int v_diskinfo(struct ioreq *ir)
{
    ir->length = 512;
    ir->pos = VOL_SECTORS;
    ir->options = 1;
    ir->aux2 = VOL_SECTORS - vol.next;
    return 0;
}

static int v_nofunc(struct ioreq *ir) { return fail(ir, 1); }

static const struct volfunc volfuncs = {
    IFS_VERSION, IFS_REVISION, 15,
    { (u32)v_delete, (u32)v_dir, (u32)v_attrib, (u32)f_ok, (u32)v_diskinfo, (u32)v_open, (u32)v_rename,
      (u32)v_nofunc, (u32)v_nofunc, (u32)v_nofunc, (u32)v_nofunc, (u32)v_nofunc, (u32)v_nofunc,
      (u32)v_findopen, (u32)v_nofunc },
};

/* FS_MountVolume: IR_FSD_MOUNT for a volume of ours */
static int mount(struct ioreq *ir)
{
    if (ir->flags != 0)
        return fail(ir, 1);
    if (mounted)
        return fail(ir, 1);
    struct vrp *v = (struct vrp *)ir->aux1;
    if (!v || v->max_req_size < v->delta_to_ior + sizeof(struct ior))
        return fail(ir, 1);
    if (!iop && !(iop = ifs_get_heap(v->max_req_size)))
        return fail(ir, 8);
    vol.vrp = v;
    vol.drive = ir->aux2;
    static const char magic[8] __attribute__((nonstring)) = "W98RWIFS";
    if (sectors(0, 1, sec, 0))
        return fail(ir, 0x15);
    for (int i = 0; i < 8; i++)
        if (sec[i] != (u8)magic[i])
            return fail(ir, 1);     /* not ours */
    vol.n = *(u32 *)(sec + 8);
    vol.next = *(u32 *)(sec + 12);
    if (vol.n > MAX_ENT || vol.next > VOL_SECTORS || sectors(1, (vol.n * 64 + 511) / 512, vol.e, 0))
        return fail(ir, 1);
    mounted = 1;
    ir->rh = (u32)&vol;
    ir->aux1 = (u32)&volfuncs;
    dbgn("IFSTEST: mounted on drive ", vol.drive);
    return 0;
}

/* ----------------------------------------------------------------- checks */

static u32 drive_letter(void) { return 'A' + vol.drive; }

u32 ifst_init(void)
{
    struct rr r = { 0 };
    ifs_get_version(&r);
    if (r.cf || r.eax < IFSMGRVERSION) {
        dbgn("IFSTEST: FAIL 1 IFSMgr version ", r.eax);
        return 1;
    }
    if (ifs_register_mount((u32)mount, IFSMGRVERSION, 0) == ~0u) {
        dbg("IFSTEST: FAIL 2 IFSMgr_RegisterMount\r\n");
        return 1;
    }
    return 0;
}

static const char readme[] = "Hello from the IFSTEST file system driver.\r\n";

static int fails;
static void check(int ok, const char *what, u32 v)
{
    if (!ok) {
        dbgn(what, v);
        fails++;
    }
}

u32 make_basis(u16 *, const u16 *, u32);
u32 match_basis(const u16 *, const u16 *);
u32 append_tail(u16 *, u32);
u32 fcb_short(u16 *, const u16 *, u32);
u32 short_fcb(u16 *, const u16 *, u32);
const u32 *conv_tables(void);
u32 lossy_fcb(u16 *, const u16 *, u32, u32);
u32 oem_fcb(u8 *, const u16 *, u32);
u64 vm_pages(u32, u32);
void sys_vm(struct rr *);
void pageswap_version(struct rr *);
void perf_version(struct rr *);

static void vfat_checks(void)
{
    static const u16 dir[] = { 'G','0','4' }, mixed[] = { 'S','u','b',' ','D','i','r' };
    static const u16 file[] = { 'd','o','s','.','t','x','t' };
    u16 w[12], basis[11], name[14];
    u8 oem[12];
    oem[11] = 0xCC;
    u32 n = oem_fcb(oem, dir, sizeof dir);
    int ok = n == 0x35 && oem[11] == 0xCC;
    for (u32 i = 0; i < 11; i++)
        ok &= oem[i] == "G04        "[i];
    check(ok, "IFSTEST: FAIL OEM FCB ", n);
    check(!oem_fcb(oem, mixed, sizeof mixed) && !oem[0] && oem[11] == 0xCC, "IFSTEST: FAIL long OEM ", oem[11]);
    w[11] = 0xCCCC;
    n = short_fcb(w, file, sizeof file);
    check(n == 22 && w[0] == 'd' && w[8] == 't' && w[11] == 0xCCCC, "IFSTEST: FAIL Unicode FCB ", n);
    n = fcb_short(name, w, 0);
    check(n == sizeof file && name[3] == '.' && name[6] == 't', "IFSTEST: FAIL dotted name ", n);
    check(lossy_fcb(w, file, sizeof file, 0) && !lossy_fcb(w, mixed, sizeof mixed, 0), "IFSTEST: FAIL loss ", 0);
    n = make_basis(basis, mixed, sizeof mixed);
    check(n == 5 && basis[0] == 'S' && basis[3] == 'D', "IFSTEST: FAIL basis ", n);
    make_basis(w, mixed, sizeof mixed);
    append_tail(w, 1);
    check(w[6] == '~' && w[7] == '1' && match_basis(basis, w) == 1, "IFSTEST: FAIL tail ", w[7]);
    const u32 *t = conv_tables();
    check(t && t[0] == 6 && t[1] && t[2] && t[3] && t[4] && t[5] && t[6] && t == conv_tables(),
          "IFSTEST: FAIL conversion tables ", (u32)t);
    /* the index holds byte offsets into the deltas; 0..8 are the kinds of
     * characters, as on Windows 98 SE */
    const u8 *up = (const u8 *)t[6], *delta = (const u8 *)t[5];
    static const u8 kind[][2] = { { 1, 2 }, { ' ', 3 }, { '*', 4 }, { '?', 5 }, { '.', 6 }, { '+', 7 }, { '/', 1 }, { 'A', 8 } };
    for (u32 i = 0; i < sizeof kind / sizeof kind[0]; i++)
        check(up[kind[i][0]] == kind[i][1], "IFSTEST: FAIL character kind ", kind[i][0]);
    check(up['a'] > 8 && *(const u16 *)(delta + up['a']) == 0x20, "IFSTEST: FAIL upper-case delta ", up['a']);
    struct rr r = { 0 };
    sys_vm(&r);
    u64 count = vm_pages(r.ebx, 0);
    check((u32)count && (count >> 32) <= (u32)count && !vm_pages(0, 0), "IFSTEST: FAIL VM pages ", (u32)count);
    pageswap_version(&r);
    check(!r.cf && r.eax == 0x400, "IFSTEST: FAIL PAGESWAP ", r.eax);
    perf_version(&r);
    check(!r.cf && r.eax == 0x400, "IFSTEST: FAIL PERF ", r.eax);
}

static void r0_checks(void)
{
    char path[40] = "X:\\README.TXT";
    path[0] = (char)drive_letter();
    struct rr r = { 0xD500, 0, 0, 1, (u32)path, 0, 0 };
    ifs_ring0_io(&r);
    check(!r.cf, "IFSTEST: FAIL 10 R0_OPENCREATFILE ", r.eax);
    if (r.cf)
        return;
    u32 h = r.eax;
    r = (struct rr){ 0xD800, h, 0, 0, 0, 0, 0 };
    ifs_ring0_io(&r);
    check(!r.cf && r.eax == sizeof readme - 1, "IFSTEST: FAIL 11 R0_GETFILESIZE ", r.eax);
    static char buf[128];
    r = (struct rr){ 0xD600, h, sizeof buf, 0, (u32)buf, 0, 0 };
    ifs_ring0_io(&r);
    check(!r.cf && r.ecx == sizeof readme - 1, "IFSTEST: FAIL 12 R0_READFILE ", r.ecx);
    for (u32 i = 0; i < sizeof readme - 1; i++)
        if (buf[i] != readme[i]) {
            check(0, "IFSTEST: FAIL 13 contents at ", i);
            break;
        }
    r = (struct rr){ 0xD700, h, 0, 0, 0, 0, 0 };
    ifs_ring0_io(&r);
    check(!r.cf, "IFSTEST: FAIL 14 R0_CLOSEFILE ", r.eax);

    static struct w32find fd;
    char pat[8] = "X:\\*";
    pat[0] = (char)drive_letter();
    r = (struct rr){ 0x4E00, 0, 0x37, (u32)&fd, (u32)pat, 0, 0 };
    ifs_ring0_io(&r);
    check(!r.cf, "IFSTEST: FAIL 15 R0_FINDFIRSTFILE ", r.eax);
    if (!r.cf) {
        u32 fh = r.eax, n = 1, lfn = 0;
        for (;;) {
            if (fd.name[0] == 'L' && fd.alt[0] == 'L')
                lfn = 1;
            r = (struct rr){ 0x4F00, fh, 0, (u32)&fd, 0, 0, 0 };
            ifs_ring0_io(&r);
            if (r.cf)
                break;
            n++;
        }
        check(n == 3, "IFSTEST: FAIL 16 entries in the root ", n);
        check(lfn, "IFSTEST: FAIL 17 the long name and its alias ", 0);
        r = (struct rr){ 0xDC00, fh, 0, 0, 0, 0, 0 };
        ifs_ring0_io(&r);
    }
    char sub[8] = "X:\\SUB";
    sub[0] = (char)drive_letter();
    r = (struct rr){ 0x4300, 0, 0, 0, (u32)sub, 0, 0 };
    ifs_ring0_io(&r);
    check(!r.cf && (r.ecx & 0x10), "IFSTEST: FAIL 18 attributes of SUB ", r.ecx);
    r = (struct rr){ 0x3600, 0, 0, vol.drive + 1, 0, 0, 0 };
    ifs_ring0_io(&r);
    check(!r.cf && r.ecx == 512, "IFSTEST: FAIL 19 R0_GETDISKFREESPACE ", r.ecx);

    /* the kernel's own FAT drive through the same calls */
    static char cpath[] = "C:\\HDTEST.TXT";
    r = (struct rr){ 0xD500, 0, 0, 1, (u32)cpath, 0, 0 };
    ifs_ring0_io(&r);
    check(!r.cf, "IFSTEST: FAIL 20 open C:\\HDTEST.TXT ", r.eax);
    if (!r.cf) {
        h = r.eax;
        r = (struct rr){ 0xD600, h, 4, 0, (u32)buf, 0, 0 };
        ifs_ring0_io(&r);
        check(!r.cf && r.ecx == 4, "IFSTEST: FAIL 21 read C:\\HDTEST.TXT ", r.ecx);
        r = (struct rr){ 0xD700, h, 0, 0, 0, 0, 0 };
        ifs_ring0_io(&r);
        check(!r.cf, "IFSTEST: FAIL 22 close C:\\HDTEST.TXT ", r.eax);
    }
}

/* Ring0_FileIO on the FSD's drive: a call by function and registers; the
 * carry and EAX in *e, ECX back */
static u32 r0(u32 fn, u32 ebx, u32 ecx, u32 edx, const void *esi, int *e)
{
    struct rr r = { fn, ebx, ecx, edx, (u32)esi, 0, 0 };
    ifs_ring0_io(&r);
    *e = r.cf ? (int)r.eax : 0;
    return r.cf ? r.ecx : (fn & 0xFF00) == 0xD500 || (fn & 0xFF00) == 0xD800 ? r.eax : r.ecx;
}

static char *on_drive(char *p) { p[0] = (char)drive_letter(); return p; }

/* writes, errors and release through Ring0_FileIO (G02). R0.TXT is left
 * for IFSDOS: 100 bytes, byte i being i * 7 + 3 */
static void r0_write_checks(void)
{
    static u8 big[NEW_CAP * 512 + 512], back[700];
    for (u32 i = 0; i < sizeof big; i++)
        big[i] = (u8)(i * 7 + 3);
    char newf[] = "X:\\R0NEW.TXT", r0f[] = "X:\\R0.TXT", fullf[] = "X:\\R0FULL.TXT", rd[] = "X:\\README.TXT";
    char nosuch[] = "X:\\NOSUCH.TXT", nodir[] = "X:\\NODIR\\A.TXT";
    on_drive(newf), on_drive(r0f), on_drive(fullf), on_drive(rd), on_drive(nosuch), on_drive(nodir);
    int e = 0;
    u32 n, f0 = open_files, s0 = open_finds;

    /* create (taken: 2), two sectors' worth, read back, the end moved */
    struct rr r = { 0xD500, 2, 0, 0x12, (u32)newf, 0, 0 };    /* read/write, create always */
    ifs_ring0_io(&r);
    check(!r.cf && r.ecx == 2, "IFSTEST: FAIL 40 R0_OPENCREATFILE create ", r.cf ? r.eax : r.ecx);
    if (r.cf)
        return;
    u32 h = r.eax;
    n = r0(0xD601, h, 600, 0, big, &e);
    check(n == 600 && !e, "IFSTEST: FAIL 41 R0_WRITEFILE ", (u32)e);
    n = r0(0xD800, h, 0, 0, 0, &e);
    check(n == 600 && !e, "IFSTEST: FAIL 42 size after the write ", (u32)e);
    n = r0(0xD600, h, 20, 590, back, &e);
    check(n == 10 && !e && back[0] == big[590] && back[9] == big[599],
          "IFSTEST: FAIL 43 read back at the end ", back[0]);
    r0(0xD601, h, 0, 100, 0, &e);   /* 0 bytes: the end of the file */
    n = r0(0xD800, h, 0, 0, 0, &e);
    check(!e && n == 100, "IFSTEST: FAIL 44 truncated ", (u32)e);
    check(open_files == f0 + 1, "IFSTEST: FAIL 45 open files ", open_files);
    r0(0x4100, 0, 0, 0, newf, &e);
    check(e == E_SHARE, "IFSTEST: FAIL 46 delete while open ", (u32)e);
    r0(0xD700, h, 0, 0, 0, &e);
    check(!e && open_files == f0, "IFSTEST: FAIL 47 close released ", open_files);
    r0(0xD600, h, 4, 0, back, &e);
    check(e == 6, "IFSTEST: FAIL 48 read on a closed handle ", (u32)e);
    r0(0x5600, 0, 0, (u32)r0f, newf, &e);   /* R0_RENAMEFILE: ESI old, EDX new */
    check(!e, "IFSTEST: FAIL 49 R0_RENAMEFILE ", (u32)e);

    /* errors */
    r = (struct rr){ 0xD500, 0, 0, 1, (u32)nosuch, 0, 0 };
    ifs_ring0_io(&r);
    check(r.cf && r.eax == E_FNF, "IFSTEST: FAIL 50 open NOSUCH.TXT ", r.eax);
    r = (struct rr){ 0xD500, 0, 0, 1, (u32)nodir, 0, 0 };
    ifs_ring0_io(&r);
    check(r.cf && r.eax == E_PNF, "IFSTEST: FAIL 51 open NODIR\\A.TXT ", r.eax);
    r = (struct rr){ 0xD500, 2, 0, 0x10, (u32)r0f, 0, 0 };    /* create new: it is there */
    ifs_ring0_io(&r);
    check(r.cf && r.eax == E_EXISTS, "IFSTEST: FAIL 52 create new over R0.TXT ", r.eax);
    r = (struct rr){ 0x4301, 0, 0x21, 0, (u32)rd, 0, 0 };     /* read-only */
    ifs_ring0_io(&r);
    check(!r.cf, "IFSTEST: FAIL 53 R0_FILEATTRIBUTES set ", r.eax);
    r = (struct rr){ 0xD500, 2, 0, 1, (u32)rd, 0, 0 };
    ifs_ring0_io(&r);
    check(r.cf && r.eax == E_ACC, "IFSTEST: FAIL 54 write open of a read-only file ", r.eax);
    if (!r.cf)
        r0(0xD700, r.eax, 0, 0, 0, &e);
    r = (struct rr){ 0x4301, 0, 0x20, 0, (u32)rd, 0, 0 };
    ifs_ring0_io(&r);
    r0(0x4100, 0, 0, 0, nosuch, &e);
    check(e == E_FNF, "IFSTEST: FAIL 55 delete NOSUCH.TXT ", (u32)e);

    /* a full file: the write that does not fit is short, the next fails */
    r = (struct rr){ 0xD500, 2, 0, 0x12, (u32)fullf, 0, 0 };
    ifs_ring0_io(&r);
    check(!r.cf, "IFSTEST: FAIL 56 create R0FULL.TXT ", r.eax);
    if (!r.cf) {
        h = r.eax;
        n = r0(0xD601, h, sizeof big, 0, big, &e);
        check(n == NEW_CAP * 512 && !e, "IFSTEST: FAIL 57 the short write ", (u32)e);
        r0(0xD601, h, 10, NEW_CAP * 512, big, &e);
        check(e == E_FULL, "IFSTEST: FAIL 58 a write past the room ", (u32)e);
        r0(0xD700, h, 0, 0, 0, &e);
        r0(0x4100, 0, 0, 0, fullf, &e);
        check(!e, "IFSTEST: FAIL 59 delete R0FULL.TXT ", (u32)e);
    }

    /* R0.TXT for IFSDOS: 100 bytes */
    r = (struct rr){ 0xD500, 2, 0, 0x01, (u32)r0f, 0, 0 };
    ifs_ring0_io(&r);
    if (!r.cf) {
        h = r.eax;
        n = r0(0xD601, h, 100, 0, big, &e);
        check(n == 100 && !e, "IFSTEST: FAIL 60 R0.TXT ", (u32)e);
        r0(0xD700, h, 0, 0, 0, &e);
    } else
        check(0, "IFSTEST: FAIL 60 open R0.TXT ", r.eax);

    /* a search not closed is still the FSD's; R0_FINDCLOSE ends it */
    static struct w32find fd;
    char pat[] = "X:\\*";
    r = (struct rr){ 0x4E00, 0, 0x37, (u32)&fd, (u32)on_drive(pat), 0, 0 };
    ifs_ring0_io(&r);
    check(!r.cf && open_finds == s0 + 1, "IFSTEST: FAIL 61 a search open ", open_finds);
    if (!r.cf)
        r0(0xDC00, r.eax, 0, 0, 0, &e);
    check(open_files == f0 && open_finds == s0, "IFSTEST: FAIL 62 all released ", open_files << 8 | open_finds);
}

/* the lock services themselves, on lists of our own */
static struct fmode modes[3];
static u32 nmodes, asked;
static int next_of(struct fmode *m, u32 cookie)
{
    check(cookie == 0x55AA, "IFSTEST: FAIL 70 the enumeration's cookie ", cookie);
    if (asked >= nmodes)
        return 0;
    *m = modes[asked++];
    return 1;
}

static u32 clash(u16 want, u16 a, u16 b)
{
    struct fmode w = { 0, 0, 0, want, 0x20 };
    memset(modes, 0, sizeof modes);
    modes[0].mode = a;
    modes[1].mode = b;
    nmodes = 2;
    asked = 0;
    return ifs_conflict(0, &w, next_of, 0x55AA);
}

static void lock_checks(void)
{
    rlist l = 0;
    u32 k;
    /* DOS's locks: owner 1 has two opens, 0x100 and 0x200 */
    check(!ifs_lock(&l, 100, 50, 1, 0x100, 0) && l, "IFSTEST: FAIL 71 IFSMgr_LockFile ", l);
    k = ifs_lock(&l, 149, 1, 2, 0x300, 0);
    check(k == E_LOCK, "IFSTEST: FAIL 72 lock a locked byte ", k);
    k = ifs_lock(&l, 100, 50, 1, 0x100, 0);
    check(k == E_LOCK, "IFSTEST: FAIL 73 lock one's own again ", k);
    k = ifs_lock(&l, 150, 10, 2, 0x300, 0);
    check(!k, "IFSTEST: FAIL 74 the bytes after it ", k);
    check(!ifs_check_locks(l, 100, 50, 1, 0x100, LOCKF_WR), "IFSTEST: FAIL 75 the owner writes ", 0);
    check(ifs_check_locks(l, 100, 1, 1, 0x200, LOCKF_WR) == E_LOCK, "IFSTEST: FAIL 76 through another open ", 0);
    check(ifs_check_locks(l, 0, 101, 2, 0x300, LOCKF_RD) == E_LOCK, "IFSTEST: FAIL 77 another reads ", 0);
    check(!ifs_check_locks(l, 0, 100, 2, 0x300, LOCKF_RD), "IFSTEST: FAIL 78 the bytes before it ", 0);
    check(!ifs_check_locks(l, 100, 0, 2, 0x300, LOCKF_WR), "IFSTEST: FAIL 79 a transfer of nothing ", 0);
    check(ifs_count_locks(l, 0x100) == 1 && ifs_count_locks(l, 0x200) == 0, "IFSTEST: FAIL 80 IFSMgr_CountLocks ",
          ifs_count_locks(l, 0x100));
    k = ifs_unlock(&l, 100, 49, 1, 0x100, 0);
    check(k == E_LOCK, "IFSTEST: FAIL 81 unlock a part ", k);
    k = ifs_unlock(&l, 100, 50, 2, 0x300, 0);
    check(k == E_LOCK, "IFSTEST: FAIL 82 unlock another's ", k);

    /* a volume lock: the ranges are marked, and keep others out as before;
     * the opens of the files opened again have new records */
    ifs_unassign_locks(l);
    check(ifs_check_locks(l, 100, 1, 2, 0x300, LOCKF_WR) == E_LOCK && ifs_count_locks(l, 0x100) == 1,
          "IFSTEST: FAIL 83 IFSMgr_UnassignLockList ", 0);
    ifs_reassign_locks(l, 0x100, 0x110);
    check(ifs_check_locks(l, 100, 1, 1, 0x100, LOCKF_WR) == E_LOCK && !ifs_check_locks(l, 100, 1, 1, 0x110, LOCKF_WR) &&
          ifs_check_locks(l, 150, 1, 1, 0x110, LOCKF_WR) == E_LOCK, "IFSTEST: FAIL 84 IFSMgr_ReassignLockFileInst ", 0);
    ifs_reassign_locks(l, 0x110, 0x120);
    check(ifs_count_locks(l, 0x110) == 1, "IFSTEST: FAIL 84 a second IFSMgr_ReassignLockFileInst ", 0);
    ifs_reassign_locks(l, 0x300, 0x310);
    k = ifs_unlock(&l, 100, 50, 1, 0x110, 0);
    check(!k, "IFSTEST: FAIL 85 IFSMgr_UnlockFile ", k);
    ifs_remove_locks(&l, 1, 0x310);
    check(ifs_count_locks(l, 0x310) == 1, "IFSTEST: FAIL 86 IFSMgr_RemoveLocks of another ", 0);
    ifs_remove_locks(&l, 2, 0x310);
    check(!l, "IFSTEST: FAIL 87 IFSMgr_RemoveLocks ", l);

    /* NetWare's: read locks may overlap, and keep the others from writing;
     * a lock of just the same bytes changes one's own; unlocking names the kind */
    check(!ifs_lock(&l, 0, 10, 1, 0x100, LOCKF_NW | LOCKF_RD) && !ifs_lock(&l, 5, 10, 2, 0x200, LOCKF_NW | LOCKF_RD),
          "IFSTEST: FAIL 88 two read locks ", 0);
    check(!ifs_check_locks(l, 0, 15, 3, 0x300, LOCKF_RD) && ifs_check_locks(l, 0, 1, 2, 0x200, LOCKF_WR) == E_LOCK &&
          !ifs_check_locks(l, 0, 5, 1, 0x100, LOCKF_WR), "IFSTEST: FAIL 89 read, written by the owner ", 0);
    k = ifs_lock(&l, 0, 10, 1, 0x100, LOCKF_NW);
    check(k == E_LOCK, "IFSTEST: FAIL 90 a write lock over another's ", k);
    ifs_remove_locks(&l, 0, 0x200);
    k = ifs_lock(&l, 0, 10, 1, 0x100, LOCKF_NW);
    check(!k && ifs_count_locks(l, 0x100) == 1 && !ifs_check_locks(l, 0, 1, 1, 0x100, LOCKF_WR) &&
          ifs_check_locks(l, 0, 1, 3, 0x300, LOCKF_RD) == E_LOCK, "IFSTEST: FAIL 91 the read lock made a write lock ", k);
    check(!ifs_lock(&l, 5, 10, 1, 0x100, LOCKF_NW) && ifs_lock(&l, 5, 10, 1, 0x100, 0) == E_LOCK &&
          ifs_unlock(&l, 5, 10, 1, 0x100, 0) == E_LOCK && ifs_unlock(&l, 5, 10, 1, 0x100, LOCKF_NW | LOCKF_RD) == E_LOCK &&
          !ifs_unlock(&l, 5, 10, 1, 0x100, LOCKF_NW), "IFSTEST: FAIL 91 the kinds of locks ", 0);
    ifs_remove_locks(&l, 0, 0);
    check(!l, "IFSTEST: FAIL 92 every lock removed ", l);

    /* access and share modes: 10h nobody, 20h deny write, 30h deny read, 40h deny none */
    check(!clash(0x40, 0x42, 0x40), "IFSTEST: FAIL 93 two readers ", 0);
    check(clash(0x42, 0x40, 0x20) == E_SHARE, "IFSTEST: FAIL 94 a writer, the second open denies it ", 0);
    check(clash(0x20, 0x42, 0x40) == E_SHARE, "IFSTEST: FAIL 95 there is a writer ", 0);
    check(clash(0x40, 0x10, 0x40) == E_SHARE && asked == 1, "IFSTEST: FAIL 96 the first open denies all ", asked);
    check(!clash(0x02, 0x02, 0x40) && clash(0x02, 0x41, 0x40) == E_SHARE && !clash(0x40, 0x02, 0x02),
          "IFSTEST: FAIL 97 compatibility mode ", 0);
}

/* R0_FILELOCKS on drive d: */
static void r0_lock_checks(char d, u32 no)
{
    char f[] = "X:\\R0LOCK.TMP";
    f[0] = d;
    int e = 0;
    struct rr r = { 0xD501, 0x42, 0x20, 0x12, (u32)f, 0, 0 }, r2;
    ifs_ring0_io(&r);
    check(!r.cf, "IFSTEST: FAIL R0_OPENCREAT_IN_CONTEXT R0LOCK.TMP ", no);
    if (r.cf)
        return;
    r2 = (struct rr){ 0xD501, 0x42, 0x20, 0x01, (u32)f, 0, 0 };
    ifs_ring0_io(&r2);
    check(!r2.cf, "IFSTEST: FAIL a second open of R0LOCK.TMP ", no);
    u32 h = r.eax, h2 = r2.eax;
    r = (struct rr){ 0x5C00, h, 7, 10, 20, 0, 0 };          /* process 7, 20 bytes at 10 */
    ifs_ring0_io(&r);
    check(!r.cf, "IFSTEST: FAIL R0_FILELOCKS lock ", no);
    r = (struct rr){ 0x5C00, h2, 8, 29, 1, 0, 0 };
    ifs_ring0_io(&r);
    check(r.cf && (r.eax & 0xFFFF) == E_LOCK, "IFSTEST: FAIL R0_FILELOCKS lock a locked byte ", no);
    r = (struct rr){ 0x5C01, h, 8, 10, 20, 0, 0 };
    ifs_ring0_io(&r);
    check(r.cf && (r.eax & 0xFFFF) == E_LOCK, "IFSTEST: FAIL R0_FILELOCKS unlock another's ", no);
    r = (struct rr){ 0x5C01, h, 7, 10, 20, 0, 0 };
    ifs_ring0_io(&r);
    check(!r.cf, "IFSTEST: FAIL R0_FILELOCKS unlock ", no);
    r = (struct rr){ 0x5C00, h, 7, 0, 5, 0, 0 };
    ifs_ring0_io(&r);
    r0(0xD700, h, 0, 0, 0, &e);     /* the close gives it back */
    r = (struct rr){ 0x5C00, h2, 8, 0, 5, 0, 0 };
    ifs_ring0_io(&r);
    check(!r.cf, "IFSTEST: FAIL R0_FILELOCKS after the other's close ", no);
    r0(0xD700, h2, 0, 0, 0, &e);
    char g[] = "X:\\R0LOCK2.TMP";
    g[0] = d;
    r = (struct rr){ 0x4301, 0, 0x22, 0, (u32)f, 0, 0 };
    ifs_ring0_io(&r);
    check(!r.cf, "IFSTEST: FAIL R0_FILEATTRIBUTES set R0LOCK.TMP ", r.eax);
    r0(0x5600, 0, 0, (u32)g, f, &e);
    check(!e, "IFSTEST: FAIL R0_RENAMEFILE R0LOCK.TMP ", (u32)e);
    r = (struct rr){ 0x4300, 0, 0, 0, (u32)g, 0, 0 };
    ifs_ring0_io(&r);
    check(!r.cf && (r.ecx & 0xFF) == 0x22, "IFSTEST: FAIL R0_FILEATTRIBUTES R0LOCK2.TMP ", r.cf ? r.eax : r.ecx);
    r0(0x4100, 0, 0, 0, g, &e);
    check(e == E_FNF, "IFSTEST: FAIL R0_DELETEFILE of a hidden file, CX 0 ", (u32)e);
    r0(0x4100, 0, 2, 0, g, &e);
    check(!e, "IFSTEST: FAIL R0_DELETEFILE R0LOCK2.TMP ", (u32)e);
}

static void vcache_checks(void)
{
    struct rr r = { 0 };
    vc_get_version(&r);
    check(!r.cf && r.eax == 0x100, "IFSTEST: FAIL 30 VCache_Get_Version ", r.eax);
    r = (struct rr){ 0, 0, 4, 0, (u32)vc_discard, 0, 0 };
    vc_register(&r);
    check(!r.cf && (r.eax & 0xFF), "IFSTEST: FAIL 31 VCache_Register ", r.eax);
    if (r.cf)
        return;
    u32 id = r.eax & 0xFF;
    r = (struct rr){ id << 8 | 0x03, 0x1234, 0, 0, 0, 0x5678, 0 };     /* Create | Hold */
    vc_find_block(&r);
    check(r.cf && r.esi && r.eax, "IFSTEST: FAIL 32 VCache_FindBlock (create) ", r.esi);
    if (!r.esi)
        return;
    u32 blk = r.esi, buf = r.eax;
    for (u32 i = 0; i < 4096; i++)
        ((u8 *)buf)[i] = (u8)(i * 3);
    r = (struct rr){ 0, 0, 0, 0, blk, 0, 0 };
    vc_unhold(&r);
    r = (struct rr){ id << 8, 0x1234, 0, 0, 0, 0x5678, 0 };
    vc_find_block(&r);
    check(!r.cf && r.esi == blk && r.eax == buf && ((u8 *)buf)[4095] == (u8)(4095 * 3),
          "IFSTEST: FAIL 33 VCache_FindBlock (lookup) ", r.esi);
    r = (struct rr){ 0, 0, 0, 0, blk, 0, 0 };
    vc_free_block(&r);
    r = (struct rr){ id << 8, 0x1234, 0, 0, 0, 0x5678, 0 };
    vc_find_block(&r);
    check(r.cf, "IFSTEST: FAIL 34 VCache_FreeBlock ", r.esi);
}

void ifst_vm_init(void)
{
    if (!mounted) {
        dbg("IFSTEST: FAIL 3 the volume was not mounted\r\n");
        return;
    }
    vfat_checks();
    r0_checks();
    r0_write_checks();
    lock_checks();
    r0_lock_checks((char)drive_letter(), 1);
    r0_lock_checks('C', 2);
    vcache_checks();
    if (!fails)
        dbg("IFSTEST: PASS\r\n");
}
