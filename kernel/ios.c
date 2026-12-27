/* SPDX-License-Identifier: GPL-2.0-or-later
 * The I/O supervisor (IOS, device 10h), built into the kernel
 * (docs/cleanroom/ios.md).
 *
 * Windows 98's block device drivers (port drivers such as ESDI_506.PDR,
 * the type-specific drivers DISKTSD and CDTSD, vendor-supplied drivers,
 * the volume tracker) are layered VxDs that IOS loads, registers and
 * passes I/O requests through. This is that layer, written from the DDK's
 * description of it: driver registration by load group (port, generic,
 * noncompliant), the asynchronous event packets, the calldown list of
 * every device control block (DCB) with its expansion areas, I/O packets
 * (IOP) sent down that list and called back up, and the service routines
 * of the linkage block (ILB).
 *
 * The kernel's own ATA disks (ata.c) are DCBs from the start: their
 * lowest calldown entry is our own port routine, which serves reads and
 * writes from the kernel's block cache, so a CF card or disk in the IDE
 * slot stays on the fast path whatever drivers sit above it. Channels the
 * kernel leaves alone (those with an ATAPI device, a CD-ROM drive) get an
 * IDE controller device node, and Windows 98's ESDI_506.PDR, when it is
 * in SYSTEM\IOSUBSYS, drives them; the value-added drivers there are
 * loaded and initialised layer by layer as in Windows 98. */
#include "kernel.h"
#include "vmmint.h"
#include "kfs.h"
#include "ios.h"
#include "ifs.h"

/* x86: the DDK's packed structures are reached through plain pointers */
#pragma GCC diagnostic ignored "-Waddress-of-packed-member"

/* iosent.asm */
extern char ios_ent_service[], ios_ent_dprintf[], ios_ent_wait10[], ios_ent_ireq[];
extern char ios_ent_criteria[], ios_ent_icriteria[], ios_ent_enqueue[], ios_ent_dequeue[];
u32 ios_invoke(u32 proc, u32 arg, u32 reg, u32 edi);

static u32 ios_call1(u32 proc, u32 arg) { return ios_invoke(proc, arg, arg, arg); }
static u32 ios_call2(u32 proc, u32 arg, u32 reg) { return ios_invoke(proc, arg, reg, reg); }

#define NSVC 0x15
static u32 ios_tab[NSVC];
struct ddb ios_ddb = { .req_device = 0x10, .name = "IOS     " };

/* IOS's own expansion area at the start of every IOP's: the
 * scatter/gather descriptors it builds for a request (our choice). */
#define SGD_MAX 34
#define SGD_AREA (SGD_MAX * 8)
#define DCB_ALLOC 0x4A3             /* DCB_CDROM_SIZE: every DCB we make is this big */

static int ios_log;                 /* W98RW_IOSLOG: every request */

/* ------------------------------------------------------------ drivers */

#define MAX_DRV 32
#define MAX_REG 48
struct drv {
    struct drp *drp;                /* may live in the driver's discarded init data */
    struct dvt *dvt;
    struct ddb *vxd;                /* the VxD (VMM's device block), NULL for clients */
    u32 handle;                     /* VXDLDR's, 0 if IOS did not load it */
    u32 lgn, feature, aer, ilb;
    u32 devnode;                    /* the port driver's device node */
    char name[17];
    u8 inited, dead;
};
static struct drv drvs[MAX_DRV];
static u32 ndrv;

/* one registration per driver and layer, in the order they were made */
static struct reg { struct drv *d; u8 layer; } regs[MAX_REG];
static u32 nreg;

static struct dvt *dvt_head;
static struct drv *cur_drv;         /* being initialised by ios_boot */
static u32 cur_layer;

/* ---------------------------------------------------------------- DCBs */

static struct dcb *dcb_head;        /* physical DCBs, through DCB_next_dcb */
static struct dcb *new_dcbs[8];     /* made by ISP_CREATE_DCB, not configured yet */
static u32 nnew;
static struct dcb_common *assoc[32];    /* drive number -> DCB (ISP_ASSOCIATE_DCB) */
static u32 picked;                  /* letters ISP_DRIVE_LETTER_PICK gave out */

static struct iddb *ios_iddb;       /* the DDB of our own port */
static struct dcb *atapi_dcb[ATAPI_MAX];    /* the CD-ROM drives of the kernel's own driver */

/* The IOS data area (ILB_ios_mem_virt), with room after it: drivers read
 * the DCB chain and the channel claims there. The logical and physical
 * device maps are kept empty (our choice: their entries are not
 * documented). */
static struct { struct ida a; u8 room[0x92]; } ida_mem;
static u8 ldm_mem[256], idm_mem[256];
#define IDA (&ida_mem.a)

static struct cd_entry *cd_tab(struct dcb *d) { return (struct cd_entry *)d->c.ptr_cd; }

static u32 cd_count(struct dcb *d)
{
    u32 n = 0;
    struct cd_entry *e = cd_tab(d);
    if (!e)
        return 0;
    while (n < CD_DEPTH && e[n].io_address)
        n++;
    return n;
}

/* A new, empty DCB: physical, its calldown table (CD_DEPTH + 1 entries,
 * the last one empty) after it in the same block (our choice). Drivers
 * write a little past DCB_CDROM_SIZE (the CD-ROM VSD does), so the table
 * starts 64 bytes further on, aligned. The empty table points at
 * its terminator, leaving CD_DEPTH slots before it. */
static struct dcb *dcb_alloc(u32 size)
{
    if (size < DCB_ALLOC)
        size = DCB_ALLOC;
    size = (size + 64 + 15) & ~15u;
    u8 *m = heap_alloc(size + (CD_DEPTH + 1) * sizeof(struct cd_entry), 1);
    if (!m)
        return NULL;
    struct dcb *d = (struct dcb *)m;
    d->c.physical_dcb = (u32)d;
    d->c.ptr_cd = (u32)(m + size + CD_DEPTH * sizeof(struct cd_entry));
    d->c.expansion_length = SGD_AREA;
    d->c.device_flags = DCB_DEV_PHYSICAL;
    d->c.user_drvlet = 0xFFFF;
    d->bdd.major = 3;
    d->bdd.minor = 0x0A;
    d->c.sig = 0x4342;              /* "BC" (our choice of value) */
    return d;
}

/* the BlockDev view of the physical DCBs: their BDDs in the same order */
static void bdd_chain(void)
{
    for (struct dcb *x = dcb_head; x; x = (struct dcb *)x->c.next_dcb)
        x->bdd.next = x->c.next_dcb ? (u32)&((struct dcb *)x->c.next_dcb)->bdd : 0;
    IDA->first_dcb = (u32)dcb_head;
}

static void dcb_link(struct dcb *d)
{
    struct dcb **p = &dcb_head;
    while (*p) {
        if (*p == d)
            return;
        p = (struct dcb **)&(*p)->c.next_dcb;
    }
    *p = d;
    d->c.next_dcb = 0;
    bdd_chain();
}

static void dcb_unlink(struct dcb *d)
{
    for (struct dcb **p = &dcb_head; *p; p = (struct dcb **)&(*p)->c.next_dcb)
        if (*p == d) {
            *p = (struct dcb *)d->c.next_dcb;
            break;
        }
    bdd_chain();
}

static int is_dcb(u32 p)
{
    if (!p)
        return 0;
    for (struct dcb *x = dcb_head; x; x = (struct dcb *)x->c.next_dcb)
        if ((u32)x == p)
            return 1;
    for (u32 i = 0; i < 32; i++)
        if ((u32)assoc[i] == p)
            return 1;
    for (u32 i = 0; i < ATAPI_MAX; i++)
        if ((u32)atapi_dcb[i] == p)     /* offered before it has a letter */
            return 1;
    return 0;
}

/* ISP_INSERT_CALLDOWN: sorted by load group, a new entry above the
 * entries of its own group; its expansion area after all earlier ones. */
static int cd_insert(struct dcb *d, u32 req, u32 ddb, u32 expan, u32 flags, u32 lgn)
{
    struct cd_entry *t = cd_tab(d);
    u32 n = cd_count(d);
    if (!t || n >= CD_DEPTH)
        return 0;
    u32 at = 0;
    while (at < n && t[at].lgn < lgn)
        at++;
    /* Keep lower drivers' entries at stable addresses when a new
     * layer inserts above them. Grow towards the start of the table. */
    --t;
    for (u32 i = 0; i < at; i++)
        t[i] = t[i + 1];
    d->c.ptr_cd = (u32)t;
    memset(&t[at], 0, sizeof t[at]);
    t[at].io_address = req;
    t[at].flags = flags;
    t[at].ddb = ddb;
    t[at].lgn = (u8)lgn;
    /* expansion areas lie before the IOP, the first one inserted next
     * to it (below IOS's own): the offset from the IOP is negative */
    d->c.expansion_length += (expan + 3) & ~3u;
    t[at].expan_off = (u16)-(s32)d->c.expansion_length;
    memset(&t[n + 1], 0, sizeof t[n + 1]);
    for (u32 i = 0; i <= n; i++)
        t[i].next = i < n ? (u32)&t[i + 1] : 0;
    d->c.dmd_flags |= flags;
    if (ios_log)
        kprintf("ios: DCB %p: calldown %p at layer %u, expansion %u at -%x\n", d, req, lgn, expan, (u16)-t[at].expan_off);
    return 1;
}

/* ------------------------------------------------------------ calling */

static u32 aer_call(struct drv *d, void *aep)
{
    if (!d->aer || d->dead)
        return AEP_FAILURE;
    /* CDVSD uses EDI as the DCB for its layer 13 calldown insert.
     * Keep the event packet on the stack for every load group. */
    u32 edi = ((struct aep *)aep)->func == AEP_CONFIG_DCB ? ((struct aep_dcb *)aep)->dcb : (u32)aep;
    ios_invoke(d->aer, (u32)aep, (u32)aep, edi);
    return ((struct aep *)aep)->result;
}

/* an event for every driver that stayed */
static void broadcast(void *aep)
{
    for (u32 i = 0; i < ndrv; i++)
        if (drvs[i].inited && !drvs[i].dead) {
            if (ios_log)
                kprintf("ios: %s: AEP %u\n", drvs[i].name, ((struct aep *)aep)->func);
            aer_call(&drvs[i], aep);
        }
}

static u32 send_dcb_aep(struct drv *d, u32 func, u32 layer, struct dcb *dcb, u32 ddb)
{
    struct aep_dcb a;
    memset(&a, 0, sizeof a);
    a.h.func = (u16)func;
    a.h.lgn = (u8)layer;
    a.h.ddb = ddb;
    a.dcb = (u32)dcb;
    if (ios_log)
        kprintf("ios: %s: AEP %u, layer %u, DCB %p, DDB %p\n", d->name, func, layer, dcb, ddb);
    u32 r = aer_call(d, &a);
    if (ios_log)
        kprintf("ios: %s: AEP %u -> %x\n", d->name, func, r);
    return r;
}

static u32 first_ddb(struct drv *d) { return d->dvt ? d->dvt->ddb : 0; }

/* AEP_CONFIG_DCB to every registered layer, the lowest layer first;
 * drivers that asked to see I/O before the port driver go first of all. */
static void config_dcb(struct dcb *dcb, struct drv *port, u32 port_ddb)
{
    for (u32 pass = 0; pass < 2; pass++)
        for (int layer = 31; layer >= 0; layer--)
            for (u32 i = 0; i < nreg; i++) {
                struct drv *d = regs[i].d;
                if (regs[i].layer != (u32)layer || d->dead)
                    continue;
                int pre = (d->feature & (DRP_FC_NEED_PRELOAD | DRP_FC_NEED_PRE_POST_LOAD)) != 0;
                if (pass == 0 && !pre)
                    continue;
                if (pass == 1 && pre && !(d->feature & DRP_FC_NEED_PRE_POST_LOAD))
                    continue;
                send_dcb_aep(d, AEP_CONFIG_DCB, (u32)layer, dcb, d == port ? port_ddb : first_ddb(d));
            }
    dcb->c.device_flags &= ~DCB_DEV_MUST_CONFIGURE;
    kprintf("ios: DCB %p type %x unit %u \"%.8s %.16s\": %u calldown entries\n", dcb,
            dcb->c.device_type, dcb->c.unit_number, dcb->vendor_id, dcb->product_id, cd_count(dcb));
}

/* ------------------------------------------------------- I/O requests */

static struct iop *iop_of(struct ior *r) { return (struct iop *)((u8 *)r - __builtin_offsetof(struct iop, ior)); }

static struct dcb *phys_dcb(struct dcb *d) { return d->c.physical_dcb ? (struct dcb *)d->c.physical_dcb : d; }

/* the DCB behind a pointer a client gave: its DCB_bdd, as the DDK says, or
 * the DCB itself (our choice). The caller checks it with is_dcb. */
static struct dcb *dcb_named(u32 p)
{
    return is_dcb(p) ? (struct dcb *)p : (struct dcb *)(p - __builtin_offsetof(struct dcb, bdd));
}

static u32 blk_size(struct dcb *d)
{
    u32 b = d->actual_blk_size ? d->actual_blk_size : d->bdd.apparent_blk_size;
    if (d->c.device_type == DCB_type_cdrom && b < 2048)
        return 2048;                /* a CD-ROM's data blocks (our choice when the drivers leave it unset) */
    return b ? b : 512;
}

/* Linear to physical through the page tables; ~0 if not present. */
static u32 phys_of(u32 lin)
{
    if (lin >= KBASE && lin < KBASE + (mm_top_frame() << 12))
        return V2P(lin);
    return mm_lin_to_phys(lin);
}

/* Adds bytes at lin to the descriptor list, split at page boundaries
 * when physical addresses are wanted. 0 if the list is full. */
