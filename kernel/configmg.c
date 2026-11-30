/* SPDX-License-Identifier: GPL-2.0-or-later
 * Plug and Play for VxDs: a built-in Configuration Manager (CONFIGMG,
 * device 33h) and multimedia device loader (MMDEVLDR, 44Ah).
 *
 * Windows 98 drivers of legacy ISA cards (Sound Blaster and friends) are
 * dynamic VxDs that do nothing until CONFIGMG hands them a device node
 * with its resources. The real CONFIGMG builds the device tree from the
 * registry, arbitrates resources and loads each node's "devloader", which
 * loads the driver. Here the tree is small and fixed:
 *
 *   HTREE\ROOT\0                   the root
 *     ROOT\*PNPB003\0000           a Sound Blaster, from BLASTER=A I D H P T
 *
 * and the node is offered to the first loaded VxD that drives it (a stand-
 * in for the registry's Driver= value): the VxD gets PNP_NEW_DEVNODE with
 * DLVXD_LOAD_DRIVER, registers a config handler (directly or through
 * MMDEVLDR) and then gets CONFIG_START. The resources are the node's
 * allocated logical configuration (CM_Get_Alloc_Log_Conf), also readable
 * as resource descriptors. Enumerators (sb16.vxd adds children for its OPL
 * and MPU-401 parts) can create nodes and give them logical configurations;
 * those are kept but nobody drives them yet.
 *
 * The registry (SYSTEM.REG, see config.c) says which VxD drives a node, as
 * in Windows 98: HKLM\Enum\<node id> has Driver=<Class>\NNNN, and that key
 * under ...\Services\Class has Driver= (the VxD file); DRVINST writes both
 * from a driver's INF. Without them the node goes to the first loaded VxD
 * that drives it. CM_Read/Write_Registry_Value work on the same keys. */
#include "kernel.h"
#include "vmmint.h"
#include "../common/reg.h"

#define CR_SUCCESS 0x00
#define CR_INVALID_POINTER 0x03
#define CR_INVALID_DEVNODE 0x05
#define CR_INVALID_LOG_CONF 0x07
#define CR_NO_SUCH_DEVNODE 0x0D
#define CR_NO_MORE_LOG_CONF 0x0E
#define CR_NO_MORE_RES_DES 0x0F
#define CR_FAILURE 0x13
#define CR_BUFFER_SMALL 0x1A
#define CR_NO_SUCH_VALUE 0x25

#define ResType_Mem 1
#define ResType_IO 2
#define ResType_DMA 3
#define ResType_IRQ 4

#define ALLOC_LOG_CONF 2
#define BOOT_LOG_CONF 3
#define PNP_NEW_DEVNODE 0x22
#define DLVXD_LOAD_DRIVER 2
#define CONFIG_START 1
#define CONFIG_START_FIRST_START 1

struct __attribute__((packed)) cmconfig {
    u16 nmem;
    u32 mem_base[9], mem_len[9];
    u16 mem_attr[9];
    u16 nio;
    u16 io_base[20], io_len[20];
    u16 nirq;
    u8 irq[7], irq_attr[7];
    u16 ndma;
    u8 dma[7];
    u16 dma_attr[7];
    u8 res[3];
};
_Static_assert(sizeof(struct cmconfig) == 216, "CMCONFIG is 216 bytes");

#define RD_MAGIC 0x73655244u        /* 'DRes' */
#define LC_MAGIC 0x666E434Cu        /* 'LCnf' */

struct resdes {                     /* the handle is the address of data[] */
    u32 magic;
    struct resdes *next;
    u32 type, len;
    u8 data[];
};

struct logconf {
    u32 magic;
    struct logconf *next;
    struct devnode *dn;
    u32 flags, prio;
    struct resdes *rd;
};

struct devnode {
    struct devnode *parent, *child, *sibling;
    char id[64];
    struct logconf *lc;
    u32 handler, refdata, drflags, enumh, private_dw;
    struct ddb *driver;
};

