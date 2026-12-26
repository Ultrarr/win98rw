/* SPDX-License-Identifier: GPL-2.0-or-later
 * CONFIGMG's device nodes at work. A driver of a card with several
 * functions makes a node for each (Create_DevNode) and says what it needs
 * (basic logical configurations). The Configuration Manager then finds the
 * node's driver in the registry, offers it the node, chooses resources
 * nobody else has and starts it (CONFIG_FILTER, CONFIG_START); drivers
 * stop, start again and remove nodes (Disable, Enable, Remove_SubTree) and
 * ask what is free. Nodes the kernel made for the devices it found
 * (configmg.c) can be stopped and started, and stay in the tree.
 *
 * Specification: docs/cleanroom/configmg.md, sections 7 and 8. */
#include "cmint.h"
#include "bootinfo.h"
#include "pccard.h"

#define ResType_Mask 0x7FFF             /* bit 15: ignored by the arbitrators */

#define DLVXD_LOAD_DEVLOADER 1

#define D0 1u                           /* CM_POWERSTATE_*: a bit for each state */
#define CONFIG_APM_UI_IS_ALLOWED 0x80000000u
#define CONFIG_APM_SET_D0 6u            /* D1-D3 follow */

/* ------------------------------------------------- calling the drivers */

/* handler(function, sub-function, to, about, reference data, flags):
 * CR_DEFAULT from a handler means it has nothing against it */
static u32 tell(struct devnode *d, u32 fn, u32 sub)
{
    if (!d->handler)
        return CR_SUCCESS;
    u32 r = vmm_ccall5(d->handler, fn, sub, (u32)d, d->refdata, 0);
    return r == CR_DEFAULT ? CR_SUCCESS : r;
}

static u32 tell_enum(struct devnode *to, u32 fn, u32 sub, struct devnode *about)
{
    if (!to || !to->enumh)
        return CR_SUCCESS;
    u32 r = vmm_ccall6(to->enumh, fn, sub, (u32)to, (u32)about, to->private_dw, 0);
    return r == CR_DEFAULT ? CR_SUCCESS : r;
}

/* ------------------------------------------------------- the arbitrator */

/* What the machine itself has: DMA controller, interrupt controllers,
 * timer, keyboard, clock; the IDE channels, the VGA, the floppy
 * controller, PCI's configuration ports. */
static const u16 sys_io[][2] = {
    { 0x000, 0x0FF }, { 0x170, 0x177 }, { 0x1F0, 0x1F7 }, { 0x376, 0x376 }, { 0x3B0, 0x3BB },
    { 0x3C0, 0x3DF }, { 0x3F0, 0x3F7 }, { 0x4D0, 0x4D1 }, { 0xCF8, 0xCFF },
};
#define SYS_IRQS 0xF147u                /* 0, 1, 2, 6, 8, 12-15 */
#define SYS_DMAS 0x14u                  /* 2 (floppy) and 4 (cascade) */

static u16 bda(u32 off) { return peek16(0x400 + off); }

/* the PCI functions: BARs as they are. A size is taken from the address
 * (our choice: a device in use must not have its BARs written to). */
static void pci_taken(u32 type, struct rlist *l, u32 *irqs)
{
    if (!pci_present())
        return;
    u32 old = inl(0xCF8);
    for (int i = 0, bus; (bus = cm_pci_bus((u32)i)) >= 0; i++)
        for (int at = -1; (at = pci_next((u32)bus, at)) >= 0;) {
            u32 dev = (u32)at >> 3, fn = (u32)at & 7, irq = pci_read((u32)bus, dev, fn, 0x3C);
            if (irqs && (irq >> 8 & 0xFF) && (irq & 0xFF) < 16)
                *irqs |= 1u << (irq & 0xFF);
            if (pci_read((u32)bus, dev, fn, 0x0C) >> 16 & 0x7F)
                continue;                   /* a bridge: no BARs of interest */
            for (u32 b = 0; l && b < 6; b++) {
                u32 v = pci_read((u32)bus, dev, fn, 0x10 + 4 * b);
                u32 io = v & 1, a = v & (io ? ~3u : ~15u), n = a & -a;
                u32 cap = io ? 0x100 : 0x4000000;
                if (a && a + 16 > a && io == (type == ResType_IO))
                    cm_rl_add(l, a, a + ((n > cap ? cap : n) - 1));
                if (!io && (v & 6) == 4)
                    b++;
            }
        }
    outl(0xCF8, old);
}

/* share[]: the IRQs others share, edge (0) and level triggered (1) */
struct taken { struct rlist *l; u32 mask, share[2]; u8 users[16]; };