static int sgd_add(struct sgd *s, u32 *n, u32 lin, u32 bytes, int phys)
{
    while (bytes) {
        u32 part = bytes, addr = lin;
        if (phys) {
            part = 4096 - (lin & 4095);
            if (part > bytes)
                part = bytes;
            addr = phys_of(lin);
            if (addr == ~0u)
                return 0;
            if (*n && s[*n - 1].buf + s[*n - 1].size == addr) {
                s[*n - 1].size += part;
                lin += part;
                bytes -= part;
                continue;
            }
        }
        if (*n >= SGD_MAX)
            return 0;
        s[*n].buf = addr;
        s[*n].size = part;
        (*n)++;
        lin += part;
        bytes -= part;
    }
    return 1;
}

/* The request's descriptors in IOS's own expansion area of the IOP, in
 * the form the device's drivers demand (DCB_dmd_phys_sgd,
 * DCB_dmd_phys_sgd_ptr). 0 if the buffer cannot be described. */
static int build_sgds(struct iop *iop, struct dcb *pd)
{
    struct ior *r = &iop->ior;
    struct sgd *s = (struct sgd *)((u8 *)iop - SGD_AREA);
    u32 n = 0, bs = (r->flags & IORF_CHAR_COMMAND) ? 1 : blk_size(pd);
    int phys = (pd->c.dmd_flags & DCB_dmd_phys_sgd) != 0;
    u32 total = r->xfer_count * bs;
    r->flags &= ~IORF_PHYS_SGDS;
    if (r->func > IOR_WRITEV || r->func == 3 || !total) {
        r->num_sgds = 0;
        r->sgd_lin_phys = (u32)s;
        return 1;
    }
    if (r->flags & IORF_SCATTER_GATHER) {
        /* the client's list at IOR_buffer_ptr: counts in blocks (bytes for
         * a character command), up to the transfer count (our reading) */
        const struct bdsg *c = (const struct bdsg *)r->buffer_ptr;
        u32 left = total;
        for (u32 i = 0; left && i < 256; i++) {
            u32 bytes = c[i].count > left / bs ? left : c[i].count * bs;
            if (!bytes || !sgd_add(s, &n, c[i].buf, bytes, phys))
                return 0;
            left -= bytes;
        }
        if (left)
            return 0;
    } else if (!sgd_add(s, &n, r->buffer_ptr, total, phys)) {
        return 0;
    }
    r->num_sgds = (u8)n;
    r->sgd_lin_phys = (pd->c.dmd_flags & DCB_dmd_phys_sgd_ptr) ? phys_of((u32)s) : (u32)s;
    r->private_ios = (u32)s;        /* IOS built them (kport trusts only these) */
    if (phys)
        r->flags |= IORF_PHYS_SGDS;
    return 1;
}

static void call_down(struct iop *iop)
{
    struct cd_entry *e = (struct cd_entry *)iop->calldown_ptr;
    ios_call1(e->io_address, (u32)iop);
}

/* The bottom of every IOP's callback stack (IOP_callback_table[0]). */
static void vrp_media(struct ior *r, struct dcb *pd);

static void __attribute__((used)) ios_iop_done(struct iop *iop)
{
    struct ior *r = &iop->ior;
    if (ios_log)
        kprintf("ios: IOR %p done, status %x (callback %p, handle %p, flags %x)\n", r, r->status, r->callback, r->req_req_handle, r->flags);
    vrp_media(r, (struct dcb *)iop->physical_dcb);
    fsd_happened();
    if (r->flags & IORF_SYNC_COMMAND)
        r->flags |= IORF_SYNC_CMD_DONE;
    else if (r->callback)
        ios_call2(r->callback, r->req_req_handle, (u32)r);
}

/* the callback stack of an IOP that has only IOS's own entry */
static void own_callback(struct iop *iop)
{
    iop->cb[0].address = (u32)ios_iop_done;
    iop->cb[0].ref_data = 0;
    iop->callback_ptr = (u32)&iop->cb[1];
}

static int no_callback(const struct iop *iop)
{
    return iop->callback_ptr <= (u32)&iop->cb[0] || iop->callback_ptr > (u32)&iop->cb[IOP_CB_DEPTH];
}

/* A driver completes the request: back up the callback stack. */
static void complete(struct iop *iop)
{
    if (no_callback(iop)) {
        kprintf("ios: IOP %p completes with no callback (callback pointer %p)\n", iop, iop->callback_ptr);
        return;
    }
    iop->callback_ptr -= 8;
    ios_call1(*(u32 *)iop->callback_ptr, (u32)iop);
}

void ios_poll(void);
static void thawed(void);
static struct vrp *vrp_known(u32 p);

/* A synchronous request (IORF_SYNC_COMMAND): wait, with interrupts on,
 * until it came back to IOS (IORF_SYNC_CMD_DONE); at most 30 seconds. */
static void sync_wait(struct ior *r)
{
    u32 start = vtd_ms();
    if (!(r->flags & IORF_SYNC_CMD_DONE))
        vm_tick_waits();
    while (!(r->flags & IORF_SYNC_CMD_DONE)) {
        if (!fsd_wait())
            __asm__ volatile("sti\n hlt\n cli" ::: "memory");
        ios_poll();
        thawed();                   /* also when a driver's timer waits here */
        vmmev_run_blocked();
        if (vtd_ms() - start > 30000) {
            kprintf("ios: IOR %p (func %x) did not finish in 30 s\n", r, r->func);
            r->status = IORS_NOT_READY;
            break;
        }
    }
}

/* IOS's own queue (DCB_queue_freeze, IOR_RESTART_QUEUE,
 * IOS_Send_Next_Command): while a physical DCB's freeze count is not
 * zero, IOS_SendCommand holds requests that do not have
 * IORF_BYPASS_QUEUE; IOR_RESTART_QUEUE (sent once the count is back at
 * zero) and IOS_Send_Next_Command send what was held, in order. CDVSD
 * freezes the queue while it polls the drive and thaws it with neither of
 * them, so ios_poll sends them too. The held IOPs are linked through
 * IOP_reserved[1] (our choice). */
#define MAX_HELD_DCBS 8
static struct { struct dcb *dcb; struct iop *head; } held[MAX_HELD_DCBS];

static void start_iop(struct iop *iop);

static int hold(struct dcb *pd, struct iop *iop)
{
    u32 i, free = MAX_HELD_DCBS;
    for (i = 0; i < MAX_HELD_DCBS && held[i].dcb != pd; i++)
        if (!held[i].head && free == MAX_HELD_DCBS)
            free = i;
    if (i == MAX_HELD_DCBS) {
        if (free == MAX_HELD_DCBS)
            return 0;               /* no room: sent now (our choice) */
        i = free;
        held[i].dcb = pd;
    }
    struct iop **p = &held[i].head;
    while (*p)
        p = (struct iop **)&(*p)->res[1];
    iop->res[1] = 0;
    *p = iop;
    if (ios_log)
        kprintf("ios: IOR %p held, DCB %p queue frozen (%u)\n", &iop->ior, pd, pd->queue_freeze);
    return 1;
}

static void release(struct dcb *pd)
{
    for (u32 i = 0; i < MAX_HELD_DCBS; i++)
        if (held[i].dcb == pd)
            while (held[i].head && !pd->queue_freeze) {
                struct iop *iop = held[i].head;
                held[i].head = (struct iop *)iop->res[1];
                iop->res[1] = 0;
                if (ios_log)
                    kprintf("ios: IOR %p released\n", &iop->ior);
                start_iop(iop);
            }
}

/* what is held for queues no longer frozen */
static void thawed(void)
{
    for (u32 i = 0; i < MAX_HELD_DCBS; i++)
        if (held[i].head && !held[i].dcb->queue_freeze)
            release(held[i].dcb);
}

/* IOS_SendCommand with an IOR (IORF_VERSION_002) and the DCB's DCB_bdd */
static void send_command(struct ior *r, u32 bdd)
{
    struct iop *iop = iop_of(r);
    struct dcb *dcb = dcb_named(bdd);
    if (!(r->flags & IORF_VERSION_002) || !bdd) {
        kprintf("ios: SendCommand with a BlockDev command block: not supported\n");
        return;
    }
    struct vrp *vr = vrp_known(r->req_vol_handle);
    if (vr && is_dcb(vr->logical_handle) && (struct dcb *)((struct dcb_common *)vr->logical_handle)->physical_dcb == dcb)
        dcb = (struct dcb *)vr->logical_handle;     /* the volume's partition (IORF_LOGICAL_START_SECTOR) */
    if (!is_dcb((u32)dcb)) {
        r->status = IORS_NO_DEVICE;
        if (!(r->flags & IORF_SYNC_COMMAND) && r->callback)
            ios_call2(r->callback, r->req_req_handle, (u32)r);
        return;
    }
    struct dcb *pd = phys_dcb(dcb);
    iop->physical = V2P(iop);
    iop->physical_dcb = (u32)pd;
    iop->original_dcb = (u32)dcb;
    iop->timer = iop->timer_orig = IOP_TIMEOUT;
    own_callback(iop);
    if (fsd_may_park())
        ifs_forget_wakes();
    r->flags &= ~IORF_SYNC_CMD_DONE;
    r->status = IORS_SUCCESS;
    if (ios_log)
        kprintf("ios: IOR %p func %x flags %x sector %u count %u buffer %p -> DCB %p\n", r, r->func,
                r->flags, r->start_addr[0], r->xfer_count, r->buffer_ptr, dcb);
    if (!cd_count(pd)) {
        r->status = IORS_NO_DEVICE;
        complete(iop);
        return;
    }
    if (!build_sgds(iop, pd)) {
        r->status = IORS_MEMORY_ERROR;
        complete(iop);
        return;
    }
    if (r->func == IOR_RESTART_QUEUE)
        release(pd);                /* what was held goes first */
    if (pd->queue_freeze && !(r->flags & IORF_BYPASS_QUEUE) && hold(pd, iop)) {
        if (r->flags & IORF_SYNC_COMMAND)
            sync_wait(r);
        return;
    }
    start_iop(iop);
    if (r->flags & IORF_SYNC_COMMAND)
        sync_wait(r);
}

/* a request IOS_SendCommand prepared, to the top of its calldown list */
static void start_iop(struct iop *iop)
{
    struct dcb *pd = (struct dcb *)iop->physical_dcb;
    iop->calldown_ptr = pd->c.ptr_cd;
    call_down(iop);
}

/* ------------------------------------------------ our port: ATA disks */

/* The kernel's CD-ROM drives (ata.c's ATAPI): DCB_port_specific is
 * ATAPI0 + the atapi[] index. Blocks of 2048 bytes, read only. A disc
 * that changed answers IORS_UNCERTAIN_MEDIA once, so that the file
 * system mounts it again. */
#define ATAPI0 0x80

static u16 cd_status(u32 e)
{
    u32 key = e >> 16;
    return key == 2 ? ((e >> 8 & 0xFF) == 0x3A ? IORS_NO_MEDIA : IORS_NOT_READY) : key == 6 ? IORS_UNCERTAIN_MEDIA : IORS_MEDIA_ERROR;
}

/* a new disc since the last answer: told once; nothing read ahead from
 * the old one stays */
static int cd_changed(struct atapi_dev *c)
{
    if (!c->changed)
        return 0;
    c->changed = 0;
    kio_drop_all();
    return 1;
}

/* IOR_IDE_PASS_THROUGH, SMARTVSD.VXD's requests: the client's first usage
 * dword points to the task file, the data are whole sectors at the
 * buffer. As on Windows 98 a command the drive refuses is an invalid
 * command if data were to follow; without data the client reads the
 * error in the task file. */
static void ide_pass(struct ior *r, int (*pass)(u32, u8 *, u32, void *, int), u32 dev)
{
    if (!r->ureq[0] || ((r->flags & (IORF_CHAR_COMMAND | IORF_SCATTER_GATHER)) && r->xfer_count)) {
        r->status = IORS_INVALID_COMMAND;
        return;
    }
    int e = pass(dev, (u8 *)r->ureq[0], r->xfer_count, (void *)r->buffer_ptr, !(r->flags & IORF_DATA_IN));
    if (e < 0)
        r->status = IORS_DEVICE_ERROR;
    else if (e && r->xfer_count)
        r->status = IORS_INVALID_COMMAND;
}

/* Where a request's data are, piece by piece: the descriptors IOS built or
 * converted (in bytes), else the client's list (IORF_SCATTER_GATHER, in
 * blocks), else the buffer. */
struct pieces {
    const struct sgd *s;
    const struct bdsg *c;
    u32 n, block, left;             /* pieces, bytes in a block, blocks still to come */
    struct sgd one;
};

static void pieces_of(struct pieces *p, const struct ior *r, u32 block)
{
    p->s = (const struct sgd *)r->sgd_lin_phys;
    p->c = NULL;
    p->n = r->num_sgds;
    p->block = block;
    p->left = r->xfer_count;
    if (p->n && r->private_ios == r->sgd_lin_phys && !(r->flags & IORF_PHYS_SGDS))
        return;
    if (r->flags & IORF_SCATTER_GATHER) {
        p->c = (const struct bdsg *)r->buffer_ptr;
        p->n = 256;
    } else {
        p->one.buf = r->buffer_ptr;
        p->one.size = p->left * block;
        p->s = &p->one;
        p->n = 1;
    }
}

/* the next piece: its blocks and buffer; 0 at the end */
static int next_piece(struct pieces *p, u32 *blocks, void **buf)
{
    if (!p->n || !p->left)
        return 0;
    p->n--;
    *blocks = p->c ? p->c->count : p->s->size / p->block;
    *buf = (void *)(p->c ? p->c++->buf : p->s++->buf);
    if (*blocks > p->left)
        *blocks = p->left;
    p->left -= *blocks;
    return 1;
}