#define MAX_DEVNODES 16
static struct devnode nodes[MAX_DEVNODES];
static u32 nnodes;
static struct devnode *root;

static struct devnode *dn_of(u32 h)
{
    for (u32 i = 0; i < nnodes; i++)
        if (h == (u32)&nodes[i])
            return &nodes[i];
    return NULL;
}

static struct devnode *dn_new(const char *id, struct devnode *parent)
{
    if (nnodes >= MAX_DEVNODES)
        return NULL;
    struct devnode *d = &nodes[nnodes++];
    memset(d, 0, sizeof *d);
    u32 i = 0;
    for (; id[i] && i < sizeof d->id - 1; i++)
        d->id[i] = id[i];
    d->id[i] = 0;
    d->parent = parent;
    if (parent) {                   /* append, so children stay in order */
        struct devnode **p = &parent->child;
        while (*p)
            p = &(*p)->sibling;
        *p = d;
    }
    return d;
}

static struct logconf *lc_of(u32 h)
{
    for (u32 i = 0; i < nnodes; i++)
        for (struct logconf *l = nodes[i].lc; l; l = l->next)
            if (h == (u32)l)
                return l;
    return NULL;
}

static struct resdes *rd_of(u32 h, struct logconf **owner)
{
    for (u32 i = 0; i < nnodes; i++)
        for (struct logconf *l = nodes[i].lc; l; l = l->next)
            for (struct resdes *r = l->rd; r; r = r->next)
                if (h == (u32)r->data) {
                    *owner = l;
                    return r;
                }
    return NULL;
}

static struct logconf *lc_add(struct devnode *d, u32 flags, u32 prio)
{
    struct logconf *l = heap_alloc(sizeof *l, 1);
    if (!l)
        return NULL;
    l->magic = LC_MAGIC;
    l->dn = d;
    l->flags = flags;
    l->prio = prio;
    struct logconf **p = &d->lc;
    while (*p)
        p = &(*p)->next;
    *p = l;
    return l;
}

static struct resdes *rd_add(struct logconf *l, u32 type, const void *data, u32 len)
{
    struct resdes *r = heap_alloc(sizeof *r + len, 1);
    if (!r)
        return NULL;
    r->magic = RD_MAGIC;
    r->type = type;
    r->len = len;
    memcpy(r->data, data, len);
    struct resdes **p = &l->rd;
    while (*p)
        p = &(*p)->next;
    *p = r;
    return r;
}

/* The allocated configuration of a node, from its ALLOC (else BOOT)
 * logical configuration. */
static struct logconf *alloc_lc(struct devnode *d)
{
    struct logconf *boot = NULL;
    for (struct logconf *l = d->lc; l; l = l->next) {
        if (l->flags == ALLOC_LOG_CONF)
            return l;
        if (l->flags == BOOT_LOG_CONF && !boot)
            boot = l;
    }
    return boot;
}

static void to_cmconfig(struct logconf *l, struct cmconfig *c)
{
    memset(c, 0, sizeof *c);
    for (struct resdes *r = l ? l->rd : NULL; r; r = r->next) {
        const u8 *p = r->data;
        switch (r->type & 0x7FFF) {
        case ResType_IO:
            if (c->nio < 20) {
                u16 base = *(const u16 *)(p + 4), end = *(const u16 *)(p + 6);
                c->io_base[c->nio] = base;
                c->io_len[c->nio++] = (u16)(end - base + 1);
            }
            break;
        case ResType_IRQ:
            if (c->nirq < 7) {
                c->irq_attr[c->nirq] = (u8)*(const u16 *)p;
                c->irq[c->nirq++] = (u8)*(const u16 *)(p + 2);
            }
            break;
        case ResType_DMA:
            if (c->ndma < 7) {
                c->dma_attr[c->ndma] = p[0];
                c->dma[c->ndma++] = p[1];
            }
            break;
        case ResType_Mem:
            if (c->nmem < 9) {
                u32 base = *(const u32 *)(p + 8), end = *(const u32 *)(p + 12);
                c->mem_base[c->nmem] = base;
                c->mem_len[c->nmem++] = end - base + 1;
            }
            break;
        }
    }
}