/* What everybody but `self` has of a resource type. 0: no memory. */
static int taken(u32 type, const struct devnode *self, struct taken *t)
{
    memset(t, 0, sizeof *t);
    if (type == ResType_IO || type == ResType_Mem) {
        if (!(t->l = cm_rl_new()))
            return 0;
        if (type == ResType_IO) {
            for (u32 i = 0; i < NELEM(sys_io); i++)
                cm_rl_add(t->l, sys_io[i][0], sys_io[i][1]);
            for (u32 i = 0; i < 7; i++)     /* COM1-COM4, LPT1-LPT3 */
                if (bda(2 * i))
                    cm_rl_add(t->l, bda(2 * i), bda(2 * i) + 7u);
        } else {
            cm_rl_add(t->l, 0, 0xFFFFF + boot.ext_kb * 1024);
            cm_rl_add(t->l, 0xFEC00000u, ~0u);  /* APICs, the BIOS */
        }
        pci_taken(type, t->l, NULL);
        for (u32 i = 0, io, n, irq; type == ResType_IO && i <= PCCARD_SOCKETS; i++)
            if (pccard_has(i, &io, &n, &irq))
                cm_rl_add(t->l, io, io + n - 1);
    } else if (type == ResType_IRQ) {
        t->mask = SYS_IRQS;
        if (bda(0) == 0x3F8) t->mask |= 1u << 4;
        if (bda(2) == 0x2F8) t->mask |= 1u << 3;
        pci_taken(type, NULL, &t->share[1]);
        t->mask |= t->share[1];
        for (u32 i = 0, io, n, irq; i < PCCARD_SOCKETS; i++)
            if (pccard_has(i, &io, &n, &irq) && irq)
                t->mask |= 1u << irq;
    } else {
        t->mask = SYS_DMAS;
    }
    for (u32 i = 0; i < cm_nnodes; i++) {
        struct devnode *d = &cm_nodes[i];
        struct logconf *l = d == self || !d->id[0] || (d->problem && !d->active) ? NULL : cm_alloc_conf(d);
        for (struct resdes *r = l ? l->rd : NULL; r; r = r->next) {
            const u8 *p = r->data;
            if (r->type != type)
                continue;
            if (type == ResType_IO)
                cm_rl_add(t->l, *(const u16 *)(p + 4), *(const u16 *)(p + 6));
            else if (type == ResType_Mem)
                cm_rl_add(t->l, *(const u32 *)(p + 4), *(const u32 *)(p + 8));
            else if (type == ResType_IRQ) {
                u32 n = *(const u16 *)(p + 2) & 15, f = d->pci ? IRQD_SHARE | IRQD_LEVEL : *(const u16 *)p;
                t->share[0] &= ~(1u << n);
                t->share[1] &= ~(1u << n);
                if (f & IRQD_SHARE)
                    t->share[!!(f & IRQD_LEVEL)] |= 1u << n;
                t->mask |= 1u << n;
                t->users[n]++;
            } else {
                t->mask |= 1u << (p[1] & 7);
            }
        }
    }
    return 1;
}

u32 cm_irqs_in_use(void)
{
    struct taken t;
    taken(ResType_IRQ, NULL, &t);
    return t.mask;
}

int cm_io_in_use(u32 port)
{
    struct taken t;
    u32 a;
    if (!taken(ResType_IO, NULL, &t))
        return 1;
    int free = cm_rl_find(t.l, port, port, 1, ~0u, &a);
    cm_rl_free(t.l);
    return !free;
}

/* Fills in the "allocated" part of a copy of a resource descriptor. 0: a
 * conflict. A descriptor that asks for nothing stays as it is. */