static void kport_cd(struct iop *iop, u32 i)
{
    struct ior *r = &iop->ior;
    struct atapi_dev *c = &atapi[i];
    u32 lba = r->start_addr[0];
    r->status = IORS_SUCCESS;
    switch (r->func) {
    case IOR_READ: case IOR_VERIFY: {
        u32 count = r->xfer_count, e = c->blocks ? 0 : atapi_ready(i);
        if (e) {
            r->status = cd_status(e);
            break;
        }
        if (cd_changed(c)) {
            r->status = IORS_UNCERTAIN_MEDIA;
            break;
        }
        if (lba + count > c->blocks || lba + count < lba) {
            r->status = IORS_INVALID_SECTOR;
            break;
        }
        if (r->func == IOR_VERIFY)
            break;
        struct pieces p;
        void *buf;
        pieces_of(&p, r, 2048);
        for (u32 n; next_piece(&p, &n, &buf); lba += n)
            if ((e = atapi_read(i, lba, n, buf)) != 0) {
                cd_changed(c);
                r->status = cd_status(e);
                break;
            }
        break;
    }
    case IOR_WRITE: case IOR_WRITEV:
        r->status = IORS_WRITE_PROTECT;
        break;
    case IOR_MEDIA_CHECK: case IOR_MEDIA_CHECK_RESET: {
        u32 e = atapi_ready(i);
        if (e)
            r->status = cd_status(e);
        else if (cd_changed(c))
            r->status = IORS_UNCERTAIN_MEDIA;
        break;
    }
    case IOR_FLUSH_DRIVE: case IOR_FLUSH_DRIVE_AND_DISCARD: case IOR_LOCK_MEDIA: case IOR_UNLOCK_MEDIA:
    case IOR_DOS_RESET: case IOR_SPIN_UP: case IOR_SPIN_DOWN: case IOR_CLEAR_QUEUE:
    case IOR_RESTART_QUEUE: case IOR_ABORT_QUEUE:
        break;
    case IOR_IDE_PASS_THROUGH:
        ide_pass(r, atapi_pass, i);
        break;
    default:
        r->status = IORS_INVALID_COMMAND;
    }
    complete(iop);
}

/* A removable USB disk left to a file system driver (W98RW_FATFSD):
 * DCB_port_specific is its number, DISK_USB0 on */
static int usb_unit(const struct dcb *pd) { return pd->port_specific >= DISK_USB0 && pd->port_specific < DISK_IOS0; }

/* the medium: IORS_SUCCESS the same, a new one told once */
static u16 usb_medium(u32 i)
{
    int m = usbmsd_ready(i);
    return !m ? IORS_SUCCESS : m == 1 ? IORS_UNCERTAIN_MEDIA : IORS_NO_MEDIA;
}

/* May a request for this volume touch the medium that is in? Not once
 * the drive said that another one may be there: the volume tracker, or
 * without one IFSMgr, has to look first. */
static int usb_right(const struct ior *r)
{
    struct vrp *v = vrp_known(r->req_vol_handle);
    return !v || (r->flags & IORF_BYPASS_VOLTRK) || (ios_vrp_current(v) && !(v->event_flags & VRP_ef_media));
}

static u32 kport_entry;             /* kport as the layers above call it (vmm_centry) */

/* the first sector of a request, on the disk */
static u64 iop_lba(const struct iop *iop, const struct dcb_common *od)
{
    const struct ior *r = &iop->ior;
    u64 lba = r->start_addr[0] | (u64)r->start_addr[1] << 32;
    if ((r->flags & IORF_LOGICAL_START_SECTOR) && !(r->flags & IORF_PARTITION_BIAS_ADDED) && od)
        lba += od->partition_start;
    return lba;
}

/* A request to its end, through the block cache */
static void carry_out(struct iop *iop)
{
    struct ior *r = &iop->ior;
    struct dcb *pd = (struct dcb *)iop->physical_dcb;
    struct dcb_common *od = is_dcb(iop->original_dcb) ? (struct dcb_common *)iop->original_dcb : NULL;
    if (is_dcb((u32)pd) && pd->port_specific >= ATAPI0 && pd->port_specific < ATAPI0 + atapi_count) {
        kport_cd(iop, pd->port_specific - ATAPI0);
        return;
    }
    if (!is_dcb((u32)pd) || (pd->port_specific >= ata_count && !usb_unit(pd))) {
        if (ios_log)
            kprintf("ios: kport: IOP %p names DCB %p\n", iop, pd);
        r->status = IORS_INVALID_COMMAND;
        complete(iop);
        return;
    }
    u32 dev = pd->port_specific, usb = (u32)usb_unit(pd);
    u64 lba = iop_lba(iop, od);
    if (od && (r->flags & IORF_LOGICAL_START_SECTOR))
        r->flags |= IORF_PARTITION_BIAS_ADDED;
    r->status = IORS_SUCCESS;
    switch (r->func) {
    case IOR_READ: case IOR_WRITE: case IOR_VERIFY: case IOR_WRITEV: {
        int write = r->func == IOR_WRITE || r->func == IOR_WRITEV;
        if (usb && !usb_right(r)) {
            r->status = IORS_WRONG_MEDIA;
            break;
        }
        if (usb && usbmsd_changed(dev - DISK_USB0) && (r->status = usb_medium(dev - DISK_USB0)) != IORS_SUCCESS)
            break;
        if (lba + r->xfer_count > disk_sectors(dev)) {
            r->status = IORS_INVALID_SECTOR;
            break;
        }
        if (r->func == IOR_VERIFY)
            break;                  /* the sectors are there: nothing more to check */
        struct pieces p;
        void *buf;
        pieces_of(&p, r, 512);
        for (u32 n; next_piece(&p, &n, &buf); lba += n) {
            if (usb && fsd_crowded()) {
                fsd_park(FSD_TURN, 0);
                if (!usb_right(r)) {    /* another disk may be in since then */
                    r->status = IORS_WRONG_MEDIA;
                    break;
                }
            }
            /* inside the cache (the kernel's FAT driver of a volume
             * IOS serves, fatfsd.c, writing or filling its sectors): the
             * disk itself, the cache cannot be entered twice and holds
             * those sectors already */
            int e = usb || bc_busy() ? disk_rw(dev, lba, n, buf, write)
                    : write ? bc_write(dev, (u32)lba, n, buf)
                            : bc_read(dev, (u32)lba, n, buf);
            if (write && (usb || bc_busy()))
                bc_wrote(dev);
            if (write && !bc_busy())
                fat_walk_forget();  /* it may have been a directory's sector */
            if (e) {
                r->status = usb && usbmsd_changed(dev - DISK_USB0) ? usb_medium(dev - DISK_USB0) : IORS_MEDIA_ERROR;
                if (r->status == IORS_SUCCESS)
                    r->status = IORS_MEDIA_ERROR;
                break;
            }
        }
        break;
    }
    case IOR_FLUSH_DRIVE: case IOR_FLUSH_DRIVE_AND_DISCARD:
        if (usb && !usb_right(r)) {
            r->status = IORS_WRONG_MEDIA;
            break;
        }
        /* a USB disk's sectors are not in the cache; inside the cache
         * (iosdisk_flush) they are written already */
        if (usb || bc_busy() ? bc_flush_drive(dev) : bc_flush((int)dev))
            r->status = IORS_DEVICE_ERROR;
        break;
    case IOR_MEDIA_CHECK: case IOR_MEDIA_CHECK_RESET:
        if (usb)
            r->status = usb_medium(dev - DISK_USB0);
        break;
    case IOR_LOCK_MEDIA:
    case IOR_UNLOCK_MEDIA: case IOR_DOS_RESET: case IOR_COMPUTE_GEOM: case IOR_SPIN_UP:
    case IOR_SPIN_DOWN: case IOR_CLEAR_QUEUE: case IOR_RESTART_QUEUE: case IOR_ABORT_QUEUE:
        break;
    case IOR_IDE_PASS_THROUGH:
        if (usb) {
            r->status = IORS_INVALID_COMMAND;
            break;
        }
        ide_pass(r, ata_pass, dev);
        break;
    default:
        r->status = IORS_INVALID_COMMAND;
    }
    complete(iop);
}

/* A file system driver's call that may be parked (fsdcall.c) sent a request
 * to a disk of the kernel's: what of it an IDE disk can do in the
 * background is waited for here, the others running. Then carry_out finds
 * the sectors in the cache or in a slot of kio.c, or the cache with room. */
#define WAITS_READ 6                /* our choice: as KIO_TRIES */
#define WAITS_ROOM 32               /* our choice: as ROOM_TRIES (kfsw32.c) */
static void iop_waits(struct iop *iop)
{
    struct ior *r = &iop->ior;
    struct dcb *pd = (struct dcb *)iop->physical_dcb;
    if (!is_dcb((u32)pd) || pd->port_specific >= ata_count || bc_busy())
        return;
    u32 dev = pd->port_specific, gen;
    if (r->func == IOR_READ) {
        u64 at = iop_lba(iop, is_dcb(iop->original_dcb) ? (struct dcb_common *)iop->original_dcb : NULL);
        if (at + r->xfer_count > disk_sectors(dev))
            return;
        for (u32 t = 0; t < WAITS_READ; t++) {
            struct pieces p;
            void *buf;
            u32 lba = (u32)at;
            pieces_of(&p, r, 512);
            gen = kio_gen;
            kio_probe_begin();
            for (u32 n; next_piece(&p, &n, &buf) && !bc_read(dev, lba, n, buf); lba += n)
                ;
            if (!kio_fetch())
                return;
            if (!kio_fetched(gen))
                fsd_park(FSD_DISK, gen);
        }
    } else if (r->func == IOR_WRITE || r->func == IOR_WRITEV) {
        u32 need = r->xfer_count + 8;
        for (u32 t = 0; t < WAITS_ROOM && bc_over(need) && bc_dirty_count() && !bc_past(r->xfer_count); t++) {
            gen = kio_gen;
            if (!bc_pump() || ata_idle())
                return;
            fsd_park(FSD_DISK, gen);
        }
    } else if (r->func == IOR_FLUSH_DRIVE || r->func == IOR_FLUSH_DRIVE_AND_DISCARD) {
        u32 state = bc_commit_begin(dev);
        while (state && (gen = kio_gen, bc_commit_step(&state)) == BC_WAIT)
            fsd_park(FSD_DISK, gen);
    }
}

/* Requests such calls sent, the oldest first: they are carried out where
 * the driver waits for one (fsd_wait) and at the end of its call, and the
 * others run in between. They are linked through IOP_reserved[1], as the
 * held ones. */
static struct iop *later;

static int later_for(u32 pd)
{
    struct iop *i = later;
    while (i && i->physical_dcb != pd)
        i = (struct iop *)i->res[1];
    return i != NULL;
}

int ios_has_later(void) { return later != NULL; }

int ios_later(void)
{
    struct iop *iop = later;
    if (!iop)
        return 0;
    later = (struct iop *)iop->res[1];
    iop->res[1] = 0;
    if (fsd_may_park())
        iop_waits(iop);
    carry_out(iop);
    if (fsd_may_park())
        fsd_park(FSD_TURN, 0);
    return 1;
}

/* The calldown routine at the bottom of the kernel's disks' DCBs. What an
 * event sends while such a call goes on waits with that call's, and what
 * it writes to a USB disk at any time (VFAT writes behind), unless the
 * event waits for it on the spot. */
static void kport(struct iop *iop)
{
    struct dcb *pd = (struct dcb *)iop->physical_dcb;
    if (fsd_may_park() || (!(iop->ior.flags & IORF_SYNC_COMMAND) && !kio_off() &&
                           (fsd_busy() || (is_dcb((u32)pd) && usb_unit(pd))))) {
        struct iop **p = &later;
        while (*p)
            p = (struct iop **)&(*p)->res[1];
        iop->res[1] = 0;
        *p = iop;
        return;
    }
    while (later_for((u32)pd))      /* a disk's requests keep their order */
        ios_later();
    carry_out(iop);
}

/* the kernel's IDE disk behind a volume, or -1 */
int ios_vrp_ata(const struct vrp *v)
{
    struct dcb *d = v ? dcb_named(v->device_handle) : NULL, *pd = d && is_dcb((u32)d) ? phys_dcb(d) : NULL;
    struct cd_entry *e = pd ? (struct cd_entry *)pd->c.ptr_cd : NULL;
    while (e && e->io_address != kport_entry)
        e = (struct cd_entry *)e->next;
    return e && pd->port_specific < ata_count ? (int)pd->port_specific : -1;
}

/* A new DCB of one of the kernel's own drives, with kport at its bottom:
 * its number for kport, block size (1 << shift) and model. The caller
 * adds what is its own and links it. */
static INIT struct dcb *own_dcb(u8 type, u32 port, u32 shift, const char *model, u32 flags)
{
    struct dcb *d = dcb_alloc(DCB_ALLOC);
    if (!d)
        return NULL;
    d->c.device_type = type;
    d->c.device_flags |= flags;
    d->c.apparent_blk_shift = (u8)shift;
    d->c.drive_lttr_equiv = 0xFF;
    d->bus_type = DCB_BUS_ESDI;
    d->max_xfer_len = (SGD_MAX - 2) * 4096;
    d->max_sg_elements = SGD_MAX;
    d->actual_blk_size = 1u << shift;
    d->bdd.subtype = type;
    d->bdd.flags = d->c.device_flags;
    d->bdd.apparent_blk_size = 1u << shift;
    d->port_specific = port;
    memset(d->vendor_id, ' ', sizeof d->vendor_id);
    memcpy(d->vendor_id, "GENERIC ", 8);
    memset(d->product_id, ' ', sizeof d->product_id);
    for (u32 k = 0; k < 16 && model[k]; k++)
        d->product_id[k] = (u8)model[k];
    memcpy(d->rev_level, "W98R", 4);
    memcpy(d->port_name, "KERNEL  ", 8);
    cd_insert(d, kport_entry, (u32)ios_iddb, 0, 0, DRP_ESDI_PD_BIT);
    return d;
}