static void add_io(struct logconf *l, u16 base, u16 n)
{
    struct __attribute__((packed)) {
        u16 count, type, base, end, flags;
        u8 alias, decode;
        u16 align, nports, min, max, rflags;
        u8 ralias, rdecode;
    } io = { 1, 12, base, (u16)(base + n - 1), 0, 4, 3,
             0xFFFF, n, base, (u16)(base + n - 1), 0, 4, 3 };
    rd_add(l, ResType_IO, &io, sizeof io);
}

static void add_irq(struct logconf *l, u8 irq)
{
    u16 d[4] = { 0, irq, (u16)(1u << irq), 0 };
    rd_add(l, ResType_IRQ, d, sizeof d);
}

static void add_dma(struct logconf *l, u8 ch)
{
    u8 d[4] = { (u8)(ch >= 4 ? 1 : 0), ch, (u8)(1u << ch), 0 };
    rd_add(l, ResType_DMA, d, sizeof d);
}

static void cpy(void *buf, u32 len, const char *s)
{
    char *b = buf;
    u32 i = 0;
    for (; s[i] && i + 1 < len; i++)
        b[i] = s[i];
    if (len)
        b[i] = 0;
}

static u32 slen(const char *s) { u32 n = 0; while (s[n]) n++; return n; }

static int seen(u32 n)
{
    static u8 bits[16];
    if (bits[n / 8] & (1u << (n % 8)))
        return 1;
    bits[n / 8] |= (u8)(1u << (n % 8));
    return 0;
}

/* ---------------------------------------------- CONFIGMG services (C) */

static u32 cm_get_parent(u32 *out, u32 dn, u32 fl)
{
    (void)fl;
    struct devnode *d = dn_of(dn);
    if (!out) return CR_INVALID_POINTER;
    if (!d) return CR_INVALID_DEVNODE;
    if (!d->parent) return CR_NO_SUCH_DEVNODE;
    *out = (u32)d->parent;
    return CR_SUCCESS;
}

static u32 cm_get_child(u32 *out, u32 dn, u32 fl)
{
    (void)fl;
    struct devnode *d = dn_of(dn);
    if (!out) return CR_INVALID_POINTER;
    if (!d) return CR_INVALID_DEVNODE;
    if (!d->child) return CR_NO_SUCH_DEVNODE;
    *out = (u32)d->child;
    return CR_SUCCESS;
}

static u32 cm_get_sibling(u32 *out, u32 dn, u32 fl)
{
    (void)fl;
    struct devnode *d = dn_of(dn);
    if (!out) return CR_INVALID_POINTER;
    if (!d) return CR_INVALID_DEVNODE;
    if (!d->sibling) return CR_NO_SUCH_DEVNODE;
    *out = (u32)d->sibling;
    return CR_SUCCESS;
}

static u32 cm_locate(u32 *out, const char *id, u32 fl)
{
    (void)fl;
    if (!out) return CR_INVALID_POINTER;
    if (!id || !*id) { *out = (u32)root; return CR_SUCCESS; }
    for (u32 i = 0; i < nnodes; i++) {
        const char *a = nodes[i].id, *b = id;
        while (*a && (*a & 0xDF) == (*b & 0xDF)) a++, b++;
        if (!*a && !*b) { *out = (u32)&nodes[i]; return CR_SUCCESS; }
    }
    return CR_NO_SUCH_DEVNODE;
}

static u32 cm_id_size(u32 *len, u32 dn, u32 fl)
{
    (void)fl;
    struct devnode *d = dn_of(dn);
    if (!d) return CR_INVALID_DEVNODE;
    *len = slen(d->id);
    return CR_SUCCESS;
}