static int choose(struct devnode *d, struct resdes *r)
{
    u8 *p = r->data;
    u32 type = r->type;
    struct taken t;
    if (type != ResType_IO && type != ResType_Mem && type != ResType_IRQ && type != ResType_DMA)
        return 1;                       /* no arbitrator of ours */
    if (!taken(type, d, &t))
        return 0;
    int ok = 0;
    if (type == ResType_IRQ && r->len >= 6) {
        u32 want = *(const u16 *)(p + 4), can = want & ~t.mask;
        u32 f = *(const u16 *)p;
        if (!can && (f & IRQD_SHARE))   /* with one triggered the same way only */
            can = want & t.share[!!(f & IRQD_LEVEL)];
        ok = !want || can;
        if (can)
            *(u16 *)(p + 2) = (u16)__builtin_ctz(can);
    } else if (type == ResType_DMA && r->len >= 3) {
        u32 can = p[2] & ~t.mask;
        ok = !p[2] || can;
        if (can)
            p[1] = (u8)__builtin_ctz(can);
    } else if (type == ResType_IO && r->len >= 12) {
        u32 n = *(const u16 *)p, a, size = 12;
        ok = !n;
        for (u32 i = 0; i < n && !ok && 12 + (i + 1) * size <= r->len; i++) {
            const u16 *q = (const u16 *)(p + 12 + i * size);    /* align, ports, min, max */
            if (cm_rl_find(t.l, q[2], q[3], q[1], 0xFFFF0000u | q[0], &a)) {
                *(u16 *)(p + 4) = (u16)a;
                *(u16 *)(p + 6) = (u16)(a + q[1] - 1);
                p[10] = p[12 + i * size + 10];
                p[11] = p[12 + i * size + 11];
                ok = 1;
            }
        }
    } else if (type == ResType_Mem && r->len >= 16) {
        u32 n = *(const u16 *)p, a, size = 20;
        ok = !n;
        for (u32 i = 0; i < n && !ok && 16 + (i + 1) * size <= r->len; i++) {
            const u32 *q = (const u32 *)(p + 16 + i * size);    /* align, bytes, min, max */
            if (cm_rl_find(t.l, q[2], q[3], q[1], q[0], &a)) {
                *(u32 *)(p + 4) = a;
                *(u32 *)(p + 8) = a + q[1] - 1;
                *(u16 *)(p + 12) = (u16)q[4];
                ok = 1;
            }
        }
    }
    if (t.l)
        cm_rl_free(t.l);
    return ok;
}

/* The allocated configuration out of l; 0: not all of it is free. */
static int allocate_from(struct devnode *d, const struct logconf *l)
{
    struct logconf *a = cm_lc_add(d, ALLOC_LOG_CONF, l->prio);
    int ok = a != NULL;
    for (struct resdes *r = l->rd; r && ok; r = r->next) {
        struct resdes *n = cm_rd_add(a, r->type, r->data, r->len);
        ok = n && ((r->type & ~ResType_Mask) || choose(d, n));
    }
    if (a && !ok)
        cm_lc_free(a);
    return ok;
}

static int has_conf(const struct devnode *d, u32 flags)
{
    const struct logconf *l = d->lc;
    while (l && l->flags != flags)
        l = l->next;
    return l != NULL;
}

/* The filtered configurations: copies of the basic ones, which the driver
 * and the enumerators may change in CONFIG_FILTER. */
static void copy_basic(struct devnode *d)
{
    for (struct logconf *l = d->lc, *n; l; l = n) {
        n = l->next;
        if (l->flags == FILTERED_LOG_CONF)
            cm_lc_free(l);
    }
    for (struct logconf *l = d->lc; l; l = l->next) {
        if (l->flags != BASIC_LOG_CONF)
            continue;
        struct logconf *f = cm_lc_add(d, FILTERED_LOG_CONF, l->prio);
        if (f)
            cm_lc_copy(f, l);
    }
}

/* Gives the node its resources: the first of its filtered configurations, in
 * the order of their priorities, that has all it asks for. A node with a
 * boot or allocated configuration and no other keeps that. An ISA Plug
 * and Play device keeps what the BIOS gave it if that is still free, as in
 * Windows 98 SE. */
static int allocate(struct devnode *d)
{
    u32 from = has_conf(d, FILTERED_LOG_CONF) ? FILTERED_LOG_CONF : BASIC_LOG_CONF;
    if (has_conf(d, ALLOC_LOG_CONF) || !has_conf(d, from))
        return 1;
    for (struct logconf *l = d->lc; l && d->csn; l = l->next)
        if (l->flags == BOOT_LOG_CONF && allocate_from(d, l))
            return 1;
    for (u32 prio = 0, next; prio != ~0u; prio = next) {
        next = ~0u;
        for (struct logconf *l = d->lc; l; l = l->next) {
            if (l->flags != from || l->prio < prio)
                continue;
            if (l->prio > prio) {
                if (l->prio < next)
                    next = l->prio;
                continue;
            }
            if (allocate_from(d, l))
                return 1;
        }
    }
    return 0;
}

static void give_back(struct devnode *d)        /* what allocate() gave */
{
    int basic = has_conf(d, BASIC_LOG_CONF);
    for (struct logconf *l = d->lc, *n; l && basic; l = n) {
        n = l->next;
        if (l->flags == ALLOC_LOG_CONF)
            cm_lc_free(l);
    }
}