static INIT void dcb_geometry(struct dcb *d, u64 sectors, u32 cyls, u32 heads, u32 spt)
{
    d->actual_sectors[0] = d->bdd.apparent_sectors[0] = (u32)sectors;
    d->actual_sectors[1] = d->bdd.apparent_sectors[1] = (u32)(sectors >> 32);
    d->actual_cyls = d->bdd.apparent_cyls = cyls;
    d->actual_heads = d->bdd.apparent_heads = heads;
    d->actual_spt = d->bdd.apparent_spt = spt;
}

/* the DCB of a removable USB disk left to a file system driver */
static INIT void usb_dcbs(void)
{
    for (u32 i = 0; i < USBD_MAX; i++) {
        u32 dev = DISK_USB0 + i;
        if (kfs_fsd_usb(dev) < 0)
            continue;
        struct dcb *d = own_dcb(DCB_type_disk, dev, 9, usbmsd_name(i), BDF_Writeable | BDF_Removable);
        if (!d)
            return;
        d->c.unit_number = (u8)dev;
        d->bus_type = DCB_BUS_SCSI;
        u32 n = (u32)usbmsd_sectors(i);
        dcb_geometry(d, n, n / (255 * 63), 255, 63);    /* SCSI's usual geometry */
        dcb_link(d);
        kprintf("ios: removable USB disk %u is DCB %p, through the kernel's driver\n", dev, d);
    }
}

static INIT void ata_dcbs(void)
{
    for (u32 i = 0; i < ata_count; i++) {
        struct ata_dev *a = &ata[i];
        if (a->card)
            continue;               /* a DCB cannot go again with its card */
        struct dcb *d = own_dcb(DCB_type_disk, i, 9, a->model,
                                BDF_Writeable | (a->bios ? BDF_Int13_Drive | DCB_DEV_INT13_CONFIGURED : 0));
        if (!d)
            return;
        d->c.unit_number = (u8)i;
        d->c.eid = (u32)a->id;
        d->c.eid_len = 1;
        d->bdd.int13 = a->bios;
        dcb_geometry(d, a->sectors, a->cyls, a->heads, a->spt);
        dcb_link(d);
        kprintf("ios: disk %u (BIOS %x) is DCB %p, through the kernel's driver\n", i, a->bios, d);
    }
}

/* A physical DCB of the kernel's own disks (kport at its bottom). */
static int ours(struct dcb *d)
{
    u32 n = cd_count(d);
    return n && cd_tab(d)[n - 1].io_address == kport_entry && (d->port_specific < ata_count || usb_unit(d));
}

/* --------------------------------------------- ILB service routines */

static struct drv *svc_drv;         /* whose AER runs (ISP_CREATE_DDB, _DCB) */

static u32 pick_letter(void)
{
    u32 used = 0x7 | picked | kfs_dos_letters();    /* A:, B:, C:, DOS's own */
    for (u32 i = 0; i < nvols; i++)
        used |= 1u << vols[i].drive;
    for (u32 i = 0; i < 32; i++)
        if (assoc[i])
            used |= 1u << i;
    for (u32 i = 3; i < 26; i++)
        if (!(used >> i & 1))
            return i;
    return 0xFF;
}

/* Is this a drive with removable disks that has its letter? DISKTSD asks
 * for more for such a drive as long as it gets them, whatever is on the
 * disk that is in now; ours has one. */
static int has_letter(u32 pdcb)
{
    struct dcb *pd = (struct dcb *)pdcb;
    if (!is_dcb(pdcb) || pd->c.device_type != DCB_type_disk || !(pd->c.device_flags & BDF_Removable))
        return 0;
    for (u32 l = 0; l < 32; l++)
        if (assoc[l] && assoc[l] != &pd->c && assoc[l]->physical_dcb == pdcb)
            return 1;
    return 0;
}

/* ILB_service_rtn: the ISP functions */
void __attribute__((used)) ios_service(struct isp *p)
{
    u32 f = p->func;
    p->result = 0;
    switch (f) {
    case ISP_CREATE_DDB: {
        struct isp_ddb_create *q = (void *)p;
        u32 size = q->size < sizeof(struct iddb) ? sizeof(struct iddb) : q->size;
        struct iddb *b = heap_alloc(size, 1);
        if (!b) {
            p->result = 1;
            break;
        }
        b->phys = V2P(b);
        struct drv *d = svc_drv ? svc_drv : cur_drv;
        if (d && d->dvt) {
            b->dvt = (u32)d->dvt;
            b->devnode = d->devnode;
            struct iddb **t = (struct iddb **)&d->dvt->ddb;
            while (*t)
                t = (struct iddb **)&(*t)->next;
            *t = b;
            d->dvt->device_cnt++;
        }
        q->ptr = (u32)b;
        if (ios_log)
            kprintf("ios: DDB %p, %u bytes\n", b, size);
        break;
    }
    case ISP_CREATE_DCB: {
        struct isp_dcb_create *q = (void *)p;
        struct dcb *d = nnew < 8 ? dcb_alloc(q->size) : NULL;
        if (!d) {
            p->result = 1;
            break;
        }
        d->c.device_flags |= DCB_DEV_MUST_CONFIGURE;
        new_dcbs[nnew++] = d;
        q->ptr = (u32)d;
        if (ios_log)
            kprintf("ios: DCB %p, %u bytes, calldown table %p\n", d, q->size, d->c.ptr_cd);
        break;
    }
    case ISP_CREATE_IOP: {
        struct isp_iop_create *q = (void *)p;
        u32 delta = q->delta_to_ior, header = __builtin_offsetof(struct iop, ior);
        /* The offset is from the start of the allocation. build_sgds
         * writes into IOS's expansion immediately before the header. */
        q->ptr = 0;
        if (delta < SGD_AREA + header || delta > q->size || q->size - delta < sizeof(struct ior)) {
            p->result = 1;
            break;
        }
        u32 iop_at = delta - header;
        u32 size = q->size + 64;    /* our margin */
        u8 *m = heap_alloc(size, 1);
        if (!m) {
            p->result = 1;
            break;
        }
        struct iop *iop = (struct iop *)(m + iop_at);
        iop->physical = V2P(iop);
        iop->timer = iop->timer_orig = IOP_TIMEOUT;
        /* the callback stack starts with IOS's own entry, as SendCommand
         * leaves it: a request sent with ILB_internal_request ends in
         * IOR_callback too (our reading) */
        own_callback(iop);
        q->ptr = (u32)m;
        if (ios_log)
            kprintf("ios: ISP_CREATE_IOP size %x delta %x flags %x -> %p (IOP %p)\n", q->size, delta, q->flags, m, iop);
        break;
    }
    case ISP_ALLOC_MEM: {
        struct isp_mem_alloc *q = (void *)p;
        q->ptr = (u32)heap_alloc(q->size ? q->size : 1, 1);
        if (!q->ptr)
            p->result = 1;
        break;
    }
    case ISP_DEALLOC_MEM:
        heap_free((void *)((struct isp_mem_dealloc *)p)->ptr);
        break;
    case ISP_INSERT_CALLDOWN: {
        struct isp_calldown *q = (void *)p;
        struct dcb *d = (struct dcb *)q->dcb;
        if (ios_log)
            kprintf("ios: ISP_INSERT_CALLDOWN dcb %p req %p ddb %p expan %u flags %x lgn %u\n", q->dcb, q->req, q->ddb, q->expan_len, q->flags, q->lgn);
        if (!d || !cd_insert(d, q->req, q->ddb, q->expan_len, q->flags, q->lgn))
            p->result = 1;
        break;
    }
    case ISP_ASSOCIATE_DCB: {
        struct isp_associate *q = (void *)p;
        u32 drv = (u8)q->drive;
        struct dcb_common *c = (struct dcb_common *)q->dcb;
        /* our choice: a physical disk's number is relative to the first
         * INT 13h hard disk; drive letters belong to logical DCBs, and to
         * the physical DCB of a CD-ROM (it has no partitions) */
        int cd = c->device_type == DCB_type_cdrom;
        if ((c->device_flags & DCB_DEV_PHYSICAL) && !cd && c->device_type != DCB_type_floppy && drv < 0x80)
            drv |= 0x80;
        if (drv >= 0x80 || ((c->device_flags & DCB_DEV_PHYSICAL) && !cd)) {
            ((struct dcb *)c)->bdd.int13 = (u8)drv;
            c->device_flags |= DCB_DEV_INT13_CONFIGURED;
        } else if (drv < 32) {
            assoc[drv] = c;
            c->drive_lttr_equiv = (u8)drv;
            c->cassoc++;
            kprintf("ios: drive %c: is DCB %p\n", 'A' + drv, c);
        } else {
            p->result = 1;
        }
        break;
    }
    case ISP_GET_DCB: {
        struct isp_dcb_get *q = (void *)p;
        q->dcb = q->drive < 32 ? (u32)assoc[q->drive] : 0;
        if (!q->dcb)
            p->result = 1;
        break;
    }
    case ISP_GET_FIRST_NEXT_DCB: {
        struct isp_first_next *q = (void *)p;
        struct dcb *x = q->cur ? (struct dcb *)((struct dcb *)q->cur)->c.next_dcb : dcb_head;
        if (q->cur && !is_dcb(q->cur))
            x = NULL;
        while (x && q->type != 0xFF && x->c.device_type != q->type)
            x = (struct dcb *)x->c.next_dcb;
        q->found = (u32)x;
        if (!x)
            p->result = 1;
        break;
    }
    case ISP_DEALLOC_DDB: {
        struct isp_ddb_dealloc *q = (void *)p;
        if (ios_log)
            kprintf("ios: ISP_DEALLOC_DDB %p\n", q->ddb);
        int found = 0;
        for (struct dvt *v = dvt_head; v && !found; v = (struct dvt *)v->next)
            for (struct iddb **t = (struct iddb **)&v->ddb; *t; t = (struct iddb **)&(*t)->next)
                if ((u32)*t == q->ddb) {
                    *t = (struct iddb *)(*t)->next;
                    v->device_cnt--;
                    found = 1;
                    break;
                }
        if (found)
            heap_free((void *)q->ddb);
        else
            p->result = 1;
        break;
    }
    case ISP_DESTROY_DCB: {
        struct dcb *d = (struct dcb *)((struct isp_dcb_destroy *)p)->dcb;
        if (!is_dcb((u32)d)) {
            p->result = 1;
            break;
        }
        for (u32 i = 0; i < nreg; i++)
            send_dcb_aep(regs[i].d, AEP_UNCONFIG_DCB, regs[i].layer, d, first_ddb(regs[i].d));
        dcb_unlink(d);
        for (u32 i = 0; i < 32; i++)
            if (assoc[i] && (assoc[i] == &d->c || assoc[i]->physical_dcb == (u32)d))
                assoc[i] = NULL;
        heap_free(d);
        break;
    }
    case ISP_QUERY_MATCHING_DCBS:
        ((struct isp_query_match *)p)->drives = 0;
        break;
    case ISP_QUERY_REMOVE_DCB: case ISP_DEVICE_REMOVED: case ISP_DEVICE_ARRIVED:
        break;
    case ISP_DISASSOCIATE_DCB: {
        u32 drv = ((struct isp_disassociate *)p)->drive;
        if (drv < 32 && assoc[drv]) {
            assoc[drv]->drive_lttr_equiv = 0xFF;
            if (assoc[drv]->cassoc)
                assoc[drv]->cassoc--;
            assoc[drv] = NULL;
        }
        break;
    }
    case ISP_DRIVE_LETTER_PICK: {
        struct isp_pick_letter *q = (void *)p;
        if (q->flags & ISP_PDL_FL_RELEASE) {
            if (q->letter[0] < 26)
                picked &= ~(1u << q->letter[0]);
            break;
        }
        u32 l = has_letter(q->pdcb) ? 0xFF : pick_letter();
        if (l == 0xFF) {
            p->result = 1;
            break;
        }
        picked |= 1u << l;
        q->letter[0] = q->letter[1] = (u8)l;
        break;
    }
    case ISP_BROADCAST_AEP:
        broadcast((void *)((struct isp_broadcast *)p)->aep);
        break;
    default:                        /* ISP_REGISTRY_READ, the LDM table: not kept */
        p->result = 1;
    }
    if (ios_log)
        kprintf("ios: ISP %u -> %u\n", f, p->result);
}

/* ILB_internal_request: EDI = IOP, EBX = DCB, EDX = the caller's calldown
 * routine (the next one below it gets the request) or 0 (the top). */
void __attribute__((used)) ios_ireq(struct iop *iop, struct dcb *dcb, u32 vector, u32 caller);
void __attribute__((used)) ios_ireq(struct iop *iop, struct dcb *dcb, u32 vector, u32 caller)
{
    if (ios_log)
        kprintf("ios: internal request from %p: IOP %p func %x flags %x sector %u count %u buffer %p -> DCB %p after %p\n", caller,
                iop, iop->ior.func, iop->ior.flags, iop->ior.start_addr[0], iop->ior.xfer_count,
                iop->ior.buffer_ptr, dcb, vector);
    struct dcb *pd = phys_dcb(dcb);
    struct cd_entry *t = cd_tab(pd);
    u32 n = cd_count(pd), at = 0;
    if (vector) {
        while (at < n && t[at].io_address != vector)
            at++;
        at++;
    }
    /* an IOP from ISP_CREATE_IOP or ISP_ALLOC_MEM may carry anything here:
     * our choice is to name the target DCB unless a valid one is set */
    if (!is_dcb(iop->physical_dcb))
        iop->physical_dcb = (u32)pd;
    if (!is_dcb(iop->original_dcb))
        iop->original_dcb = (u32)dcb;
    /* an IOP sent again after it completed has an empty callback stack
     * (the last completion took IOS's own entry): it gets that entry back */
    if (no_callback(iop))
        own_callback(iop);
    if (at >= n) {
        if (ios_log)
            kprintf("ios: no calldown below %p (%u entries)\n", vector, n);
        iop->ior.status = IORS_INVALID_COMMAND;
        complete(iop);
        return;
    }
    iop->calldown_ptr = (u32)&t[at];
    if (ios_log)
        kprintf("ios: -> %p (entry %u of %u at %p), physical DCB %p\n", t[at].io_address, at, n, t, iop->physical_dcb);
    struct ior *r = &iop->ior;
    if (r->flags & IORF_SYNC_COMMAND)
        r->flags &= ~IORF_SYNC_CMD_DONE;
    call_down(iop);
    if (r->flags & IORF_SYNC_COMMAND)
        sync_wait(r);
    if (ios_log)
        kprintf("ios: internal request IOP %p returns, status %x\n", iop, r->status);
}