static u32 cm_get_id(u32 dn, char *buf, u32 len, u32 fl)
{
    (void)fl;
    struct devnode *d = dn_of(dn);
    if (!d) return CR_INVALID_DEVNODE;
    cpy(buf, len, d->id);
    return slen(d->id) < len ? CR_SUCCESS : CR_BUFFER_SMALL;
}

static u32 cm_get_depth(u32 *out, u32 dn, u32 fl)
{
    (void)fl;
    struct devnode *d = dn_of(dn);
    if (!d) return CR_INVALID_DEVNODE;
    u32 n = 0;
    while (d->parent) d = d->parent, n++;
    *out = n;
    return CR_SUCCESS;
}

static u32 cm_get_private(u32 *out, u32 dn, u32 x, u32 fl)
{
    (void)x; (void)fl;
    struct devnode *d = dn_of(dn);
    if (!d) return CR_INVALID_DEVNODE;
    *out = d->private_dw;
    return CR_SUCCESS;
}

static u32 cm_set_private(u32 dn, u32 v, u32 x, u32 fl)
{
    (void)x; (void)fl;
    struct devnode *d = dn_of(dn);
    if (!d) return CR_INVALID_DEVNODE;
    d->private_dw = v;
    return CR_SUCCESS;
}

static u32 cm_create(u32 *out, const char *id, u32 parent, u32 fl)
{
    (void)fl;
    struct devnode *p = dn_of(parent);
    if (!out || !id) return CR_INVALID_POINTER;
    if (!p) return CR_INVALID_DEVNODE;
    for (struct devnode *c = p->child; c; c = c->sibling)
        if (!cm_locate(out, id, 0) && *out == (u32)c)
            return 0x10;            /* CR_ALREADY_SUCH_DEVNODE */
    struct devnode *d = dn_new(id, p);
    if (!d) return 2;               /* CR_OUT_OF_MEMORY */
    kprintf("configmg: new device node %s under %s\n", d->id, p->id);
    *out = (u32)d;
    return CR_SUCCESS;
}

static u32 cm_register_driver(u32 dn, u32 handler, u32 ref, u32 fl)
{
    struct devnode *d = dn_of(dn);
    if (!d) return CR_INVALID_DEVNODE;
    d->handler = handler;
    d->refdata = ref;
    d->drflags = fl;
    return CR_SUCCESS;
}

static u32 cm_register_enum(u32 dn, u32 handler, u32 fl)
{
    (void)fl;
    struct devnode *d = dn_of(dn);
    if (!d) return CR_INVALID_DEVNODE;
    d->enumh = handler;
    return CR_SUCCESS;
}

static u32 cm_add_empty_lc(u32 *out, u32 dn, u32 prio, u32 fl)
{
    struct devnode *d = dn_of(dn);
    if (!d) return CR_INVALID_DEVNODE;
    struct logconf *l = lc_add(d, fl & 7, prio);
    if (!l) return 2;
    if (out) *out = (u32)l;
    return CR_SUCCESS;
}

static u32 cm_free_lc(u32 lc, u32 fl)
{
    (void)fl;
    struct logconf *l = lc_of(lc);
    if (!l) return CR_INVALID_LOG_CONF;
    struct logconf **p = &l->dn->lc;
    while (*p != l) p = &(*p)->next;
    *p = l->next;
    for (struct resdes *r = l->rd, *n; r; r = n) { n = r->next; heap_free(r); }
    heap_free(l);
    return CR_SUCCESS;
}

static u32 cm_first_lc(u32 *out, u32 dn, u32 fl)
{
    struct devnode *d = dn_of(dn);
    if (!d) return CR_INVALID_DEVNODE;
    for (struct logconf *l = d->lc; l; l = l->next)
        if (l->flags == (fl & 7)) {
            if (out) *out = (u32)l;
            return CR_SUCCESS;
        }
    return CR_NO_MORE_LOG_CONF;
}