/* ------------------------------------------------- start, stop, remove */

static void set_problem(struct devnode *d, u32 problem)
{
    d->problem = problem;
    if (problem)
        kprintf("configmg: %s has problem %u\n", d->id, problem);
}

/* the resources a node starts with, for the log */
static void log_conf(struct devnode *d)
{
    struct logconf *l = cm_alloc_conf(d);
    if (!l || !l->rd)
        return;
    kprintf("configmg: %s has", d->id);
    for (struct resdes *r = l->rd; r; r = r->next) {
        const u8 *p = r->data;
        if (r->type == ResType_Mem)
            kprintf(" memory %x-%x", *(const u32 *)(p + 4), *(const u32 *)(p + 8));
        else if (r->type == ResType_IO)
            kprintf(" I/O %x-%x", *(const u16 *)(p + 4), *(const u16 *)(p + 6));
        else if (r->type == ResType_IRQ)
            kprintf(" IRQ %u (flags %x)", *(const u16 *)(p + 2), *(const u16 *)p);
        else if (r->type == ResType_DMA)
            kprintf(" DMA %u", p[1]);
    }
    kprintf("\n");
}

/* CONFIG_START for the parent's enumerator and the driver */
static u32 run(struct devnode *d, u32 first)
{
    log_conf(d);
    if (d->csn)
        isapnp_program(d, 1);
    u32 cr = tell_enum(d->parent, CONFIG_START, first, d);
    if (!cr)
        cr = tell(d, CONFIG_START, first);
    kprintf("configmg: %s started: CR %x\n", d->id, cr);
    d->running = !cr;
    if (!cr) {
        d->st |= DN_NOT_FIRST_TIME;
        return 0;
    }
    give_back(d);
    if (d->csn)                         /* as the BIOS left it, for what works without a driver */
        isapnp_program(d, cm_alloc_conf(d) != NULL);
    return cr == CR_DEVICE_NOT_THERE ? CM_PROB_DEVICE_NOT_THERE : CM_PROB_FAILED_START;
}

static u32 start(struct devnode *d)
{
    copy_basic(d);
    u32 cr = tell(d, CONFIG_FILTER, 0);
    if (cr) {
        kprintf("configmg: %s: CONFIG_FILTER answered %x\n", d->id, cr);
        return CM_PROB_FAILED_FILTER;
    }
    for (struct devnode *p = d->parent; p; p = p->parent)
        if (tell_enum(p, CONFIG_FILTER, 0, d))
            return CM_PROB_FAILED_FILTER;
    d->st |= DN_FILTERED;
    if (!allocate(d))
        return CM_PROB_NORMAL_CONFLICT;
    return run(d, 1);
}

void cm_start_again(struct devnode *d)
{
    set_problem(d, allocate(d) ? run(d, 0) : CM_PROB_NORMAL_CONFLICT);
}

/* A new node: the VxD its driver key names. The device loader "*NAME" is
 * a loaded VxD that registers the handler, or has another VxD do it; our
 * own MMDEVLDR takes the VxD of Driver= (cm_offer_driver). */
static u32 offer(struct devnode *d)
{
    const char *loader = reg_str(config_dev_key(d->id, 1, NULL, 0), "DevLoader");
    if (!reg_str(config_dev_key(d->id, 0, NULL, 0), "Driver"))
        return CM_PROB_NOT_CONFIGURED;
    if (cm_disabled(d->id))
        return CM_PROB_DISABLED;
    if (loader && loader[0] == '*') {
        struct ddb *dd = vmm_dev_by_name(loader + 1);
        if (dd && !vmm_is_builtin(dd)) {
            u32 cr = CR_SUCCESS;
            vmm_control(dd, PNP_NEW_DEVNODE, (u32)d, DLVXD_LOAD_DEVLOADER, 0, 0, &cr);
            kprintf("configmg: %s offered to %.8s: CR %x\n", d->id, dd->name, cr);
            if (cr == CR_SUCCESS)
                d->driver = dd;
            return cr == CR_SUCCESS ? 0 : CM_PROB_DEVLOADER_FAILED;
        }
        if (!dd)
            return CM_PROB_DEVLOADER_NOT_FOUND;
    }
    return cm_offer_driver(d);
}

static u8 booted, busy;
static u32 process_proc, process_event;

static void process_run(struct sregs *f)
{
    (void)f;
    process_event = 0;
    cm_process();
}

void cm_later(struct devnode *d, u8 what)
{
    d->pend |= what;
    if (!process_proc)
        process_proc = vmm_thunk(0x33FFFE, process_run);
    if (booted && !busy && !process_event)
        process_event = vmmev_global_event(process_proc, 0);
}