/* ILB_io_criteria_rtn and ILB_int_io_criteria_rtn: the client's block
 * counts into byte counts and, where the device demands them, physical
 * addresses. 0 if the request now meets the device's constraints. */
static u32 criteria(struct iop *iop, struct dcb *pd)
{
    struct ior *r = &iop->ior;
    struct sgd *s = (struct sgd *)r->sgd_lin_phys;
    u32 bs = (r->flags & IORF_CHAR_COMMAND) ? 1 : (pd ? blk_size(pd) : 512);
    if (!s)
        return 0;
    for (u32 i = 0; i < r->num_sgds; i++)
        s[i].size *= bs;
    r->private_ios = (u32)s;
    if (!pd || !(pd->c.dmd_flags & (DCB_dmd_phys_sgd | DCB_dmd_phys_sgd_ptr)))
        return 0;
    if (pd->c.dmd_flags & DCB_dmd_phys_sgd) {
        for (u32 i = 0; i < r->num_sgds; i++) {
            u32 p0 = phys_of(s[i].buf);
            for (u32 off = 4096 - (s[i].buf & 4095); off < s[i].size; off += 4096)
                if (phys_of(s[i].buf + off) != p0 + off)
                    return 1;       /* not contiguous: the client must split it */
            if (p0 == ~0u)
                return 1;
        }
        for (u32 i = 0; i < r->num_sgds; i++)
            s[i].buf = phys_of(s[i].buf);
        r->flags |= IORF_PHYS_SGDS;
    }
    if (pd->c.dmd_flags & DCB_dmd_phys_sgd_ptr) {
        u32 lo = (u32)iop - pd->c.expansion_length, hi = (u32)iop + IOP_SIZE + SGD_AREA;
        if ((u32)s < lo || (u32)s >= hi)
            return 1;
        r->sgd_lin_phys = phys_of((u32)s);
    }
    return 0;
}

u32 __attribute__((used)) ios_icriteria(struct iop *iop)
{
    return criteria(iop, (struct dcb *)iop->physical_dcb);
}

u32 __attribute__((used)) ios_criteria(struct ior *r)
{
    struct vrp *v = (struct vrp *)r->req_vol_handle;
    return criteria(iop_of(r), v && is_dcb(v->device_handle) ? phys_dcb((struct dcb *)v->device_handle) : NULL);
}

/* ILB_enqueue_iop / ILB_dequeue_iop: two queues per physical DCB, as the
 * DDK describes: DCB_bdd_queue_asc and DCB_bdd_queue_desc, the current
 * one named by DCB_DEV_QUE_DESCEND. With DCB_q_fi_fo a request goes to
 * the end of the current queue. With DCB_q_sort (an elevator, our reading
 * of "special algorithm for disk") a request at or beyond the current
 * position (DCB_bdd_cur_pos, the start of the last dequeued request) in
 * the current direction joins the current queue in sector order, any
 * other the other queue, so the head sweeps one way and then back. The
 * links are in IOP_reserved[0] (our choice). Dequeueing takes the head of
 * the current queue; when that empties it, the other becomes current. */
static u32 q_key(struct iop *iop) { return iop->ior.start_addr[0]; }

void __attribute__((used)) ios_enqueue(struct iop *iop, struct dcb *d)
{
    int desc = (d->c.device_flags & DCB_DEV_QUE_DESCEND) != 0;
    iop->res[0] = 0;
    if (d->q_algo != DCB_q_sort) {
        u32 *p = desc ? &d->bdd.queue_desc : &d->bdd.queue_asc;
        while (*p)
            p = &((struct iop *)*p)->res[0];
        *p = (u32)iop;
        return;
    }
    u32 k = q_key(iop), cur = d->bdd.cur_pos[0];
    int to_desc = desc ? k <= cur : k < cur;    /* behind the head: the other sweep */
    u32 *p = to_desc ? &d->bdd.queue_desc : &d->bdd.queue_asc;
    /* ascending queue in increasing order, descending in decreasing;
     * equal keys keep their arrival order */
    while (*p && (to_desc ? q_key((struct iop *)*p) >= k : q_key((struct iop *)*p) <= k))
        p = &((struct iop *)*p)->res[0];
    iop->res[0] = *p;
    *p = (u32)iop;
}

u32 __attribute__((used)) ios_dequeue(struct dcb *d)
{
    int desc = (d->c.device_flags & DCB_DEV_QUE_DESCEND) != 0;
    u32 *cur = desc ? &d->bdd.queue_desc : &d->bdd.queue_asc;
    u32 *other = desc ? &d->bdd.queue_asc : &d->bdd.queue_desc;
    if (!*cur && *other) {          /* only the other queue has requests */
        u32 *t = cur;
        cur = other;
        other = t;
        d->c.device_flags ^= DCB_DEV_QUE_DESCEND;
    }
    struct iop *iop = (struct iop *)*cur;
    if (!iop)
        return 0;
    *cur = iop->res[0];
    iop->res[0] = 0;
    d->bdd.cur_pos[0] = q_key(iop);
    if (!*cur && *other)
        d->c.device_flags ^= DCB_DEV_QUE_DESCEND;
    return (u32)iop;
}

static void wait_ms(u32 ms)
{
    u32 start = vtd_ms();
    while (vtd_ms() - start < ms)
        __asm__ volatile("sti\n hlt\n cli" ::: "memory");
}

void __attribute__((used)) ios_wait10(void) { wait_ms(100); }

/* ---------------------------------------------------- registration */

static struct drv *drv_of(struct drp *p)
{
    for (u32 i = 0; i < ndrv; i++)
        if (drvs[i].drp == p || (p->aer && drvs[i].aer == p->aer))
            return &drvs[i];
    return NULL;
}

static struct dvt *new_dvt(struct drv *d)
{
    struct dvt *v = heap_alloc(sizeof *v, 1);
    if (!v)
        return NULL;
    v->aer = d->aer;
    v->ddb = 0;
    memcpy(v->name, d->name, 16);
    v->feature = d->feature;
    v->if_req = d->drp->if_req;
    v->bus_type = d->drp->bus_type;
    v->ref_data = d->drp->ref_data;
    v->load_handle = d->handle;
    struct dvt **t = &dvt_head;
    while (*t)
        t = (struct dvt **)&(*t)->next;
    *t = v;
    return v;
}

static void fill_ilb(struct ilb *l, const struct drv *d)
{
    if (!l)
        return;
    l->service_rtn = (u32)ios_ent_service;
    l->dprintf_rtn = (u32)ios_ent_dprintf;
    l->wait_10th_sec = (u32)ios_ent_wait10;
    l->internal_request = (u32)ios_ent_ireq;
    l->io_criteria_rtn = (u32)ios_ent_criteria;
    l->int_io_criteria_rtn = (u32)ios_ent_icriteria;
    l->dvt = d ? (u32)d->dvt : 0;
    l->ios_mem_virt = (u32)IDA;
    l->enqueue_iop = (u32)ios_ent_enqueue;
    l->dequeue_iop = (u32)ios_ent_dequeue;
    l->driver_numb = d ? (u8)(d - drvs) : 0xFF;
}

/* The DCB a successful AEP_DEVICE_INQUIRY describes: those the driver
 * made with ISP_CREATE_DCB, else a copy of the inquiry DCB. */
static void inquired(struct drv *d, struct dcb *inq, u32 ddb)
{
    u32 n = nnew;
    nnew = 0;
    if (!n) {
        struct dcb *x = dcb_alloc(DCB_ALLOC);
        if (!x)
            return;
        u32 keep_cd = x->c.ptr_cd;
        memcpy(x, inq, DCB_ALLOC);
        x->c.physical_dcb = (u32)x;
        x->c.ptr_cd = keep_cd;
        x->c.expansion_length = SGD_AREA;
        x->c.dmd_flags = 0;
        x->c.next_dcb = x->c.next_logical_dcb = 0;
        x->c.device_flags = (inq->c.device_flags | DCB_DEV_PHYSICAL | DCB_DEV_MUST_CONFIGURE) & ~DCB_DEV_LOGICAL;
        x->bdd.queue_asc = x->bdd.queue_desc = 0;
        new_dcbs[0] = x;
        n = 1;
    }
    for (u32 i = 0; i < n; i++) {
        struct dcb *x = new_dcbs[i];
        if (!x->dev_node)
            x->dev_node = d->devnode;
        x->next_ddb_dcb = ddb ? ((struct iddb *)ddb)->dcb : 0;
        if (ddb)
            ((struct iddb *)ddb)->dcb = (u32)x;
        if (!x->bdd.subtype)
            x->bdd.subtype = x->c.device_type;
        dcb_link(x);
        config_dcb(x, d, ddb);
    }
}

static int ddb_alive(struct drv *d, struct iddb *b)
{
    for (struct iddb *x = (struct iddb *)d->dvt->ddb; x; x = (struct iddb *)x->next)
        if (x == b)
            return 1;
    return 0;
}

/* Port registration at one layer: AEP_INITIALIZE (the driver makes its
 * DDBs), then AEP_DEVICE_INQUIRY for units 0..127 of each new DDB. */
static u32 port_register(struct drv *d, u32 layer)
{
    for (u32 again = 0; again < 8; again++) {
        struct dcb *inq = dcb_alloc(DCB_ALLOC);
        if (!inq)
            return DRP_ABORT;
        u32 before = d->dvt->device_cnt;
        struct aep_init a;
        memset(&a, 0, sizeof a);
        a.h.func = AEP_INITIALIZE;
        a.h.lgn = (u8)layer;
        a.ref_data = d->drp->ref_data;
        a.devnode = d->devnode;
        a.dcb = (u32)inq;
        svc_drv = d;
        nnew = 0;
        if (ios_log)
            kprintf("ios: %s: AEP_INITIALIZE, inquiry DCB %p (calldowns at %p), node %p\n", d->name, inq, inq->c.ptr_cd, d->devnode);
        u32 res = aer_call(d, &a);
        kprintf("ios: %s: AEP_INITIALIZE at layer %u: %x, %u DDB(s)\n", d->name, layer, res,
                d->dvt->device_cnt - before);
        if (res != AEP_SUCCESS || d->dvt->device_cnt == before) {
            svc_drv = NULL;
            heap_free(inq);
            return again ? DRP_REMAIN_RESIDENT : DRP_ABORT;
        }
        /* the DDBs this AEP_INITIALIZE made: the last device_cnt - before */
        struct iddb *made[8];
        u32 nm = 0;
        struct iddb *b = (struct iddb *)d->dvt->ddb;
        for (u32 k = 0; k < before && b; k++)
            b = (struct iddb *)b->next;
        for (; b && nm < 8; b = (struct iddb *)b->next)
            made[nm++] = b;
        for (u32 m = 0; m < nm; m++) {
            b = made[m];
            if (d->feature & DRP_FC_IO_FOR_INQ_AEP)
                send_dcb_aep(d, AEP_CONFIG_DCB, layer, inq, (u32)b);
            for (u32 unit = 0; unit < 128 && ddb_alive(d, b); unit++) {
                u32 cd = inq->c.ptr_cd, el = inq->c.expansion_length, dmd = inq->c.dmd_flags;
                memset(inq, 0, DCB_ALLOC);
                inq->c.physical_dcb = (u32)inq;
                inq->c.ptr_cd = cd;
                inq->c.expansion_length = el;
                inq->c.dmd_flags = dmd;
                inq->c.device_flags = DCB_DEV_PHYSICAL;
                inq->c.unit_number = (u8)unit;
                inq->unit_on_ctl = (u8)unit;    /* our choice: the same unit in both */
                inq->scsi_target_id = (u8)unit;
                inq->c.user_drvlet = 0xFFFF;
                inq->dev_node = d->devnode;
                nnew = 0;
                u32 r = send_dcb_aep(d, AEP_DEVICE_INQUIRY, layer, inq, (u32)b);
                if (r == AEP_NO_MORE_DEVICES)
                    break;
                if (r != AEP_SUCCESS) {
                    for (u32 i = 0; i < nnew; i++)
                        heap_free(new_dcbs[i]);
                    nnew = 0;
                    continue;
                }
                /* our choice: the type from the SCSI inquiry data when the
                 * port driver left DCB_device_type alone */
                if (!inq->c.device_type && (inq->inquiry_flags[0] & 0x1F))
                    inq->c.device_type = inq->inquiry_flags[0] & 0x1F;
                kprintf("ios: %s: unit %u: type %x \"%.8s %.16s\"\n", d->name, unit,
                        inq->c.device_type, inq->vendor_id, inq->product_id);
                inquired(d, inq, ddb_alive(d, b) ? (u32)b : 0);
            }
        }
        svc_drv = NULL;
        heap_free(inq);
        if (!(a.flags & AEP_BI_FL_SEND_CONFIG_AGAIN))
            break;
    }
    return DRP_REMAIN_RESIDENT;
}