static u32 cm_next_lc(u32 *out, u32 lc, u32 fl)
{
    (void)fl;
    struct logconf *l = lc_of(lc);
    if (!l) return CR_INVALID_LOG_CONF;
    for (struct logconf *n = l->next; n; n = n->next)
        if (n->flags == l->flags) {
            if (out) *out = (u32)n;
            return CR_SUCCESS;
        }
    return CR_NO_MORE_LOG_CONF;
}

static u32 cm_add_rd(u32 *out, u32 lc, u32 type, const void *data, u32 len, u32 fl)
{
    (void)fl;
    struct logconf *l = lc_of(lc);
    if (!l) return CR_INVALID_LOG_CONF;
    struct resdes *r = rd_add(l, type, data, len);
    if (!r) return 2;
    if (out) *out = (u32)r->data;
    return CR_SUCCESS;
}

static u32 cm_free_rd(u32 *prev, u32 rd, u32 fl)
{
    (void)fl;
    struct logconf *l;
    struct resdes *r = rd_of(rd, &l);
    if (!r) return 6;               /* CR_INVALID_RES_DES */
    struct resdes **p = &l->rd, *before = NULL;
    while (*p != r) { before = *p; p = &(*p)->next; }
    *p = r->next;
    heap_free(r);
    if (prev) *prev = before ? (u32)before->data : (u32)l;
    return CR_SUCCESS;
}

/* Get_Next_Res_Des: after a log conf (its first) or after a res des. */
static u32 cm_next_rd(u32 *out, u32 cur, u32 type, u32 *ptype, u32 fl)
{
    (void)fl;
    struct logconf *l = lc_of(cur);
    struct resdes *r;
    if (l)
        r = l->rd;
    else if ((r = rd_of(cur, &l)))
        r = r->next;
    else
        return 6;
    for (; r; r = r->next)
        if (!type || (r->type & 0x7FFF) == type) {
            if (out) *out = (u32)r->data;
            if (ptype) *ptype = r->type;
            return CR_SUCCESS;
        }
    return CR_NO_MORE_RES_DES;
}

static u32 cm_rd_size(u32 *len, u32 rd, u32 fl)
{
    (void)fl;
    struct logconf *l;
    struct resdes *r = rd_of(rd, &l);
    if (!r) return 6;
    *len = r->len;
    return CR_SUCCESS;
}

static u32 cm_rd_data(u32 rd, void *buf, u32 len, u32 fl)
{
    (void)fl;
    struct logconf *l;
    struct resdes *r = rd_of(rd, &l);
    if (!r) return 6;
    memcpy(buf, r->data, len < r->len ? len : r->len);
    return len < r->len ? CR_BUFFER_SMALL : CR_SUCCESS;
}

static u32 cm_alloc_lc(struct cmconfig *c, u32 dn, u32 fl)
{
    struct devnode *d = dn_of(dn);
    if (!c) return CR_INVALID_POINTER;
    if (!d) return CR_INVALID_DEVNODE;
    struct logconf *l = NULL;
    for (struct logconf *x = d->lc; x; x = x->next)
        if (x->flags == ((fl & 1) ? BOOT_LOG_CONF : ALLOC_LOG_CONF)) { l = x; break; }
    if (!l)
        l = alloc_lc(d);
    to_cmconfig(l, c);
    return CR_SUCCESS;
}

static void key_of(struct devnode *d, const char *sub, u32 fl, char *out, u32 len)
{
    char k[160];
    u32 n = 0;
    const char *drv = (fl & 1) ? reg_str(config_dev_key(d->id, 0, NULL, 0), "Driver") : NULL;
    const char *a = (fl & 1) ? "System\\CurrentControlSet\\Services\\Class\\" : "Enum\\";
    while (*a && n < sizeof k - 1) k[n++] = *a++;
    for (const char *b = (fl & 1) ? (drv ? drv : "MEDIA\\0000") : d->id; *b && n < sizeof k - 1;)
        k[n++] = *b++;
    if (sub && *sub) {
        if (n < sizeof k - 1) k[n++] = '\\';
        while (*sub && n < sizeof k - 1) k[n++] = *sub++;
    }
    k[n] = 0;
    cpy(out, len, k);
}