INIT void cm_booted(void)
{
    cm_process();
    booted = 1;
    for (u32 i = 0; i < cm_nnodes; i++)
        if (cm_nodes[i].made && cm_nodes[i].running)
            tell(&cm_nodes[i], CONFIG_BEGIN_PNP_MODE, 0);
}

void cm_process(void)
{
    if (busy)
        return;                         /* its loop sees what is new */
    busy = 1;
    for (int again = 1; again;) {
        again = 0;
        for (u32 i = 0; i < cm_nnodes; i++) {
            struct devnode *d = &cm_nodes[i];
            u8 what = d->pend;
            if (!what || !d->id[0])
                continue;
            again = 1;
            d->pend = 0;
            if (what & CM_PEND_NEW) {
                d->problem = 0;
                u32 p = offer(d);
                if (!p && (d->handler || !d->driver))
                    p = start(d);
                set_problem(d, p);
                cm_dyn_key(d);
            } else if ((what & CM_PEND_START) && d->handler && !d->problem && !d->running) {
                cm_start_again(d);
            }
            if (d->running || !d->made) {
                /* a started bus or card says which nodes it has below it */
                if (what & (CM_PEND_NEW | CM_PEND_ENUM)) {
                    tell_enum(d, CONFIG_ENUMERATE, (what & CM_PEND_NEW) != 0, d);
                    if (d->running && cm_has_mf_children(d))
                        cm_mf_children(d);
                }
                d->st &= ~DN_NEED_TO_ENUM;
            }
        }
    }
    busy = 0;
}

typedef u32 node_fn(struct devnode *d, u32 sub);

/* fn for every node of the tree below and including d, children first;
 * stops at the first that refuses */
static u32 each(struct devnode *d, node_fn *fn, u32 sub)
{
    for (struct devnode *c = d->child, *n; c; c = n) {
        n = c->sibling;
        u32 r = each(c, fn, sub);
        if (r)
            return r;
    }
    return fn(d, sub);
}

static u32 test_one(struct devnode *d, u32 sub) { return d->running ? tell(d, CONFIG_TEST, sub) : 0; }

static u32 tested_one(struct devnode *d, u32 sub)
{
    if (d->running)
        tell(d, CONFIG_TEST_SUCCEEDED, sub);
    return 0;
}

static u32 stop_one(struct devnode *d, u32 sub)
{
    if (!d->running)
        return 0;
    if (d->pwr > D0) {                  /* it is stopped with its power on */
        tell(d, CONFIG_APM, CONFIG_APM_UI_IS_ALLOWED | CONFIG_APM_SET_D0);
        d->pwr = D0;
    }
    tell(d, CONFIG_STOP, sub);
    d->running = 0;
    give_back(d);
    if (d->csn)
        isapnp_program(d, 0);
    return 0;
}

static u32 remove_one(struct devnode *d, u32 sub)
{
    if (!d->made)
        return 0;
    tell(d, CONFIG_PREREMOVE, sub);
    tell(d, CONFIG_PREREMOVE2, sub);
    tell(d, CONFIG_REMOVE, sub);
    kprintf("configmg: %s removed\n", d->id);
    cm_node_free(d);
    return 0;
}

/* ------------------------------------------------------------ services */

u32 cm_query_remove(u32 dn, u32 fl)
{
    struct devnode *d = cm_dn(dn);
    if (!d) return CR_INVALID_DEVNODE;
    if (fl > 1) return CR_INVALID_FLAG;
    if (each(d, test_one, 1)) return CR_REMOVE_VETOED;
    return each(d, tested_one, 1);
}

/* The node goes, with all below it; nobody is asked. One the kernel made
 * for a device it found stays. */
u32 cm_remove(u32 dn, u32 fl)
{
    struct devnode *d = cm_dn(dn);
    if (!d) return CR_INVALID_DEVNODE;
    if (fl > 1) return CR_INVALID_FLAG;
    if (!d->made && !d->child) return CR_SUCCESS;
    return each(d, remove_one, 0);
}

/* flags: 0 ask the drivers first, 1 do not, 2 for good */
u32 cm_disable(u32 dn, u32 fl)
{
    struct devnode *d = cm_dn(dn);
    if (!d) return CR_INVALID_DEVNODE;
    if (fl > 3) return CR_INVALID_FLAG;
    if (d->problem || !d->running) return CR_SUCCESS;
    if (!fl && each(d, test_one, 0)) return CR_NOT_DISABLEABLE;
    each(d, tested_one, 0);
    each(d, stop_one, 1);
    set_problem(d, CM_PROB_DISABLED);
    return CR_SUCCESS;
}