/* Generic registration: AEP_INITIALIZE, then AEP_CONFIG_DCB for every DCB. */
static u32 generic_register(struct drv *d, u32 layer)
{
    struct aep_init a;
    memset(&a, 0, sizeof a);
    a.h.func = AEP_INITIALIZE;
    a.h.lgn = (u8)layer;
    a.ref_data = d->drp->ref_data;
    svc_drv = d;
    aer_call(d, &a);
    for (struct dcb *x = dcb_head; x; x = (struct dcb *)x->c.next_dcb)
        send_dcb_aep(d, AEP_CONFIG_DCB, layer, x, first_ddb(d));
    nnew = 0;
    svc_drv = NULL;
    return DRP_REMAIN_RESIDENT;
}

static u32 register_at(struct drv *d, u32 layer)
{
    u32 bit = 1u << layer, r;
    if (bit & DRP_NONCOMPLIANT_MASK)
        return DRP_REMAIN_RESIDENT;
    if (nreg < MAX_REG) {
        regs[nreg].d = d;
        regs[nreg].layer = (u8)layer;
        nreg++;
    }
    d->dvt->current_lgn = (u8)layer;
    r = (bit & DRP_PORT_MASK) ? port_register(d, layer) : generic_register(d, layer);
    if (r != DRP_REMAIN_RESIDENT && r != DRP_MINIMIZE)
        for (u32 i = 0; i < nreg; i++)
            if (regs[i].d == d && regs[i].layer == layer) {
                regs[i] = regs[--nreg];
                break;
            }
    return r;
}

/* IOS_Register(DRP) */
static void c_register(struct drp *p)
{
    if (!p)
        return;
    if (!p->lgn) {
        /* A client can ask for the linkage block alone. Its DRP may
         * be on the stack. Keep neither the pointer nor a driver slot. */
        if (p->ilb && !p->aer) {
            fill_ilb((struct ilb *)p->ilb, NULL);
            p->reg_result = DRP_REMAIN_RESIDENT;
        } else {
            p->reg_result = DRP_INVALID_LAYER;
        }
        return;
    }
    struct drv *d = drv_of(p);
    if (!d) {
        if (ndrv >= MAX_DRV) {
            p->reg_result = DRP_ABORT;
            return;
        }
        d = &drvs[ndrv++];
        memset(d, 0, sizeof *d);
        d->drp = p;
    }
    d->drp = p;
    d->lgn = p->lgn;
    d->aer = p->aer;
    d->ilb = p->ilb;
    d->feature = p->feature;
    if (d->handle)
        d->feature |= DRP_FC_DYNALOAD;
    memcpy(d->name, p->name, 16);
    d->name[16] = 0;
    for (int i = 15; i >= 0 && (d->name[i] == ' ' || !d->name[i]); i--)
        d->name[i] = 0;
    if (!d->dvt && !(d->dvt = new_dvt(d))) {
        p->reg_result = DRP_ABORT;
        return;
    }
    d->dvt->aer = d->aer;
    fill_ilb((struct ilb *)d->ilb, d);
    if (ios_log)
        kprintf("ios: %s: DRP %p, AER %p, ILB %p, DVT %p\n", d->name, p, d->aer, d->ilb, d->dvt);
    d->inited = 1;
    u32 r = DRP_REMAIN_RESIDENT;
    if (cur_drv == d) {
        r = register_at(d, cur_layer);
    } else {                        /* not loaded by us: every layer now, lowest first */
        for (int l = 31; l >= 0 && r == DRP_REMAIN_RESIDENT; l--)
            if (p->lgn >> l & 1)
                r = register_at(d, (u32)l);
    }
    p->reg_result = (u16)r;
    kprintf("ios: %s registered (load groups %x, layer %d): %u\n", d->name, p->lgn,
            cur_drv == d ? (int)cur_layer : -1, r);
}

/* IOS_deregister(DRP) */
static void c_deregister(struct drp *p)
{
    struct drv *d = p ? drv_of(p) : NULL;
    if (!d)
        return;
    d->dead = 1;
    for (u32 i = 0; i < nreg;)
        if (regs[i].d == d)
            regs[i] = regs[--nreg];
        else
            i++;
}

/* --------------------------------------------- volumes and the requestor */

/* A VRP per volume (IRS_GET_VRP), for the file systems: what an I/O
 * packet for the drive's device must look like, where its partition
 * starts, and whether the disc in the drive is still the volume's
 * (VRP_event_flags). A drive has one current VRP, the volume thought to
 * be in it; the others belong to discs that are out but have open files.
 * Our choice: VRP_device_handle is the physical DCB's DCB_bdd, which
 * IOS_SendCommand takes; VRP_logical_handle the drive's own DCB (the
 * logical one, or the physical one of a drive without partitions, such
 * as a CD-ROM). */
static struct vrp *vrps[32];        /* the current ones */
struct vrp_own {                    /* a VRP and what IOS remembers of it */
    struct vrp v;
    u32 drive;
    u8 created;                     /* the drivers heard AEP_CREATE_VRP */
};

/* p if it is a VRP of ours that still lives */
static struct vrp *vrp_known(u32 p)
{
    for (u32 v = p ? IDA->first_vrp : 0; v; v = ((struct vrp *)v)->next_vrp)
        if (v == p)
            return (struct vrp *)v;
    return NULL;
}

static struct dcb *drive_pdcb(u32 drive, struct dcb_common **lc)
{
    struct dcb_common *c = drive < 32 ? assoc[drive] : NULL;
    if (!c)
        return NULL;
    *lc = c;
    return is_dcb(c->physical_dcb) ? (struct dcb *)c->physical_dcb : (struct dcb *)c;
}

static int removable(struct dcb *pd)
{
    return (pd->c.device_flags & BDF_Removable) || pd->c.device_type == DCB_type_cdrom ||
           pd->c.device_type == DCB_type_floppy;
}

int ios_drive(u32 drive)
{
    struct dcb_common *c;
    struct dcb *pd = drive_pdcb(drive, &c);
    return !pd || !cd_count(pd) ? 0 : removable(pd) ? 2 : 1;
}

struct vrp *ios_get_vrp(u32 drive)
{
    struct dcb_common *c;
    struct dcb *pd = drive_pdcb(drive, &c);
    if (!pd || !cd_count(pd))
        return NULL;
    struct vrp_own *o = heap_alloc(sizeof *o, 1);
    if (!o)
        return NULL;
    struct vrp *v = &o->v;
    o->drive = drive;
    v->next_vrp = IDA->first_vrp;
    IDA->first_vrp = (u32)v;
    if (vrps[drive])                /* its disc is no longer known to be in the drive */
        vrps[drive]->event_flags |= VRP_ef_media;
    vrps[drive] = v;
    if (pd->c.device_type == DCB_type_cdrom)
        v->event_flags = VRP_ef_write_protected;
    v->demand_flags = pd->c.dmd_flags & (VRP_dmd_small_memory | VRP_dmd_word_align | VRP_dmd_dword_align |
                                         VRP_dmd_phys_sgd | VRP_dmd_phys_sgd_ptr);
    if (removable(pd))
        v->demand_flags |= VRP_dmd_removable_supp | VRP_dmd_lock_unlock_media | VRP_dmd_load_eject_media;
    u32 sg = pd->max_sg_elements ? pd->max_sg_elements : SGD_MAX;
    v->max_sgd = (u16)(sg > 17 ? 17 : sg);
    /* the packet: the expansion areas, then the IOP with its IOR */
    u32 size = IOP_SIZE + pd->c.expansion_length;
    v->max_req_size = (u16)(size > 0xFFFF ? 0xFFFF : size);
    v->delta_to_ior = pd->c.expansion_length + __builtin_offsetof(struct iop, ior);
    v->block_size = blk_size(pd);
    /* The CD-ROM stack can leave the disk defaults (512, shift 9).
     * Use the same data block size for the calldown and the VRP. */
    if (pd->c.device_type == DCB_type_cdrom && v->block_size == 2048 && pd->bdd.apparent_blk_size <= 2048) {
        pd->bdd.apparent_blk_size = 2048;
        pd->c.apparent_blk_shift = 11;
    }
    v->device_handle = (u32)&pd->bdd;
    if (c != &pd->c && ours(pd) && usb_unit(pd))
        c->partition_start = kfs_fsd_medium(drive);     /* of the medium that is in */
    v->partition_offset = c == &pd->c ? 0 : c->partition_start;
    v->logical_handle = (u32)c;
    c->vrp_ptr = (u32)v;
    return v;
}

int ios_vrp_current(struct vrp *v) { return vrps[((struct vrp_own *)v)->drive] == v; }

static void vrp_aep(u32 func, struct vrp *v)
{
    struct aep_vrp a;
    memset(&a, 0, sizeof a);
    a.h.func = (u16)func;
    a.vrp = (u32)v;
    a.drive = ((struct vrp_own *)v)->drive;
    broadcast(&a);
}

static void vrp_free(struct vrp *v)
{
    if (((struct vrp_own *)v)->created)
        vrp_aep(AEP_DESTROY_VRP, v);
    for (u32 *p = &IDA->first_vrp; *p; p = &((struct vrp *)*p)->next_vrp)
        if (*p == (u32)v) {
            *p = v->next_vrp;
            break;
        }
    for (u32 d = 0; d < 32; d++)
        if (vrps[d] == v)
            vrps[d] = NULL;
        else if (assoc[d] && assoc[d]->vrp_ptr == (u32)v)
            assoc[d]->vrp_ptr = 0;
    heap_free(v);
}

/* A volume was mounted, found again or given up (the four cases of
 * irs.h). The default volume, which stands in for a disc no file system
 * took, leaves the drive uncertain: the next access looks again. */
void ios_replace_vrp(u32 drive, u32 flags, struct vrp *old, struct vrp *new)
{
    if (drive >= 32)
        return;
    if (old)
        vrp_free(old);
    if (new) {
        vrps[drive] = new;
        struct dcb_common *c;
        if (drive_pdcb(drive, &c))
            c->vrp_ptr = (u32)new;
    }
    struct vrp *v = vrps[drive];
    if (v && (flags & IRS_V_R_DEF)) {
        if (new)
            v->event_flags |= VRP_ef_media_uncertain;
    } else if (v && (new || !old))
        v->event_flags &= ~(VRP_ef_media | VRP_ef_user_canceled);
    if (new && !old) {
        ((struct vrp_own *)new)->created = 1;
        vrp_aep(AEP_CREATE_VRP, new);
    }
}

/* What a request's end tells about the disc: none of the device's
 * volumes may be in it any more. */
static void vrp_media(struct ior *r, struct dcb *pd)
{
    if (!is_dcb((u32)pd) || (r->status != IORS_NO_MEDIA && r->status != IORS_UNCERTAIN_MEDIA))
        return;
    for (u32 v = IDA->first_vrp; v; v = ((struct vrp *)v)->next_vrp)
        if (((struct vrp *)v)->device_handle == (u32)&pd->bdd)
            ((struct vrp *)v)->event_flags |= VRP_ef_media;
}

/* A request of the kernel's file system drivers for a volume, synchronously,
 * as an FSD does with IOS_SendCommand. 0 or the IORS status. */
static int vrp_request(struct vrp *v, u32 func, u32 lba, u32 n, void *buf)
{
    u8 *m = heap_alloc(v->max_req_size + 64u, 1);
    if (!m)
        return IORS_MEMORY_ERROR;
    struct ior *r = (struct ior *)(m + v->delta_to_ior);
    r->func = (u16)func;
    r->flags = IORF_VERSION_002 | IORF_SYNC_COMMAND | IORF_LOGICAL_START_SECTOR;
    struct dcb_common *c = (struct dcb_common *)v->logical_handle;
    r->vol_designtr = c->drive_lttr_equiv;
    /* Until mount succeeds there is no FSD for VOLTRACK to notify
     * when a probe of the CD-ROM finds an empty drive. */
    if (c->device_type == DCB_type_cdrom && !v->fsd_entry)
        r->flags |= IORF_BYPASS_VOLTRK;
    r->start_addr[0] = lba;
    r->xfer_count = n;
    r->buffer_ptr = (u32)buf;
    r->req_vol_handle = (u32)v;
    send_command(r, v->device_handle);
    int st = r->status;
    heap_free(m);
    return st;
}

/* n blocks of the volume from block lba (relative to its partition) */
int ios_vrp_io(struct vrp *v, u32 lba, u32 n, void *buf, int write)
{
    return vrp_request(v, write ? IOR_WRITE : IOR_READ, lba, n, buf);
}

/* the drive's own cache onto the medium */
int ios_vrp_flush(struct vrp *v) { return vrp_request(v, IOR_FLUSH_DRIVE, 0, 0, NULL); }

/* the drive's IRS_GET_DRVINFO flags */
static u32 drive_flags(u32 drive)
{
    struct dcb_common *c;
    struct dcb *pd = drive_pdcb(drive, &c);
    if (!pd)
        return 0;
    u32 f = 0;
    if (pd->bdd.int13 >= 0x80 || (pd->c.device_flags & BDF_Int13_Drive))
        f |= IRS_DRV_INT13_DRIVE;
    if (removable(pd))
        f |= IRS_DRV_REMOVABLE;
    return f;
}

/* A request of IOS's own to a drive (media checks), for the volume v or
 * for the drive alone: synchronous, no data */