static u32 cm_key_size(u32 *len, u32 dn, const char *sub, u32 fl)
{
    struct devnode *d = dn_of(dn);
    char k[160];
    if (!d) return CR_INVALID_DEVNODE;
    key_of(d, sub, fl, k, sizeof k);
    *len = slen(k) + 1;
    return CR_SUCCESS;
}

static u32 cm_get_key(u32 dn, const char *sub, char *buf, u32 len, u32 fl)
{
    struct devnode *d = dn_of(dn);
    if (!d) return CR_INVALID_DEVNODE;
    key_of(d, sub, fl, buf, len);
    return CR_SUCCESS;
}

/* CM_Read_Registry_Value: flags bit 0 = the driver (software) key */
static u32 cm_read_reg(u32 dn, const char *sub, const char *name, u32 type, void *buf, u32 *len, u32 fl)
{
    (void)type;
    struct devnode *d = dn_of(dn);
    if (!d)
        return CR_INVALID_DEVNODE;
    struct rval *v = reg_value(config_dev_key(d->id, fl & 1, sub, 0), name);
    kprintf("configmg: %s reads %s%s%s (%s): %s\n", d->id, sub ? sub : "",
            sub && *sub ? "\\" : "", name ? name : "(default)", (fl & 1) ? "software" : "hardware",
            v ? "found" : "none");
    if (!v)
        return CR_NO_SUCH_VALUE;
    if (!len)
        return CR_INVALID_POINTER;
    u32 cap = *len;
    *len = v->len;
    if (!buf || cap < v->len)
        return CR_BUFFER_SMALL;
    memcpy(buf, v->data, v->len);
    return CR_SUCCESS;
}

static u32 cm_write_reg(u32 dn, const char *sub, const char *name, u32 type, void *buf, u32 len, u32 fl)
{
    struct devnode *d = dn_of(dn);
    if (!d)
        return CR_INVALID_DEVNODE;
    struct rkey *k = config_dev_key(d->id, fl & 1, sub, 1);
    if (!k || reg_set(k, name, type, buf, len))
        return CR_FAILURE;
    return CR_SUCCESS;
}

static u32 cm_bus_info(u32 dn, u32 *type, u32 *size, void *info, u32 fl)
{
    (void)info; (void)fl;
    if (!dn_of(dn)) return CR_INVALID_DEVNODE;
    if (type) *type = 0;            /* BusType_None: a root-enumerated card */
    if (size) *size = 0;
    return CR_SUCCESS;
}

static u32 cm_status(u32 *status, u32 *problem, u32 dn, u32 fl)
{
    (void)fl;
    struct devnode *d = dn_of(dn);
    if (!d) return CR_INVALID_DEVNODE;
    if (status) *status = d->handler ? 0x0E : 0x02; /* DN_ROOT_ENUMERATED | DN_DRIVER_LOADED | DN_STARTED */
    if (problem) *problem = 0;
    return CR_SUCCESS;
}

static u32 cm_success(void) { return CR_SUCCESS; }

static void cm_unimpl(struct sregs *f)
{
    u32 n = f->id & 0x7FFF;
    if (!seen(n))
        kprintf("configmg: service %x is not implemented\n", n);
    f->eax = CR_FAILURE;
}

static void cm_version(struct sregs *f)
{
    f->eax = 0x0400;
    f->eflags &= ~EFL_CF;
}

/* ------------------------------------------------------------ MMDEVLDR */

/* Register_Device_Driver: EAX devnode, EBX config handler, ECX ref data */
static void mm_register(struct sregs *f)
{
    cm_register_driver(f->eax, f->ebx, f->ecx, 3);
}

static u32 mm_presence(u32 dn, const char *reg, u32 present)
{
    struct devnode *d = dn_of(dn);
    kprintf("mmdevldr: %s %s %s\n", d ? d->id : "?", reg ? reg : "", present ? "present" : "absent");
    return 1;
}