u32 cm_enable(u32 dn, u32 fl)
{
    struct devnode *d = cm_dn(dn);
    if (!d) return CR_INVALID_DEVNODE;
    if (fl) return CR_INVALID_FLAG;
    if (d->problem != CM_PROB_DISABLED) return CR_SUCCESS;
    d->problem = 0;
    d->st |= DN_NEED_TO_ENUM;
    /* one that never ran, disabled in the device manager, has no handler yet */
    cm_later(d, d->handler ? CM_PEND_START : CM_PEND_NEW);
    for (struct devnode *c = d->child; c; c = c->sibling)
        if (c->handler && !c->problem)
            cm_later(c, CM_PEND_START);
    return CR_SUCCESS;
}

u32 cm_reenumerate(u32 dn, u32 fl)
{
    struct devnode *d = cm_dn(dn);
    if (!d) return CR_INVALID_DEVNODE;
    if (fl > 1) return CR_INVALID_FLAG;
    if (d->enumh)
        cm_later(d, CM_PEND_ENUM);
    return CR_SUCCESS;
}

/* Setup_DevNode, flags 0: the node's registry keys are in place now */
u32 cm_setup(u32 dn, u32 fl)
{
    struct devnode *d = cm_dn(dn);
    if (!d) return CR_INVALID_DEVNODE;
    if (fl > 3) return CR_INVALID_FLAG;
    if (!fl && d->made && !d->running && d->problem != CM_PROB_DISABLED)
        cm_later(d, CM_PEND_NEW);
    return CR_SUCCESS;
}

/* Before an enumerator makes its children again, and after: those it did
 * not make are gone. */
u32 cm_reset_marks(u32 dn, u32 fl)
{
    struct devnode *d = cm_dn(dn);
    if (!d) return CR_INVALID_DEVNODE;
    if (fl) return CR_INVALID_FLAG;
    for (struct devnode *c = d->child; c; c = c->sibling)
        c->st &= ~DN_HAS_MARK;
    return CR_SUCCESS;
}

u32 cm_remove_unmarked(u32 dn, u32 fl)
{
    struct devnode *d = cm_dn(dn);
    if (!d) return CR_INVALID_DEVNODE;
    if (fl) return CR_INVALID_FLAG;
    for (struct devnode *c = d->child, *n; c; c = n) {
        n = c->sibling;
        if (c->made && !(c->st & DN_HAS_MARK))
            each(c, remove_one, 0);
    }
    return CR_SUCCESS;
}

u32 cm_modify_rd(u32 *out, u32 rd, u32 type, const void *data, u32 len, u32 fl)
{
    struct logconf *l;
    struct resdes *r = cm_rd_of(rd, &l);
    if (!r) return CR_INVALID_RES_DES;
    if (!data) return CR_INVALID_POINTER;
    if (fl) return CR_INVALID_FLAG;
    if (len != r->len) {
        struct resdes *n = heap_alloc(sizeof *n + len, 1), **p = &l->rd;
        if (!n) return CR_OUT_OF_MEMORY;
        *n = *r;
        n->len = len;
        while (*p != r)
            p = &(*p)->next;
        *p = n;                         /* in its place */
        heap_free(r);
        r = n;
    }
    r->type = type;
    memcpy(r->data, data, len);
    if (out)
        *out = (u32)r->data;
    return CR_SUCCESS;
}

static const u8 free_size[] = { 0, 4, 4, 1, 24 };       /* by ResType_* */

u32 cm_free_size(u32 *size, u32 dn, u32 type, u32 fl)
{
    if (!cm_dn(dn)) return CR_INVALID_DEVNODE;
    if (!size) return CR_INVALID_POINTER;
    if (fl) return CR_INVALID_FLAG;
    if (!type || type >= sizeof free_size) return CR_NO_ARBITRATOR;
    *size = free_size[type];
    return CR_SUCCESS;
}

/* Memory and I/O: a range list of what is taken, which the caller frees.
 * DMA: a bit for each free channel. IRQ: bits of the free ones, of the
 * taken ones that can be shared, and how many share each. */
