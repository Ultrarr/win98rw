/* IFSTEST.VXD, the C part: a small read-mostly file system driver on the
 * DDK's FSD interface, and the ring-0 checks (tests/ifstest.asm).
 *
 * The volume format is our own (scripts/mkimages.sh writes it into a
 * partition of type 7Fh of build/ifs.img): sector 0 of the partition holds
 * "W98RWIFS" and the number of entries; 64-byte entries follow from
 * sector 1: the name (ASCII, up to 35 characters), the 8.3 alias if the
 * name is not one, the attributes, the parent (0 the root, else the
 * directory's entry number + 1), the first sector, the size and the DOS
 * time stamp. Files may be written in place, within their size.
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
    u8 attr, parent, pad;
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
    u32 drive, n;
    struct dent e[MAX_ENT];
} vol;
static int mounted;
static u8 *iop;                     /* one request packet: VRP_max_req_size bytes */

static int sectors(u32 lba, u32 n, void *buf, int write)
{
    struct ior *r = (struct ior *)(iop + vol.vrp->delta_to_ior);
    memset(iop, 0, vol.vrp->max_req_size);
    r->func = (u16)write;
    r->flags = 0x00000400u | 0x00000100u | 0x00080000u;    /* VERSION_002, SYNC_COMMAND, LOGICAL_START_SECTOR */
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
        while (i < vol.n && !(vol.e[i].parent == dir && named(&vol.e[i], s, (len - 2) / 2)))
            i++;
        if (i == vol.n)
            return -1;
        dir = i + 1;
        off += len;
    }
    return (int)dir;
}

/* ------------------------------------------------------- handle functions */

struct fil { u32 ent; };
struct srch { u32 dir, next, attr; u16 pat[64]; };

static int fail(struct ioreq *ir, int e) { ir->error = (short)e; return e; }

static int f_read(struct ioreq *ir)
{
    struct fil *f = (struct fil *)ir->fh;
    struct dent *e = &vol.e[f->ent];
    u32 pos = ir->pos, n = ir->length, done = 0;
    if (pos >= e->size)
        n = 0;
    else if (n > e->size - pos)
        n = e->size - pos;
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
    struct dent *e = &vol.e[f->ent];
    u32 pos = ir->pos, n = ir->length, done = 0;
    if (!n)
        return pos == e->size ? 0 : fail(ir, E_ACC);   /* the size does not change */
    if (pos >= e->size)
        n = 0;
    else if (n > e->size - pos)
        n = e->size - pos;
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
    return 0;
}

static int f_seek(struct ioreq *ir)
{
    struct fil *f = (struct fil *)ir->fh;
    ir->pos = ir->flags == 2 ? vol.e[f->ent].size + ir->pos : ir->pos;
    return 0;
}

static int f_close(struct ioreq *ir)
{
    if (ir->flags == 2)             /* CLOSE_FINAL */
        ifs_ret_heap((void *)ir->fh);
    return 0;
}

static int f_ok(struct ioreq *ir) { (void)ir; return 0; }

static int f_times(struct ioreq *ir)
{
    struct dent *e = &vol.e[((struct fil *)ir->fh)->ent];
    if (ir->flags == 0)
        ir->aux2 = e->datetime;     /* dt_time low, dt_date high, as ours */
    else if (ir->flags == 1)
        e->datetime = ir->aux2;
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
    struct dent *e = &vol.e[f->ent];
    if (ir->flags != 0)             /* ENUMH_GETFILEINFO only */
        return fail(ir, 1);
    struct byhandle *b = (struct byhandle *)ir->data;
    memset(b, 0, sizeof *b);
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
    { (u32)f_seek, (u32)f_close, (u32)f_ok, (u32)f_ok, (u32)f_times, 0, 0, (u32)f_enum },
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
        if (e->parent != s->dir || !attr_ok(s->attr, e->attr))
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
    ifs_ret_heap((void *)ir->fh);
    return 0;
}

static const struct hndlmisc find_misc = {
    IFS_VERSION, IFS_REVISION, 8,
    { 0, (u32)find_close, 0, 0, 0, 0, 0, 0 },
};

/* ------------------------------------------------------- volume functions */

static int v_open(struct ioreq *ir)
{
    const u8 *pp = (const u8 *)ir->ppath;
    int k = walk(pp, 0xFFFF);
    if (k < 0) {
        if (walk(pp, *(const u16 *)(pp + 2)) < 0)
            return fail(ir, E_PNF);
        return fail(ir, (ir->options & 0x10) ? E_ACC : E_FNF);    /* nothing is created here */
    }
    if (!k || (vol.e[k - 1].attr & 0x18))
        return fail(ir, E_ACC);
    if ((ir->options & 0xF) != 1)
        return fail(ir, (ir->options & 0xF) ? E_ACC : 0x50);     /* replace: no; create new: exists */
    struct fil *f = ifs_get_heap(sizeof *f);
    if (!f)
        return fail(ir, 8);
    struct dent *e = &vol.e[k - 1];
    f->ent = (u32)k - 1;
    struct hndlfunc *h = (struct hndlfunc *)ir->aux1;
    h->read = (u32)f_read;
    h->write = (u32)f_write;
    h->misc = (u32)&file_misc;
    ir->fh = (u32)f;
    ir->pos = e->size;
    ir->length = e->attr;
    ir->aux2 = e->datetime;
    ir->options = 1;                /* ACTION_OPENED */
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
    if (ir->flags == 1) {           /* SET_ATTRIBUTES: kept in memory */
        e->attr = (u8)((e->attr & 0x18) | (ir->length & 0x27));
        return 0;
    }
    return fail(ir, 1);
}

static int v_dir(struct ioreq *ir)
{
    int k = walk((const u8 *)ir->ppath, 0xFFFF);
    if (ir->flags == 2)             /* CHECK_DIR */
        return k == 0 || (k > 0 && (vol.e[k - 1].attr & 0x10)) ? 0 : fail(ir, E_PNF);
    return fail(ir, E_ACC);
}

static int v_diskinfo(struct ioreq *ir)
{
    ir->length = 512;
    ir->pos = 2048 - 63;
    ir->options = 1;
    ir->aux2 = 0;
    return 0;
}

static int v_denied(struct ioreq *ir) { return fail(ir, E_ACC); }
static int v_nofunc(struct ioreq *ir) { return fail(ir, 1); }

static const struct volfunc volfuncs = {
    IFS_VERSION, IFS_REVISION, 15,
    { (u32)v_denied, (u32)v_dir, (u32)v_attrib, (u32)f_ok, (u32)v_diskinfo, (u32)v_open, (u32)v_denied,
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
    if (vol.n > MAX_ENT || sectors(1, (vol.n * 64 + 511) / 512, vol.e, 0))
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
    r0_checks();
    vcache_checks();
    if (!fails)
        dbg("IFSTEST: PASS\r\n");
}