static u32 mm_false(void) { return 0; }
static u32 mm_true(void) { return 1; }

/* --------------------------------------------------------------- setup */

struct ddb configmg_ddb = { .req_device = 0x33, .name = "CONFIGMG" };
struct ddb mmdevldr_ddb = { .req_device = 0x44A, .name = "MMDEVLDR" };

void configmg_services(void)
{
    static u32 cm_tab[0x60], mm_tab[8];
    static const struct builtin_svc cms[] = { { 0, cm_version } };
    vmm_builtin(&configmg_ddb, cm_tab, 0x60, cms, 1);
    for (u32 i = 0; i < 0x60; i++)
        cm_tab[i] = vmm_thunk(0x330000 | i, cm_unimpl);
    cm_tab[0] = vmm_thunk(0x330000, cm_version);
    static const struct { u32 n; const void *fn; } c[] = {
        { 0x01, cm_success }, { 0x02, cm_locate }, { 0x03, cm_get_parent },
        { 0x04, cm_get_child }, { 0x05, cm_get_sibling }, { 0x06, cm_id_size },
        { 0x07, cm_get_id }, { 0x08, cm_get_depth }, { 0x09, cm_get_private },
        { 0x0A, cm_set_private }, { 0x0B, cm_create }, { 0x0E, cm_register_driver },
        { 0x0F, cm_register_enum }, { 0x15, cm_success }, { 0x16, cm_success },
        { 0x17, cm_success }, { 0x18, cm_add_empty_lc }, { 0x19, cm_free_lc },
        { 0x1A, cm_first_lc }, { 0x1B, cm_next_lc }, { 0x1C, cm_add_rd },
        { 0x1E, cm_free_rd }, { 0x1F, cm_next_rd }, { 0x21, cm_rd_size },
        { 0x22, cm_rd_data }, { 0x23, cm_success }, { 0x36, cm_status },
        { 0x3B, cm_alloc_lc }, { 0x3C, cm_key_size }, { 0x3D, cm_get_key },
        { 0x3E, cm_read_reg }, { 0x3F, cm_write_reg }, { 0x44, cm_bus_info },
    };
    for (u32 i = 0; i < sizeof c / sizeof c[0]; i++)
        cm_tab[c[i].n] = (u32)c[i].fn;

    static const struct builtin_svc mms[] = { { 0, mm_register } };
    vmm_builtin(&mmdevldr_ddb, mm_tab, 7, mms, 1);
    mm_tab[1] = (u32)mm_presence;
    mm_tab[2] = (u32)mm_true;       /* SetEnvironmentString */
    mm_tab[3] = (u32)mm_false;      /* GetEnvironmentString: none */
    mm_tab[4] = (u32)mm_true;
    mm_tab[5] = (u32)mm_true;
    mm_tab[6] = (u32)mm_true;       /* DeviceInitComplete */

    root = dn_new("HTREE\\ROOT\\0", NULL);
}

/* BLASTER=A220 I5 D1 H5 P330 T6 */
static int parse_blaster(const char *s, u32 *a, u32 *irq, u32 *d8, u32 *d16, u32 *mpu, u32 *t)
{
    *a = *irq = *d8 = *d16 = *mpu = *t = ~0u;
    while (*s) {
        char c = (char)(*s++ & 0xDF);
        int hex = c == 'A' || c == 'P';
        u32 v = 0, any = 0;
        for (;; s++) {
            u32 dg;
            if (*s >= '0' && *s <= '9') dg = (u32)(*s - '0');
            else if (hex && (*s & 0xDF) >= 'A' && (*s & 0xDF) <= 'F') dg = (u32)((*s & 0xDF) - 'A' + 10);
            else break;
            v = v * (hex ? 16 : 10) + dg;
            any = 1;
        }
        if (any) {
            if (c == 'A') *a = v;
            else if (c == 'I') *irq = v;
            else if (c == 'D') *d8 = v;
            else if (c == 'H') *d16 = v;
            else if (c == 'P') *mpu = v;
            else if (c == 'T') *t = v;
        }
        while (*s && *s != ' ') s++;
        while (*s == ' ') s++;
    }
    return *a != ~0u && *irq < 16 && *d8 < 8;
}