u32 cm_free_data(void *data, u32 len, u32 dn, u32 type, u32 fl)
{
    struct devnode *d = cm_dn(dn);
    struct taken t;
    if (!d) return CR_INVALID_DEVNODE;
    if (!data) return CR_INVALID_POINTER;
    if (fl) return CR_INVALID_FLAG;
    if (!type || type >= sizeof free_size) return CR_NO_ARBITRATOR;
    if (len < free_size[type]) return CR_BUFFER_SMALL;
    if (!taken(type, NULL, &t)) return CR_OUT_OF_MEMORY;
    if (type == ResType_Mem || type == ResType_IO) {
        *(u32 *)data = (u32)t.l;
    } else if (type == ResType_DMA) {
        *(u8 *)data = (u8)~t.mask;
    } else {
        struct { u16 free, share; u8 users[16]; u16 level, unused; } q = {
            (u16)~t.mask, (u16)(t.share[0] | t.share[1]), { 0 }, (u16)(inb(0x4D0) | inb(0x4D1) << 8), 0
        };
        memcpy(q.users, t.users, sizeof q.users);
        memcpy(data, &q, sizeof q);
    }
    return CR_SUCCESS;
}

/* Register_DevLoader: a VxD whose node the Configuration Manager could not
 * start for want of it is there now */
u32 cm_register_devloader(struct ddb *dd, u32 fl)
{
    if (!dd) return CR_INVALID_POINTER;
    if (fl) return CR_INVALID_FLAG;
    for (u32 i = 0; i < cm_nnodes; i++)
        if (cm_nodes[i].id[0] && cm_nodes[i].problem == CM_PROB_DEVLOADER_NOT_FOUND)
            cm_later(&cm_nodes[i], CM_PEND_NEW);
    return CR_SUCCESS;
}

/* Registry override configurations (LogConfig, ForcedConfig) are Windows'
 * own binary format, which nothing here writes. */
u32 cm_read_log_confs(u32 dn, u32 fl)
{
    struct devnode *d = cm_dn(dn);
    if (!d) return CR_INVALID_DEVNODE;
    if (fl) return CR_INVALID_FLAG;
    if (reg_open(config_dev_key(d->id, 0, NULL, 0), "LogConfig", 0))
        kprintf("configmg: %s: LogConfig in the registry is not read\n", d->id);
    return CR_SUCCESS;
}

/* What an enumerator knows about where the device is, kept for whoever
 * asks. A PCI function's own is its address. */
u32 cm_set_bus_info(u32 dn, u32 type, u32 len, const void *info, u32 fl)
{
    struct devnode *d = cm_dn(dn);
    if (!d) return CR_INVALID_DEVNODE;
    if (len && !info) return CR_INVALID_POINTER;
    if (fl) return CR_INVALID_FLAG;
    void *p = len ? heap_alloc(len, 0) : NULL;
    if (len && !p) return CR_OUT_OF_MEMORY;
    if (len)
        memcpy(p, info, len);
    if (d->businfo)
        heap_free(d->businfo);
    d->businfo = p;
    d->buslen = len;
    d->bustype = type;
    return CR_SUCCESS;
}

/* *size: the room at info; back comes what there is. Too little room is
 * no error, and nothing is copied. */
u32 cm_get_bus_info(u32 dn, u32 *type, u32 *size, void *info, u32 fl)
{
    struct devnode *d = cm_dn(dn);
    if (!d) return CR_INVALID_DEVNODE;
    if (fl > 1) return CR_INVALID_FLAG;
    u8 pci[4] = { d->bus, (u8)(d->dev << 3 | d->fn), 0, 0 };
    int own = d->pci && !d->bustype;
    u32 len = own ? sizeof pci : d->buslen;
    if (type)
        *type = own ? BusType_PCI : d->bustype;
    if (size) {
        if (info && len && *size >= len)
            memcpy(info, own ? pci : d->businfo, len);
        *size = len;
    }
    return CR_SUCCESS;
}

static int same(const char *a, const char *b, u32 n)
{
    while (n && *a == *b)
        a++, b++, n--;
    return !n;
}

/* Add_ID: another id to look for a driver by, in the node's hardware key */
u32 cm_add_id(u32 dn, const char *id, u32 fl)
{
    struct devnode *d = cm_dn(dn);
    if (!d) return CR_INVALID_DEVNODE;
    if (!id) return CR_INVALID_POINTER;
    if (fl > 1) return CR_INVALID_FLAG;
    const char *name = fl ? "CompatibleIDs" : "HardwareID";
    struct rkey *k = config_dev_key(d->id, 0, NULL, 1);
    const char *old = reg_str(k, name);
    u32 n = old ? strlen(old) : 0, m = strlen(id);
    for (u32 i = 0; i + m <= n; i++)        /* there already */
        if ((!i || old[i - 1] == ',') && (old[i + m] == ',' || !old[i + m]) && same(old + i, id, m))
            return CR_SUCCESS;
    char *s = heap_alloc(n + m + 2, 1);
    if (!k || !s) return CR_OUT_OF_MEMORY;
    if (n) {
        memcpy(s, old, n);
        s[n++] = ',';
    }
    memcpy(s + n, id, m);
    int e = reg_set_str(k, name, s);
    heap_free(s);
    return e ? CR_REGISTRY_ERROR : CR_SUCCESS;
}