static u32 drive_cmd(u32 drive, u32 func, struct vrp *v)
{
    struct dcb_common *c;
    struct dcb *pd = drive_pdcb(drive, &c);
    if (!pd || !cd_count(pd))
        return IORS_NO_DEVICE;
    u32 size = IOP_SIZE + pd->c.expansion_length + 64;
    u8 *m = heap_alloc(size, 1);
    if (!m)
        return IORS_MEMORY_ERROR;
    struct iop *iop = (struct iop *)(m + pd->c.expansion_length);
    struct ior *r = &iop->ior;
    r->func = (u16)func;
    r->flags = IORF_VERSION_002 | IORF_SYNC_COMMAND;
    r->vol_designtr = (u8)drive;
    r->req_vol_handle = (u32)v;
    if (!v)                         /* no volume the volume tracker could ask the user for */
        r->flags |= IORF_BYPASS_VOLTRK;
    send_command(r, (u32)&pd->bdd);
    u32 st = r->status;
    heap_free(m);
    return st;
}

u32 ios_media_check(u32 drive, struct vrp *v) { return drive_cmd(drive, IOR_MEDIA_CHECK_RESET, v); }

void ios_mount_notify(u32 drive, struct vrp *v)
{
    struct aep_mount a;
    memset(&a, 0, sizeof a);
    a.h.func = AEP_MOUNT_NOTIFY;
    a.vrp = (u32)v;
    a.drive = a.effective = a.actual = drive;
    broadcast(&a);
}

/* IOS_Requestor_Service: the file systems' questions about drives */
static void c_requestor(struct irs *p)
{
    if (!p)
        return;
    p->result = IRS_SUCCESS;
    switch (p->func) {
    case IRS_GET_VRP: {
        struct irs_vrp_get *q = (void *)p;
        struct vrp *v = (q->dev_type & IRS_V_G_CHAR) ? NULL : ios_get_vrp(q->designtr);
        q->vrp = (u32)v;
        if (!v)
            p->result = IRS_V_G_NO_DEVICE;
        break;
    }
    case IRS_REPLACE_VRP: {
        struct irs_vrp_replace *q = (void *)p;
        if (!(q->flags & IRS_V_G_CHAR))
            ios_replace_vrp(q->designtr, q->flags, vrp_known(q->old_vrp), vrp_known(q->new_vrp));
        break;
    }
    case IRS_GET_DRVINFO: {
        struct irs_drv_get *q = (void *)p;
        if (q->letter >= 32 || !assoc[q->letter])
            p->result = IRS_V_G_NO_DEVICE;
        else
            q->flags = drive_flags(q->letter);
        break;
    }
    case IRS_MEDIA_CHECK_RESET: {
        struct irs_media_check *q = (void *)p;
        u32 st = ios_media_check(q->designtr, vrp_known(q->vrp));
        if (st == IORS_NO_DEVICE)
            p->result = IRS_V_G_NO_DEVICE;
        else if (st != IORS_SUCCESS)
            p->result = IRS_M_C_R_UNCERTAIN_MEDIA;
        break;
    }
    case IRS_GET_LOGICAL_DRVS: {
        struct irs_drivemap *q = (void *)p;
        u32 m = 0;
        for (u32 l = 0; l < 32; l++) {
            struct dcb_common *c;
            struct dcb *pd = drive_pdcb(l, &c);
            if (pd && pd->bdd.int13 == q->designtr)
                m |= 1u << l;
        }
        q->drivemap = m;
        break;
    }
    case IRS_MOUNT_NOTIFY: {
        struct irs_mount *q = (void *)p;
        ios_mount_notify(q->drive, (struct vrp *)q->vrp);
        break;
    }
    case IRS_QUERY_VOLUME_LOCK: case IRS_REAL_MODE_HANDOFF:
    case IRS_SET_CUR_FLP_UNIT:
        break;                      /* nothing for IOS to do (our choice) */
    default: {
        static u32 seen;
        if (p->func < 32 && !(seen >> p->func & 1)) {
            seen |= 1u << p->func;
            kprintf("ios: IOS_Requestor_Service %u: not supported\n", p->func);
        }
        p->result = IRS_V_G_NO_DEVICE;
    }
    }
    if (ios_log)
        kprintf("ios: IOS_Requestor_Service %u -> %x\n", p->func, p->result);
}

/* Drive letters for non-FAT partitions and FAT partitions explicitly
 * left to a file system driver (W98RW_FATFSD): a logical
 * DCB each, as a type-specific driver would make, so that an installable
 * file system can mount them. Our choice: primary partitions only, and
 * only those no driver gave a DCB already. */
static INIT int fat_or_ext(u8 t)
{
    static const u8 k[] = { 0x01, 0x04, 0x05, 0x06, 0x0B, 0x0C, 0x0E, 0x0F, 0x11, 0x14, 0x16, 0x1B, 0x1C,
                            0x1E, 0x85 };
    for (u32 i = 0; i < sizeof k; i++)
        if (t == k[i])
            return 1;
    return 0;
}

static INIT struct dcb_common *logical(struct dcb *pd, u32 l, u32 start, u8 type)
{
    struct dcb_common *c = l < 26 ? heap_alloc(sizeof *c + 16, 1) : NULL;
    if (!c)
        return NULL;
    c->physical_dcb = (u32)pd;
    c->ptr_cd = pd->c.ptr_cd;
    c->expansion_length = pd->c.expansion_length;
    c->device_flags = DCB_DEV_LOGICAL;
    c->partition_start = start;
    c->partition_type = type;
    c->apparent_blk_shift = 9;
    c->device_type = pd->c.device_type;
    c->sig = pd->c.sig;
    c->user_drvlet = 0xFFFF;
    c->drive_lttr_equiv = (u8)l;
    c->unit_number = pd->c.unit_number;
    assoc[l] = c;
    picked |= 1u << l;
    return c;
}

/* A removable USB disk has one drive, whatever medium is in it */
static INIT void usb_logical(struct dcb *pd)
{
    int l = kfs_fsd_usb(pd->port_specific);
    if (l < 0 || (assoc[l] && assoc[l]->physical_dcb == (u32)pd && assoc[l] != &pd->c))
        return;                     /* a type-specific driver made it */
    struct dcb_common *c = logical(pd, (u32)l, 0, 6);
    if (c)
        kprintf("ios: %c: is removable USB disk %u (DCB %p)\n", 'A' + l, pd->port_specific, c);
}

static INIT void own_logicals(void)
{
    for (struct dcb *pd = dcb_head; pd; pd = (struct dcb *)pd->c.next_dcb) {
        if (!ours(pd))
            continue;
        u32 dev = pd->port_specific;
        if (usb_unit(pd)) {
            usb_logical(pd);
            continue;
        }
        static u8 mbr[512];
        if (bc_read(dev, 0, 1, mbr) || mbr[510] != 0x55 || mbr[511] != 0xAA)
            continue;
        for (u32 i = 0; i < 4; i++) {
            const u8 *e = mbr + 446 + i * 16;
            u8 type = e[4];
            u32 start = rd32(e + 8), len = rd32(e + 12);
            int left = kfs_fsd_part(dev, start);    /* a FAT volume left to an FSD (W98RW_FATFSD) */
            if (!type || (fat_or_ext(type) && left < 0) || !start || !len)
                continue;
            int have = 0;
            for (u32 l = 0; l < 32; l++)
                if (assoc[l] && assoc[l]->physical_dcb == (u32)pd && assoc[l]->partition_start == start)
                    have = 1;
            if (have)
                continue;
            u32 l = left >= 0 ? (u32)left : pick_letter();
            struct dcb_common *c = logical(pd, l, start, type);
            if (!c)
                break;
            kprintf("ios: %c: is the partition of type %x at sector %u of disk %u (DCB %p)\n", 'A' + l, type,
                    start, dev, c);
        }
    }
}

/* ------------------------------------------------- timers and waits */

#define MAX_TO 16
static struct { u32 due, cb, ref; } tos[MAX_TO];
static u32 to_top;                  /* one past the last occupied time-out slot */
static u32 tick_half;
static int in_poll;

/* IOS_Set_Async_Time_Out: EAX = ms, EDX = reference data, ESI = callback;
 * the handle (or 0) back in ESI */
static void s_async_timeout(struct sregs *f)
{
    for (u32 i = 0; i < MAX_TO; i++)
        if (!tos[i].cb) {
            tos[i].due = vtd_ms() + f->eax;
            tos[i].cb = f->esi;
            tos[i].ref = f->edx;
            if (tos[i].cb && i >= to_top)
                to_top = i + 1;
            f->esi = (u32)&tos[i];
            vtd_arm();
            return;
        }
    f->esi = 0;
}

/* when the first of them is due (vtd_ms), for the timer; 0: none waits */
int ios_next_timeout(u32 *due)
{
    int any = 0;
    for (u32 i = 0; i < to_top; i++)
        if (tos[i].cb && (!any || (int)(tos[i].due - *due) < 0)) {
            any = 1;
            *due = tos[i].due;
        }
    return any;
}

static void timeouts(u32 now)
{
    for (u32 i = 0; i < to_top; i++)
        if (tos[i].cb && (int)(now - tos[i].due) >= 0) {
            u32 cb = tos[i].cb;
            struct cregs c = { 0, vmm_handle(&vms[0]), now - tos[i].due, tos[i].ref, 0, 0, 0 };
            tos[i].cb = 0;
            while (to_top && !tos[to_top - 1].cb)
                to_top--;
            vmm_call(cb, &c);
        }
}

/* The timer came while a VxD's own code ran (vm_irq_kernel) */
void ios_poll_async(void)
{
    if (to_top)
        timeouts(vtd_ms());
}

void ios_poll(void)
{
    if (in_poll)
        return;
    in_poll = 1;
    vxd_events++;
    u32 now = vtd_ms();
    timeouts(now);
    /* the drivers' periodic events (DRP_FC_HALF_SEC ... DRP_FC_4_SECS) */
    if (now - tick_half >= 500) {
        tick_half += 500;
        if (now - tick_half > 5000)
            tick_half = now;
        static u32 halves;
        halves++;
        for (u32 i = 0; i < ndrv; i++) {
            struct drv *d = &drvs[i];
            if (!d->inited || d->dead)
                continue;
            static const struct { u32 fc, div, func; } ev[] = {
                { DRP_FC_HALF_SEC, 1, AEP_HALF_SEC }, { 0x1000, 2, AEP_1_SEC },
                { DRP_FC_2_SECS, 4, AEP_2_SECS }, { DRP_FC_4_SECS, 8, AEP_4_SECS },
            };
            for (u32 k = 0; k < 4; k++)
                if ((d->feature & ev[k].fc) && halves % ev[k].div == 0) {
                    struct aep a = { (u16)ev[k].func, 0, first_ddb(d), d->dvt ? d->dvt->current_lgn : 0, { 0 } };
                    aer_call(d, &a);
                }
        }
    }
    vxd_events--;
    in_poll = 0;
    thawed();
}

void ios_timer(void)
{
    /* Keep the PIT sample in ios_poll even between driver events.
     * With only the sample at IRQ0 entry, successive reads can be a
     * whole period apart and vtd_ms loses the wrap (NFS II SE intro). */
    if (ndrv || to_top)
        ios_poll();
}

/* ------------------------------------------------------ the services */

static void s_version(struct sregs *f) { f->eax = 0x030A; f->eflags &= ~EFL_CF; }

static void s_find_int13(struct sregs *f)
{
    u8 unit = (u8)f->eax;
    for (struct dcb *x = dcb_head; x; x = (struct dcb *)x->c.next_dcb)
        if (x->bdd.int13 == unit && unit) {
            f->edi = (u32)&x->bdd;
            f->eflags &= ~EFL_CF;
            return;
        }
    f->eflags |= EFL_CF;
}

static void s_device_list(struct sregs *f) { f->edi = dcb_head ? (u32)&dcb_head->bdd : 0; }
static void s_send(struct sregs *f) { send_command((struct ior *)f->esi, f->edi); }

/* IOS_BD_Command_Complete: the request goes back up its callbacks */
static void s_bd_complete(struct sregs *f) { complete(iop_of((struct ior *)f->esi)); }
static void s_cf(struct sregs *f) { f->eflags |= EFL_CF; }
static void s_nop(struct sregs *f) { (void)f; }
/* IOS_Send_Next_Command: EDI = the DCB (or its DCB_bdd) */
static void s_send_next(struct sregs *f)
{
    struct dcb *d = dcb_named(f->edi);
    if (is_dcb((u32)d))
        release(phys_dcb(d));
}
static void s_signal(struct sregs *f) { vmm_signal_semaphore(f->eax); }
static void s_idle(struct sregs *f) { f->eax = 0; }

/* IOSMapIORSToI24: EAX = IORS code, ECX = function (only a media error
 * asks: a read or something else). The answers of Windows 98 SE's service
 * for every code of ior.h: the INT 24h code in the low byte, the byte
 * above it as SE gives it */
static void s_map_i24(struct sregs *f)
{
    switch (f->eax) {
    case IORS_SUCCESS: f->eax = 0; break;
    case IORS_INVALID_SECTOR: f->eax = 0x0408; break;
    case IORS_MEDIA_ERROR: f->eax = f->ecx ? 0x100A : 0x100B; break;
    case IORS_INVALID_COMMAND: f->eax = 0x0103; break;
    case IORS_NO_DEVICE: f->eax = 0x0101; break;
    case IORS_NO_MEDIA:
    case IORS_NOT_READY: f->eax = 0x8002; break;
    case IORS_UNCERTAIN_MEDIA:
    case IORS_WRONG_MEDIA: f->eax = 0x010F; break;
    case IORS_WRITE_PROTECT: f->eax = 0x0300; break;
    default: f->eax = 0x010C; break;
    }
}

/* IOSMapIORSToI21: ECX = IORS code. Also as SE's service answers: 0B0h
 * and up are INT 21h's lock and eject errors. (For success, which nobody
 * asks about, SE's gives 14h.) */