/* The drivers of the nodes: VxD file names, as Driver= in the registry,
 * in order of preference (TESTVXD.VXD is the kernel's test VxD). */
static const struct { const char *pnp, *files[3]; } drivers[] = {
    { "*PNPB003", { "SB16.VXD", "MSSBLST.VXD", "TESTVXD.VXD" } },
};

static int same_file(const char *a, const char *b)
{
    while (*a && (*a & 0xDF) == (*b & 0xDF)) a++, b++;
    return !*a && !*b;
}

/* Offers a node to a driver: PNP_NEW_DEVNODE, then CONFIG_START through
 * the config handler it registers. */
static void start_node(struct devnode *d, struct ddb *dd, const char *file)
{
    u32 eax = CR_SUCCESS;
    vmm_control(dd, PNP_NEW_DEVNODE, (u32)d, DLVXD_LOAD_DRIVER, 0, 0, &eax);
    if (!d->handler) {
        kprintf("configmg: %s did not take %s (CR %x)\n", file, d->id, eax);
        return;
    }
    d->driver = dd;
    u32 cr = vmm_ccall5(d->handler, CONFIG_START, CONFIG_START_FIRST_START, (u32)d, d->refdata, 0);
    kprintf("configmg: %s started by %s: CR %x\n", d->id, file, cr);
}

/* After the static VxDs are initialised: build the tree and start the
 * drivers of its nodes. */
void configmg_boot(struct ddb *const *devs, const char *const *files, u32 n)
{
    const char *bl = vmm_getenv("BLASTER");
    u32 a, irq, d8, d16, mpu, t;
    if (!root || !bl || !parse_blaster(bl, &a, &irq, &d8, &d16, &mpu, &t))
        return;
    const char *pnp = drivers[0].pnp;
    char id[40] = "ROOT\\";
    u32 k = 5;
    for (const char *p = pnp; *p; p++) id[k++] = *p;
    for (const char *p = "\\0000"; *p; p++) id[k++] = *p;
    id[k] = 0;
    struct devnode *d = dn_new(id, root);
    if (!d)
        return;
    for (u32 pass = 0; pass < 2; pass++) {
        struct logconf *l = lc_add(d, pass ? ALLOC_LOG_CONF : BOOT_LOG_CONF, 1);
        if (!l)
            return;
        add_io(l, (u16)a, 16);
        if (mpu != ~0u)
            add_io(l, (u16)mpu, 2);
        add_io(l, 0x388, 4);
        add_irq(l, (u8)irq);
        add_dma(l, (u8)d8);
        if (d16 < 8 && d16 != d8)
            add_dma(l, (u8)d16);
    }
    kprintf("configmg: %s: I/O %x, IRQ %u, DMA %u/%u (BLASTER)\n", d->id, a, irq, d8, d16 < 8 ? d16 : d8);

    /* the registry's driver for the node, loaded if it is not yet */
    struct rkey *sk = config_dev_key(d->id, 1, NULL, 0);
    const char *rdrv = reg_str(sk, "Driver");
    if (rdrv && *rdrv) {
        struct ddb *dd = NULL;
        for (u32 i = 0; i < n && !dd; i++)
            if (same_file(rdrv, files[i]))
                dd = devs[i];
        u32 err = 0;
        if (!dd)
            dd = vmm_load_device(rdrv, 1, &err);
        kprintf("configmg: %s: driver %s (registry)%s\n", d->id, rdrv, dd ? "" : ", not loaded");
        if (dd)
            start_node(d, dd, rdrv);
    }
    for (u32 f = 0; f < 3 && drivers[0].files[f] && !d->driver; f++)
        for (u32 i = 0; i < n && !d->driver; i++)
            if (same_file(drivers[0].files[f], files[i]))
                start_node(d, devs[i], files[i]);
}