/* CSConfigFlags of a node in a hardware profile: 0 is the current one,
 * n is HKLM\Config\<n>. A profile without the value has 0. */
static struct rkey *prof_key(const char *id, u32 cfg, int create)
{
    struct rkey *k;
    if (!cfg) {
        k = reg_predef(HKEY_CURRENT_CONFIG);
    } else {
        char p[12];
        snprintf(p, sizeof p, "Config\\%04u", cfg % 10000);
        k = reg_open(reg_predef(HKEY_LOCAL_MACHINE), p, 0);
    }
    k = k ? reg_open(k, "Enum", create) : NULL;
    return k ? reg_open(k, id, create) : NULL;
}

u32 cm_get_prof(const char *id, u32 cfg, u32 *value, u32 fl)
{
    if (!id || !value) return CR_INVALID_POINTER;
    if (fl) return CR_INVALID_FLAG;
    struct rval *v = reg_value(prof_key(id, cfg, 0), "CSConfigFlags");
    *value = 0;
    if (v)
        memcpy(value, v->data, v->len < 4 ? v->len : 4);
    return CR_SUCCESS;
}

u32 cm_set_prof(const char *id, u32 cfg, u32 value, u32 fl)
{
    if (!id) return CR_INVALID_POINTER;
    if (fl) return CR_INVALID_FLAG;
    struct rkey *k = prof_key(id, cfg, 1);
    return k && !reg_set(k, "CSConfigFlags", REG_BINARY, &value, sizeof value) ? CR_SUCCESS : CR_REGISTRY_ERROR;
}

/* --------------------------------------------------------------- power */

#define D_BITS 0xFu

/* The driver is told to put its device into the state, if it said that it
 * knows power states. */
u32 cm_set_power(u32 dn, u32 state, u32 fl)
{
    struct devnode *d = cm_dn(dn);
    if (!d) return CR_INVALID_DEVNODE;
    if (fl > 1 || (state & ~D_BITS)) return CR_INVALID_FLAG;
    if (!state || (state & (state - 1))) return CR_INVALID_DATA;
    u32 now = d->pwr ? d->pwr : D0;
    if (state == now || !((d->pwrcaps | D0) & state))
        return CR_SUCCESS;              /* not one of its states: it stays */
    if (!d->handler || !(d->st & DN_APM_DRIVER))
        return CR_FAILURE;
    u32 r = tell(d, CONFIG_APM, CONFIG_APM_UI_IS_ALLOWED | (CONFIG_APM_SET_D0 + (u32)__builtin_ctz(state)));
    if (r)
        return CR_FAILURE;
    d->pwr = (u8)state;
    return CR_SUCCESS;
}

u32 cm_get_power(u32 dn, u32 *state, u32 fl)
{
    struct devnode *d = cm_dn(dn);
    if (!d) return CR_INVALID_DEVNODE;
    if (!state) return CR_INVALID_POINTER;
    if (fl) return CR_INVALID_FLAG;
    *state = d->pwr ? d->pwr : D0;
    return CR_SUCCESS;
}

/* The states a bus and a driver say the device has: those all of them
 * know, and D0. */
u32 cm_set_pwrcaps(u32 dn, u32 caps, u32 fl)
{
    struct devnode *d = cm_dn(dn);
    if (!d) return CR_INVALID_DEVNODE;
    if (fl > 3) return CR_INVALID_FLAG;
    if (caps & ~D_BITS) return CR_INVALID_DATA;
    if (fl & 1)
        return CR_SUCCESS;              /* states it can wake from: not used */
    d->pwrcaps = (u8)((d->pwrset ? d->pwrcaps & caps : caps) | D0);
    d->pwrset = 1;
    return CR_SUCCESS;
}

u32 cm_get_pwrcaps(u32 dn, u32 *caps, u32 fl)
{
    struct devnode *d = cm_dn(dn);
    if (!d) return CR_INVALID_DEVNODE;
    if (!caps) return CR_INVALID_POINTER;
    if (fl > 1) return CR_INVALID_FLAG;
    *caps = fl ? 0 : d->pwrcaps | D0;
    return CR_SUCCESS;
}