static void s_map_i21(struct sregs *f)
{
    static const u8 t[0x1C] = {     /* from IORS_INVALID_SECTOR (10h) */
        0x1B, 0x1F, 0x1F, 0x1F, 0x1E, 0x1F, 0x16, 0x14, 0x15, 0xA3, 0x1F, 0x1F, 0x0B, 0x08, 0x1F, 0x13,
        0x15, 0x1F, 0xB0, 0xB1, 0xB2, 0xB3, 0xB4, 0xB5, 0x1F, 0x28, 0x1F, 0x70,
    };
    u32 s = f->ecx;
    f->eax = s == IORS_SUCCESS ? 0 : s >= 0x10 && s < 0x10 + sizeof t ? t[s - 0x10] : 0x14;
}

/* IOS_wait: a stall of about us microseconds, spun on the PIT's count
 * (drivers call it for short bus delays, many times over) */
static void c_wait(u32 us)
{
    if (us >= 10000) {
        wait_ms(us / 1000);
        return;
    }
    u64 end = vtd_counts() + us * 1193u / 1000 + 1;     /* us < 10000: no overflow */
    while (vtd_counts() < end)
        __asm__ volatile("pause");
}
static u32 c_zero(void) { return 0; }

INIT void ios_services(void)
{
    static const struct builtin_svc s[] = {
        { 0x00, s_version },
        { 0x01, s_cf },             /* BD_Register_Device: BlockDev drivers are not supported */
        { 0x02, s_find_int13 },
        { 0x03, s_device_list },
        { 0x04, s_send },
        { 0x05, s_bd_complete },
        { 0x06, s_cf },             /* Synchronous_Command: "not supported, do not call" */
        { 0x09, svc_ok },             /* Exclusive_Access */
        { 0x0A, s_send_next },
        { 0x0B, s_async_timeout },
        { 0x0C, s_signal },
        { 0x0D, s_idle },
        { 0x0E, s_map_i24 },
        { 0x0F, s_map_i21 },
        { 0x10, s_nop },            /* PrintLog */
    };
    ios_log = vmm_flag("W98RW_IOSLOG");
    kport_entry = vmm_centry((u32)kport);
    vmm_builtin(&ios_ddb, ios_tab, NSVC, s, NELEM(s));
    ios_tab[0x07] = (u32)c_register;
    ios_tab[0x08] = (u32)c_requestor;
    ios_tab[0x11] = (u32)c_deregister;
    ios_tab[0x12] = (u32)c_wait;
    ios_tab[0x13] = (u32)c_zero;    /* _IOS_SpinDownDrives */
    ios_tab[0x14] = (u32)c_zero;    /* _IOS_query_udf_mount: no UDF volume */
    ios_ddb.init_order = 0x10000000;

    /* our own driver: the first DVT, the DDB of the kernel's disks */
    static struct drp self = { "XXXXXXXX", 1u << DRP_ESDI_PD_BIT, 0, 0, "IOS KERNEL DISK", 0, 0, 0, 0, 0, 0, { 0 }, 0 };
    struct drv *d = &drvs[ndrv++];
    memset(d, 0, sizeof *d);
    d->drp = &self;
    memcpy(d->name, "IOS", 4);
    d->dvt = new_dvt(d);
    ios_iddb = heap_alloc(sizeof *ios_iddb, 1);
    if (d->dvt && ios_iddb) {
        ios_iddb->phys = V2P(ios_iddb);
        ios_iddb->dvt = (u32)d->dvt;
        d->dvt->ddb = (u32)ios_iddb;
        d->dvt->device_cnt = 1;
    }
    d->dead = 1;                    /* no AER: it gets no events */
    IDA->ios_mem_phys = V2P(IDA);
    IDA->ios_counter = 2;
    IDA->platform = IDA_IS_ISA;
    IDA->logical_dev_map = (u32)ldm_mem;
    IDA->physical_dev_map = (u32)idm_mem;
    IDA->ios_mem_pool_size = sizeof ida_mem.room;
    u16 equip = (u16)(peek8(0x410) | peek8(0x411) << 8);
    IDA->num_floppies = (equip & 1) ? (u8)(((equip >> 6) & 3) + 1) : 0;
    for (u32 i = 0; i < ata_count; i++) {   /* the channels the kernel drives itself */
        if (ata[i].card || (!ata[i].sectors && (ata_atapi >> (ata[i].io != 0x1F0) & 1)))
            continue;               /* the BIOS's, with a CD-ROM drive: a port driver may take it */
        if (ata[i].io == 0x1F0)
            IDA->esdi_p_in_use = 1;
        else
            IDA->esdi_s_in_use = 1;
    }
    ata_dcbs();
    usb_dcbs();
    tick_half = vtd_ms();
}

/* Our choice: a partition the kernel gave a letter keeps that letter,
 * whatever letter the TSD gave its logical DCB (the TSD cannot see the
 * real-mode drive map, which is kept empty). */
static INIT void kfs_letters(void)
{
    for (u32 l = 0; l < 32; l++) {
        struct dcb_common *c = assoc[l];
        struct dcb *pd = c && is_dcb(c->physical_dcb) ? (struct dcb *)c->physical_dcb : NULL;
        if (c && ios_log)
            kprintf("ios: %c: DCB %p, physical %p, partition at %u, type %x\n", 'A' + l, c, c->physical_dcb,
                    c->partition_start, c->partition_type);
        if (!pd || pd == (struct dcb *)c || !ours(pd))
            continue;
        /* a mounted volume, or a FAT one left to an FSD (W98RW_FATFSD) */
        int left = usb_unit(pd) ? kfs_fsd_usb(pd->port_specific) : kfs_fsd_part(pd->port_specific, c->partition_start);
        u32 k = left >= 0 ? (u32)left : 32;
        for (u32 i = 0; i < nvols && k == 32; i++)
            if (vols[i].dev == pd->port_specific && vols[i].start == c->partition_start)
                k = vols[i].drive;
        if (k == l || k >= 32)
            continue;
        assoc[l] = NULL;
        picked &= ~(1u << l);
        if (assoc[k])
            assoc[k]->drive_lttr_equiv = 0xFF;
        assoc[k] = c;
        c->drive_lttr_equiv = (u8)k;
        kprintf("ios: drive %c: (DCB %p) is the kernel's %c:\n", 'A' + l, c, 'A' + k);
    }
}

/* ------------------------------------------------------------ booting */

#define IOSUBSYS "SYSTEM\\IOSUBSYS\\"
static INIT struct drv *load(const char *file, u32 devnode)
{
    char path[128];
    snprintf(path, sizeof path, "%s" IOSUBSYS "%s", vmm_windir(), file);
    struct ddb *vxd = NULL;
    u32 h = 0, e = vxdldr_load(path, 0, &vxd, &h);
    if (e) {
        kprintf("ios: %s not loaded (VXDLDR error %u)\n", path, e);
        return NULL;
    }
    if (!vxdldr_pending(h)) {
        kprintf("ios: %s was loaded already\n", file);
        return NULL;
    }
    struct drp *p = (struct drp *)vxd->ref_data;
    if (!p || (u32)p < KBASE || !p->lgn || ndrv >= MAX_DRV) {
        kprintf("ios: %s has no driver registration packet: not an IOS driver\n", file);
        vxdldr_init_done(h, 0);
        return NULL;
    }
    struct drv *d = &drvs[ndrv++];
    memset(d, 0, sizeof *d);
    d->drp = p;
    d->vxd = vxd;
    d->handle = h;
    d->lgn = p->lgn;
    d->devnode = devnode;
    memcpy(d->name, file, 12);
    kprintf("ios: %s loaded, load groups %x\n", file, p->lgn);
    return d;
}

static INIT void unload(struct drv *d)
{
    c_deregister(d->drp);
    d->dead = 1;
    if (d->handle) {
        kprintf("ios: %s unloads\n", d->name);
        vxdldr_unload_handle(d->handle);
        d->handle = 0;
    }
}

static void atapi_offer(void);

static INIT void boot_drivers(void)
{
    if (setting_is_off(vmm_getenv("W98RW_IOS"))) {
        kprintf("ios: W98RW_IOS=OFF: no IOS drivers loaded\n");
        return;
    }
    u32 first = ndrv;
    for (u32 ch = 0; ch < 2; ch++)
        if ((ata_atapi >> ch & 1) && !ata_shared(ch)) {     /* the port driver would take our disk too */
            u32 dn = configmg_ide_node(ch);
            if (dn)
                ata_irq_give(ch);   /* its IRQ goes to the port driver (VPICD) */
            if (dn && load("ESDI_506.PDR", dn))
                for (u32 i = 0; i < atapi_count; i++)
                    if (atapi[i].io == (ch ? 0x170 : 0x1F0))
                        atapi[i].taken = 1;     /* Windows 98's port driver has the channel */
        }
    ata_irq_start();                /* a channel no port driver took is the kernel's again */
    static char names[24][13];
    char pat[96];
    snprintf(pat, sizeof pat, "%s" IOSUBSYS "*.VXD", vmm_windir());
    u32 nf = vmm_list_files(pat, names, 24);
    for (u32 i = 0; i < nf; i++)
        load(names[i], 0);
    if (ndrv == first) {
        IDA->flags |= IDAF_BOOT_COMPLETE;
        return;
    }
    /* Sys_Dynamic_Device_Init once for every load group, the lowest
     * layer (the highest bit) first */
    for (int l = 31; l >= 0; l--)
        for (u32 i = first; i < ndrv; i++) {
            struct drv *d = &drvs[i];
            if (d->dead || !(d->lgn >> l & 1))
                continue;
            cur_drv = d;
            cur_layer = (u32)l;
            int ok = vmm_dyn_control(d->vxd, 0x1B);
            cur_drv = NULL;
            if (d->handle && vxdldr_pending(d->handle)) {
                vxdldr_init_done(d->handle, ok);
                if (!ok) {
                    kprintf("ios: %s failed Sys_Dynamic_Device_Init: unloaded\n", d->name);
                    c_deregister(d->drp);
                    d->dead = 1;
                    d->handle = 0;
                }
            }
        }
    atapi_offer();
    /* AEP_BOOT_COMPLETE once to every driver; AEP_FAILURE unloads it */
    for (u32 i = 0; i < ndrv; i++) {
        struct drv *d = &drvs[i];
        if (!d->inited || d->dead)
            continue;
        struct aep a = { AEP_BOOT_COMPLETE, 0, 0, d->dvt ? d->dvt->current_lgn : 0, { 0 } };
        u32 r = aer_call(d, &a);
        if (r == AEP_FAILURE && i >= first)
            unload(d);
    }
    kfs_letters();
    IDA->flags |= IDAF_BOOT_COMPLETE;
    u32 live = 0;
    for (u32 i = first; i < ndrv; i++)
        live += !drvs[i].dead;
    kprintf("ios: %u of %u driver(s) stay\n", live, ndrv - first);
}

/* The kernel's CD-ROM drives that no port driver took: a physical DCB
 * each. atapi_make runs before AEP_BOOT_COMPLETE, atapi_dcbs after the
 * disks' volumes have their letters. */
static INIT void atapi_make(void)
{
    for (u32 i = 0; i < atapi_count; i++) {
        struct atapi_dev *a = &atapi[i];
        if (a->taken || atapi_dcb[i])
            continue;
        struct dcb *d = own_dcb(DCB_type_cdrom, ATAPI0 + i, 11, a->model, BDF_Removable);
        if (!d)
            return;
        d->c.unit_number = (u8)i;
        d->c.device_flags2 = DCB_DEV2_ATAPI;
        d->unit_on_ctl = a->slave;
        d->c.eid = (u32)a->id;
        d->c.eid_len = 1;
        atapi_dcb[i] = d;
    }
}

/* Our choice: of the layers above only DRP_VSD_9 is told of these drives,
 * where SMARTVSD.VXD lists the drives it can ask (it takes none after
 * AEP_BOOT_COMPLETE). Windows 98's CD-ROM drivers would stay for them, and
 * need a port driver that takes SCSI requests. */
static INIT void atapi_offer(void)
{
    atapi_make();
    for (u32 i = 0; i < atapi_count; i++)
        for (u32 k = 0; k < nreg && atapi_dcb[i]; k++)
            if (regs[k].layer == DRP_VSD_9_BIT && !regs[k].d->dead)
                send_dcb_aep(regs[k].d, AEP_CONFIG_DCB, DRP_VSD_9_BIT, atapi_dcb[i], first_ddb(regs[k].d));
}

/* a drive letter of its own for each (it has no partitions) */
static INIT void atapi_dcbs(void)
{
    atapi_make();
    for (u32 i = 0; i < atapi_count; i++) {
        struct dcb *d = atapi_dcb[i];
        if (!d)
            continue;
        u32 l = pick_letter();
        if (l >= 26)
            return;
        d->c.drive_lttr_equiv = (u8)l;
        dcb_link(d);
        assoc[l] = &d->c;
        picked |= 1u << l;
        d->c.cassoc++;
        atapi[i].changed = 0;       /* the disc in the drive now is the first one */
        kprintf("ios: %c: is CD-ROM drive %u (DCB %p), through the kernel's driver\n", 'A' + l, i, d);
    }
}

INIT void ios_boot(void)
{
    boot_drivers();
    own_logicals();
    atapi_dcbs();
}

/* drive d (0 = A:) is a CD-ROM drive IOS knows */
int ios_drive_atapi(u32 d)
{
    struct dcb_common *c;
    struct dcb *pd = drive_pdcb(d, &c);
    if (!pd || pd->c.device_type != DCB_type_cdrom || !is_dcb((u32)pd) ||
        pd->port_specific < ATAPI0 || pd->port_specific >= ATAPI0 + atapi_count)
        return -1;
    return (int)(pd->port_specific - ATAPI0);
}

int ios_drive_cd(u32 d)
{
    struct dcb_common *c;
    struct dcb *pd = drive_pdcb(d, &c);
    return pd && pd->c.device_type == DCB_type_cdrom;
}
