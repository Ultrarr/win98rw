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
 *     ROOT\<id>\0000              a legacy card installed by hand, from the
 *                                  Resources value of its Enum key
 *
 * and the node is offered to its driver from the registry (below): the
 * VxD gets PNP_NEW_DEVNODE with
 * DLVXD_LOAD_DRIVER, registers a config handler (directly or through
 * MMDEVLDR) and then gets CONFIG_START. The resources are the node's
 * allocated logical configuration (CM_Get_Alloc_Log_Conf), also readable
 * as resource descriptors. Enumerators (sb16.vxd adds children for its OPL
 * and MPU-401 parts) can create nodes and give them logical configurations;
 * those are kept but nobody drives them yet.
 *
 * The registry (SYSTEM.DAT, see config.c) says which VxD drives a node, as
 * in Windows 98: HKLM\Enum\<node id> has Driver=<Class>\NNNN, and that key
 * under ...\Services\Class has Driver= (the VxD file); DRVINST writes both
 * from a driver's INF. A driver that is not loaded yet is loaded through
 * VXDLDR (vxdldr.c). CM_Read/Write_Registry_Value work on the same keys. */
#include "cmint.h"
#include "../common/isasound.h"
#include "../common/stdvga.h"
#include "ntkapi.h"

#define DLVXD_LOAD_DRIVER 2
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

/* The VxD memory descriptor starts with two WORDs. Its allocated
 * range precedes the optional list of possible ranges. */
struct __attribute__((packed)) mem_des {
    u16 count, type;
    u32 base, end;
    u16 flags, res;
};

/* A device the user disabled (the device manager): CSConfigFlags of
 * HKCC\Enum\<id> (the hardware profile) or ConfigFlags of
 * HKLM\Enum\<id> has bit 0 (CSCONFIGFLAG_DISABLED, CONFIGFLAG_DISABLED).
 * Its node is kept, with problem CM_PROB_DISABLED, and not started. */
static int flag_set(struct rkey *k, const char *name)
{
    struct rval *v = reg_value(k, name);
    return v && v->len >= 1 && (((const u8 *)v->data)[0] & 1);
}

int cm_disabled(const char *id)
{
    struct rkey *hk = reg_predef(HKEY_CURRENT_CONFIG);
    return flag_set(reg_open(reg_open(hk, "Enum", 0), id, 0), "CSConfigFlags") ||
           flag_set(config_dev_key(id, 0, NULL, 0), "ConfigFlags");
}

#define MAX_DEVNODES 48
struct devnode cm_nodes[MAX_DEVNODES];
u32 cm_nnodes;                      /* slots used so far; a removed node's has an empty id */
static struct devnode *root;

struct devnode *cm_dn(u32 h)
{
    for (u32 i = 0; i < cm_nnodes; i++)
        if (h == (u32)&cm_nodes[i] && cm_nodes[i].id[0])
            return &cm_nodes[i];
    return NULL;
}

/* The device manager's view of a node (vendor API 449h, dioc.c): status
 * and problem as CM_Get_DevNode_Status gives them, then the allocated
 * configuration as a CMCONFIG. 0, or CR_INVALID_DEVNODE. */
static u32 cm_status(u32 *status, u32 *problem, u32 dn, u32 fl);
struct logconf *cm_alloc_conf(struct devnode *d);
static void to_cmconfig(struct logconf *l, struct cmconfig *c);

u32 configmg_node_info(u32 dn, u32 *status, u32 *problem, void *cmconfig)
{
    struct devnode *d = cm_dn(dn);
    if (!d)
        return CR_INVALID_DEVNODE;
    cm_status(status, problem, dn, 0);
    to_cmconfig(d->problem ? NULL : cm_alloc_conf(d), cmconfig);
    return 0;
}

/* the device id of the VxD that took the node (vendor API 44Ah), 0 if none */
u32 configmg_node_driver(u32 dn)
{
    struct devnode *d = cm_dn(dn);
    return d && d->driver ? d->driver->req_device : 0;
}

/* DRVINST installed a driver for a node that a card's driver made: it is
 * started now, on the caller's thread, as Windows 98 does when it finds
 * new hardware (vendor API 44Bh). A device of the kernel's own nodes gets
 * its driver at the next boot. */
u32 configmg_setup_node(u32 dn)
{
    u32 cr = cm_setup(dn, 0);
    if (!cr)
        cm_process();
    return cr;
}

/* the handle of the device node with this id (case does not matter), 0
 * if there is none: WINMM gives it to a native sound driver (vendor API
 * 448h, dioc.c) */
u32 configmg_node_of(const char *id)
{
    for (u32 i = 0; i < cm_nnodes; i++) {
        const char *a = cm_nodes[i].id, *b = id;
        for (; *a && *b; a++, b++) {
            char x = *a >= 'a' && *a <= 'z' ? (char)(*a - 32) : *a, y = *b >= 'a' && *b <= 'z' ? (char)(*b - 32) : *b;
            if (x != y)
                break;
        }
        if (!*a && !*b && *id)
            return (u32)&cm_nodes[i];
    }
    return 0;
}

static struct devnode *dn_new(const char *id, struct devnode *parent)
{
    u32 k = 0;
    while (k < cm_nnodes && cm_nodes[k].id[0])
        k++;                        /* a removed node's place */
    if (k >= MAX_DEVNODES)
        return NULL;
    if (k == cm_nnodes)
        cm_nnodes++;
    struct devnode *d = &cm_nodes[k];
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

struct devnode *cm_node_new(const char *id) { return dn_new(id, root); }

static struct logconf *lc_of(u32 h)
{
    for (u32 i = 0; i < cm_nnodes; i++)
        for (struct logconf *l = cm_nodes[i].lc; l; l = l->next)
            if (h == (u32)l)
                return l;
    return NULL;
}

struct resdes *cm_rd_of(u32 h, struct logconf **owner)
{
    for (u32 i = 0; i < cm_nnodes; i++)
        for (struct logconf *l = cm_nodes[i].lc; l; l = l->next)
            for (struct resdes *r = l->rd; r; r = r->next)
                if (h == (u32)r->data) {
                    *owner = l;
                    return r;
                }
    return NULL;
}

struct logconf *cm_lc_add(struct devnode *d, u32 flags, u32 prio)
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

struct resdes *cm_rd_add(struct logconf *l, u32 type, const void *data, u32 len)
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
struct logconf *cm_alloc_conf(struct devnode *d)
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
            if (c->nmem < 9 && r->len >= sizeof(struct mem_des)) {
                const struct mem_des *m = (const struct mem_des *)p;
                if (m->end < m->base)
                    break;
                c->mem_base[c->nmem] = m->base;
                c->mem_len[c->nmem++] = m->end - m->base + 1;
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
    cm_rd_add(l, ResType_IO, &io, sizeof io);
}

static void add_mem(struct logconf *l, u32 base, u32 n)
{
    struct __attribute__((packed)) {
        struct mem_des header;
        u32 align, nbytes, min, max;
        u16 rflags, rres;
    } m = { { 1, 32, base, base + n - 1, 0, 0 }, ~(n - 1), n, base, base + n - 1, 0, 0 };
    cm_rd_add(l, ResType_Mem, &m, sizeof m);
}

static void add_irq(struct logconf *l, u8 irq)
{
    u16 d[4] = { 0, irq, (u16)(1u << irq), 0 };
    cm_rd_add(l, ResType_IRQ, d, sizeof d);
}

static void add_dma(struct logconf *l, u8 ch)
{
    u8 d[4] = { (u8)(ch >= 4 ? 1 : 0), ch, (u8)(1u << ch), 0 };
    cm_rd_add(l, ResType_DMA, d, sizeof d);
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

static void hex_to(char *o, u32 v, int digits);
static u32 cm_create(u32 *out, const char *id, u32 parent, u32 fl);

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
    struct devnode *d = cm_dn(dn);
    if (!out) return CR_INVALID_POINTER;
    if (!d) return CR_INVALID_DEVNODE;
    if (!d->parent) return CR_NO_SUCH_DEVNODE;
    *out = (u32)d->parent;
    return CR_SUCCESS;
}

static u32 cm_get_child(u32 *out, u32 dn, u32 fl)
{
    (void)fl;
    struct devnode *d = cm_dn(dn);
    if (!out) return CR_INVALID_POINTER;
    if (!d) return CR_INVALID_DEVNODE;
    if (!d->child) return CR_NO_SUCH_DEVNODE;
    *out = (u32)d->child;
    return CR_SUCCESS;
}

static u32 cm_get_sibling(u32 *out, u32 dn, u32 fl)
{
    (void)fl;
    struct devnode *d = cm_dn(dn);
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
    for (u32 i = 0; i < cm_nnodes; i++) {
        const char *a = cm_nodes[i].id, *b = id;
        while (*a && (*a & 0xDF) == (*b & 0xDF)) a++, b++;
        if (!*a && !*b) { *out = (u32)&cm_nodes[i]; return CR_SUCCESS; }
    }
    return CR_NO_SUCH_DEVNODE;
}

static u32 cm_id_size(u32 *len, u32 dn, u32 fl)
{
    (void)fl;
    struct devnode *d = cm_dn(dn);
    if (!d) return CR_INVALID_DEVNODE;
    if (!len) return CR_INVALID_POINTER;
    *len = slen(d->id);
    return CR_SUCCESS;
}

/* CONFIGMG counts the text only. Fill even a short buffer to its last
 * byte, writing the terminator only when there is room beyond the text.
 * Size queries use the same path with zero capacity. */
static u32 cm_text(char *buf, u32 len, const char *const *parts)
{
    u32 n = 0;
    for (; *parts; parts++)
        for (const char *p = *parts; *p; p++, n++)
            if (n < len)
                buf[n] = *p;
    if (n < len)
        buf[n] = 0;
    return n;
}

static u32 cm_get_id(u32 dn, char *buf, u32 len, u32 fl)
{
    (void)fl;
    struct devnode *d = cm_dn(dn);
    if (!d) return CR_INVALID_DEVNODE;
    if (!buf && len) return CR_INVALID_POINTER;
    const char *parts[] = { d->id, NULL };
    return cm_text(buf, len, parts) > len ? CR_BUFFER_SMALL : CR_SUCCESS;
}

static u32 cm_get_depth(u32 *out, u32 dn, u32 fl)
{
    (void)fl;
    struct devnode *d = cm_dn(dn);
    if (!d) return CR_INVALID_DEVNODE;
    u32 n = 0;
    while (d->parent) d = d->parent, n++;
    *out = n;
    return CR_SUCCESS;
}

static u32 cm_get_private(u32 *out, u32 dn, u32 x, u32 fl)
{
    (void)x; (void)fl;
    struct devnode *d = cm_dn(dn);
    if (!d) return CR_INVALID_DEVNODE;
    *out = d->private_dw;
    return CR_SUCCESS;
}

static u32 cm_set_private(u32 dn, u32 v, u32 x, u32 fl)
{
    (void)x; (void)fl;
    struct devnode *d = cm_dn(dn);
    if (!d) return CR_INVALID_DEVNODE;
    d->private_dw = v;
    return CR_SUCCESS;
}

/* The id of a new node, in capitals as in Windows 98. One without an
 * instance ("VIRTUAL\SSC-SBEmu") gets its parent's id for one, with "&"
 * for the backslashes. */
static void node_id(char *id, u32 cap, const char *name, const struct devnode *parent)
{
    u32 k = 0, seps = 0;
    for (; name[k] && k + 1 < cap; k++) {
        id[k] = name[k] >= 'a' && name[k] <= 'z' ? (char)(name[k] - 32) : name[k];
        seps += id[k] == '\\';
    }
    if (seps == 1 && k + 1 < cap) {
        id[k++] = '\\';
        for (const char *p = parent->id; *p && k + 1 < cap; p++)
            id[k++] = *p == '\\' ? '&' : *p;
    }
    id[k] = 0;
}

/* A new node's hardware key, as Windows 98 SE makes it: unless the driver
 * or the enumerator says more, the hardware id is the device id without
 * the instance ("VIRTUAL\SSC-SBEMU"). DRVINST looks for a driver by it. */
static void hardware_key(struct devnode *d)
{
    static const u8 caps[4] = { 0x14 };
    struct rkey *k = config_dev_key(d->id, 0, NULL, 1);
    char id[sizeof d->id];
    u32 cut = 0, seps = 0;
    for (u32 i = 0; (id[i] = d->id[i]) != 0; i++)
        if (id[i] == '\\' && ++seps == 2)
            cut = i;
    if (!k || !cut)
        return;
    id[cut] = 0;
    if (!reg_value(k, "Capabilities"))
        reg_set(k, "Capabilities", REG_BINARY, caps, sizeof caps);
    if (!reg_str(k, "HardwareID"))
        reg_set_str(k, "HardwareID", id);
}

/* The children of a node with Enumerator=*CONFIGMG: a node
 * MF\CHILDnnnn\<its id, "&" for "\"> for every key Childnnnn of its
 * hardware key, with the parent's resources that ResourceMap has the
 * numbers of (the IRQ comes first, as in Windows 98) and its HardwareID.
 * MFFlags and VaryingResourceMap (parts of a range) are not read. */
void cm_mf_children(struct devnode *d)
{
    for (u32 i = 0; i < 16; i++) {
        char sub[] = "Child0000", id[] = "MF\\CHILD0000", hw[200];
        sub[7] = id[10] = (char)('0' + i / 10);
        sub[8] = id[11] = (char)('0' + i % 10);
        struct rkey *ck = config_dev_key(d->id, 0, sub, 0);
        if (!ck)
            break;
        u32 h, k = 0;
        if (cm_create(&h, id, (u32)d, 0))
            continue;                   /* there already, or no room */
        struct devnode *c = cm_dn(h);
        const char *name = reg_str(ck, "HardwareID");
        if (name && slen(name) + 14 < sizeof hw) {
            cpy(hw, sizeof hw, name);
            k = slen(hw);
            hw[k++] = ',';
        }
        cpy(hw + k, sizeof hw - k, id);
        reg_set_str(config_dev_key(c->id, 0, NULL, 1), "HardwareID", hw);
        struct logconf *from = cm_alloc_conf(d), *to = from ? cm_lc_add(c, ALLOC_LOG_CONF, 1) : NULL;
        struct rval *map = reg_value(ck, "ResourceMap");
        for (u32 j = 0; to && map && j < map->len; j++) {
            u32 n = ((const u8 *)map->data)[j], at = 0;
            for (u32 irqs = 2; irqs-- > 0;)
                for (struct resdes *r = from->rd; r; r = r->next) {
                    if ((r->type == ResType_IRQ) != irqs || at++ != n)
                        continue;
                    struct resdes *q = cm_rd_add(to, r->type, r->data, r->len);
                    if (q && irqs && d->pci)
                        q->data[0] |= IRQD_SHARE | IRQD_LEVEL;
                }
        }
    }
}

static u32 cm_create(u32 *out, const char *name, u32 parent, u32 fl)
{
    struct devnode *p = cm_dn(parent);
    char id[sizeof p->id];
    if (!out || !name) return CR_INVALID_POINTER;
    if (!p) return CR_INVALID_DEVNODE;
    node_id(id, sizeof id, name, p);
    if (vmm_trace)
        kprintf("configmg: Create_DevNode(\"%s\", flags %x)\n", name, fl);
    for (struct devnode *c = p->child; c; c = c->sibling)
        if (!cm_locate(out, id, 0) && *out == (u32)c) {
            c->st |= DN_HAS_MARK;
            return CR_ALREADY_SUCH_DEVNODE;
        }
    struct devnode *d = dn_new(id, p);
    if (!d) return CR_OUT_OF_MEMORY;
    d->made = 1;
    d->st = DN_HAS_MARK | DN_NEED_TO_ENUM | DN_APM_ENUMERATOR;
    hardware_key(d);
    kprintf("configmg: new device node %s under %s\n", d->id, p->id);
    *out = (u32)d;
    cm_later(d, CM_PEND_NEW);       /* its driver, when the caller is done with it */
    return CR_SUCCESS;
}

static u32 cm_register_driver(u32 dn, u32 handler, u32 ref, u32 fl)
{
    struct devnode *d = cm_dn(dn);
    if (!d) return CR_INVALID_DEVNODE;
    d->handler = handler;
    d->refdata = ref;
    d->drflags = fl;
    if (d->made && !d->problem && !reg_str(config_dev_key(d->id, 0, NULL, 0), "Driver"))
        d->problem = CM_PROB_NOT_CONFIGURED;
    d->st |= (fl & 1 ? DN_DISABLEABLE : 0) | (fl & 2 ? DN_REMOVABLE : 0) | (fl & 8 ? DN_APM_DRIVER : 0);
    if (d->made && d->running)      /* another handler for a node that runs: it starts at once */
        cm_start_again(d);
    return CR_SUCCESS;
}

static u32 cm_register_enum(u32 dn, u32 handler, u32 fl)
{
    (void)fl;
    struct devnode *d = cm_dn(dn);
    if (!d) return CR_INVALID_DEVNODE;
    d->enumh = handler;
    return CR_SUCCESS;
}

static u32 cm_add_empty_lc(u32 *out, u32 dn, u32 prio, u32 fl)
{
    struct devnode *d = cm_dn(dn);
    if (!d) return CR_INVALID_DEVNODE;
    struct logconf *l = cm_lc_add(d, fl & 7, prio);
    if (!l) return 2;
    if (out) *out = (u32)l;
    return CR_SUCCESS;
}

void cm_lc_free(struct logconf *l)
{
    struct logconf **p = &l->dn->lc;
    while (*p != l) p = &(*p)->next;
    *p = l->next;
    for (struct resdes *r = l->rd, *n; r; r = n) { n = r->next; heap_free(r); }
    heap_free(l);
}

void cm_node_free(struct devnode *d)
{
    while (d->lc)
        cm_lc_free(d->lc);
    if (d->businfo)
        heap_free(d->businfo);
    struct devnode **p = &d->parent->child;
    while (*p != d) p = &(*p)->sibling;
    *p = d->sibling;
    char key[48] = "Config Manager\\Enum\\";
    hex_to(key + slen(key), (u32)d, 8);
    struct rkey *dk = reg_open(reg_predef(HKEY_DYN_DATA), key, 0);
    if (dk)
        reg_delete_key(dk);
    memset(d, 0, sizeof *d);
}

static u32 cm_free_lc(u32 lc, u32 fl)
{
    (void)fl;
    struct logconf *l = lc_of(lc);
    if (!l) return CR_INVALID_LOG_CONF;
    cm_lc_free(l);
    return CR_SUCCESS;
}

static u32 cm_first_lc(u32 *out, u32 dn, u32 fl)
{
    struct devnode *d = cm_dn(dn);
    if (!d) return CR_INVALID_DEVNODE;
    /* A node the kernel made from its PCI functions (the display adapter)
     * has what it has as its boot configuration only; it is also what it
     * was given, as CM_Get_Alloc_Log_Conf reports (configmg.md). BOXV9X's
     * LibMain looks for its frame buffer there. */
    if ((fl & 7) == ALLOC_LOG_CONF) {
        struct logconf *l = cm_alloc_conf(d);
        if (!l) return CR_NO_MORE_LOG_CONF;
        if (out) *out = (u32)l;
        return CR_SUCCESS;
    }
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
    struct resdes *r = cm_rd_add(l, type, data, len);
    if (!r) return 2;
    if (out) *out = (u32)r->data;
    return CR_SUCCESS;
}

static u32 cm_free_rd(u32 *prev, u32 rd, u32 fl)
{
    (void)fl;
    struct logconf *l;
    struct resdes *r = cm_rd_of(rd, &l);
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
    else if ((r = cm_rd_of(cur, &l)))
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
    struct resdes *r = cm_rd_of(rd, &l);
    if (!r) return 6;
    *len = r->len;
    return CR_SUCCESS;
}

static u32 cm_rd_data(u32 rd, void *buf, u32 len, u32 fl)
{
    (void)fl;
    struct logconf *l;
    struct resdes *r = cm_rd_of(rd, &l);
    if (!r) return 6;
    memcpy(buf, r->data, len < r->len ? len : r->len);
    return len < r->len ? CR_BUFFER_SMALL : CR_SUCCESS;
}

static u32 cm_alloc_lc(struct cmconfig *c, u32 dn, u32 fl)
{
    struct devnode *d = cm_dn(dn);
    if (!c) return CR_INVALID_POINTER;
    if (!d) return CR_INVALID_DEVNODE;
    struct logconf *l = NULL;
    for (struct logconf *x = d->lc; x; x = x->next)
        if (x->flags == ((fl & 1) ? BOOT_LOG_CONF : ALLOC_LOG_CONF)) { l = x; break; }
    if (!l)
        l = cm_alloc_conf(d);
    to_cmconfig(l, c);
    return CR_SUCCESS;
}

static u32 key_of(struct devnode *d, const char *sub, u32 fl, char *out, u32 len)
{
    const char *drv = (fl & 1) ? reg_str(config_dev_key(d->id, 0, NULL, 0), "Driver") : NULL;
    const char *parts[] = {
        (fl & 1) ? "System\\CurrentControlSet\\Services\\Class\\" : "Enum\\",
        (fl & 1) ? (drv ? drv : "MEDIA\\0000") : d->id,
        sub && *sub ? "\\" : NULL, sub, NULL
    };
    return cm_text(out, len, parts);
}

/* _GetRegistryPath (vmmpage.c): the software key of the node the VxD
 * drives; 0 if it drives none or the node has no driver key */
u32 configmg_registry_path(struct ddb *ddb, char *buf, u32 n)
{
    for (u32 i = 0; i < cm_nnodes; i++)
        if (cm_nodes[i].driver == ddb && ddb && reg_str(config_dev_key(cm_nodes[i].id, 0, NULL, 0), "Driver")) {
            u32 size = key_of(&cm_nodes[i], NULL, 1, buf, n);
            return size < n ? size + 1 : 0;
        }
    return 0;
}

static u32 cm_key_size(u32 *len, u32 dn, const char *sub, u32 fl)
{
    struct devnode *d = cm_dn(dn);
    if (!d) return CR_INVALID_DEVNODE;
    if (!len) return CR_INVALID_POINTER;
    *len = key_of(d, sub, fl, NULL, 0);
    return CR_SUCCESS;
}

static u32 cm_get_key(u32 dn, const char *sub, char *buf, u32 len, u32 fl)
{
    struct devnode *d = cm_dn(dn);
    if (!d) return CR_INVALID_DEVNODE;
    if (!buf && len) return CR_INVALID_POINTER;
    return key_of(d, sub, fl, buf, len) > len ? CR_BUFFER_SMALL : CR_SUCCESS;
}

/* CM_Read_Registry_Value: flags bit 0 = the driver (software) key */
static u32 cm_read_reg(u32 dn, const char *sub, const char *name, u32 type, void *buf, u32 *len, u32 fl)
{
    (void)type;
    struct devnode *d = cm_dn(dn);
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
    struct devnode *d = cm_dn(dn);
    if (!d)
        return CR_INVALID_DEVNODE;
    struct rkey *k = config_dev_key(d->id, fl & 1, sub, 1);
    if (vmm_trace)
        kprintf("configmg: %s writes %s\\%s type %u, %u bytes: %x\n", d->id, sub ? sub : "", name ? name : "",
                type, len, buf && len >= 4 ? *(u32 *)buf : buf && len ? *(u8 *)buf : 0);
    if (!k || reg_set(k, name, type, buf, len))
        return CR_FAILURE;
    return CR_SUCCESS;
}

static u32 cm_status(u32 *status, u32 *problem, u32 dn, u32 fl)
{
    (void)fl;
    struct devnode *d = cm_dn(dn);
    if (!d) return CR_INVALID_DEVNODE;
    if (status && (d->made || d->csn))
        *status = d->st | (d->problem ? DN_HAS_PROBLEM : 0) | (d->running ? DN_STARTED : 0) |
                  (d->driver ? DN_DRIVER_LOADED : 0) | (d->enumh ? DN_ENUM_LOADED : 0);
    else if (status) *status = d->problem ? DN_HAS_PROBLEM : d->handler ? 0x0E : 0x02; /* DN_ROOT_ENUMERATED | DN_DRIVER_LOADED | DN_STARTED */
    if (problem) *problem = d->problem;
    return CR_SUCCESS;
}

static u32 cm_success(void) { return CR_SUCCESS; }

/* Broadcast_Device_Change_Message(wParam, lParam, flags) */
static u32 cm_broadcast(u32 event, const u32 *data, u32 fl)
{
    (void)fl;
    return appy_devchange(event, data) ? CR_SUCCESS : CR_OUT_OF_MEMORY;
}
static u32 cm_failure(void) { return CR_FAILURE; }

/* Call_At_Appy_Time(handler, ref, flags 0): handler(ref) at application
 * time (appy.c; it takes a second argument, the caller cleans up) */
static u32 cm_appy(u32 handler, u32 ref)
{
    return appy_call(handler, ref, 0, 0) ? CR_SUCCESS : CR_FAILURE;
}

/* CONFIGMG_Call_Enumerator_Function on a PCI devnode:
 * PCI_ENUM_FUNC_GET_DEVICE_INFO (0) reads and PCI_ENUM_FUNC_SET_DEVICE_INFO
 * (1) writes its configuration space. The offset and count are in bytes,
 * including for unaligned requests. A write changes only the bytes it
 * names (configmg.md, "PCI enumerator functions"). */
static u32 cm_call_enum(u32 dn, u32 func, u32 off, u8 *buf, u32 len, u32 flags)
{
    struct devnode *d = cm_dn(dn);
    if (!d)
        return CR_INVALID_DEVNODE;
    if (vmm_trace)
        kprintf("configmg: enumerator dn=%x fn=%x offset=%x count=%x flags=%x\n", dn, func, off, len, flags);
    if (!d->pci || func > 1 || flags || off >= 256 || len > 256 - off)
        return CR_FAILURE;
    if (!buf)
        return CR_INVALID_POINTER;
    u32 saved = inl(0xCF8);
    while (len) {
        u32 reg = off & ~3u;
        u32 value = pci_read(d->bus, d->dev, d->fn, reg);
        do {
            u32 shift = (off & 3) * 8;
            if (func)
                value = (value & ~(0xFFu << shift)) | (u32)*buf++ << shift;
            else
                *buf++ = (u8)(value >> shift);
            off++;
            len--;
        } while (len && (off & 3));
        if (func)
            pci_write(d->bus, d->dev, d->fn, reg, value);
    }
    outl(0xCF8, saved);
    return CR_SUCCESS;
}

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
    struct devnode *d = cm_dn(dn);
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
    static u32 cm_tab[0x68], mm_tab[8];
    static const struct builtin_svc cms[] = { { 0, cm_version } };
    vmm_builtin(&configmg_ddb, cm_tab, sizeof cm_tab / 4, cms, 1);
    configmg_ddb.pm_api = 1;        /* served by configmg_pm_api */
    for (u32 i = 0; i < sizeof cm_tab / 4; i++)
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
        { 0x3E, cm_read_reg }, { 0x3F, cm_write_reg }, { 0x44, cm_get_bus_info },
        { 0x0C, cm_query_remove }, { 0x0D, cm_remove }, { 0x12, cm_free_size },
        { 0x13, cm_free_data }, { 0x1D, cm_modify_rd }, { 0x32, cm_register_devloader },
        { 0x33, cm_reenumerate }, { 0x34, cm_setup }, { 0x35, cm_reset_marks },
        { 0x37, cm_remove_unmarked }, { 0x40, cm_disable }, { 0x41, cm_enable },
        { 0x43, cm_set_bus_info }, { 0x4A, cm_get_prof }, { 0x4B, cm_set_prof },
        { 0x4C, cm_read_log_confs }, { 0x55, cm_add_id },
        { 0x64, cm_set_power }, { 0x65, cm_get_power }, { 0x66, cm_set_pwrcaps },
        { 0x67, cm_get_pwrcaps },
        /* range lists (cmrange.c) */
        { 0x24, cm_create_range_list }, { 0x25, cm_add_range }, { 0x26, cm_delete_range },
        { 0x27, cm_test_range }, { 0x28, cm_dup_range_list }, { 0x29, cm_free_range_list },
        { 0x2A, cm_invert_range_list }, { 0x2B, cm_intersect_range_list }, { 0x2C, cm_first_range },
        { 0x2D, cm_next_range }, { 0x2E, cm_dump_range_list }, { 0x56, cm_find_range },
        { 0x62, cm_merge_range_list }, { 0x63, cm_subtract_range_list },
        { 0x4E, cm_appy },
        { 0x54, cm_call_enum }, { 0x58, cm_broadcast },
        { 0x2F, cm_failure },       /* Load_DLVxDs */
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

/* ------------------------------------------------- PCI display adapter */

/* The display adapter on the PCI bus gets a node as Windows 98's PCI
 * enumerator names it (pci_node_id),
 * with its address ranges, I/O ranges and IRQ as the boot configuration,
 * and the dynamic key HKEY_DYN_DATA\Config Manager\Enum\<node handle>
 * (HardWareKey, Problem, Status) through which a display minidriver finds
 * its registry keys from the node in DISPLAYINFO. Only bus 0 and the
 * buses right behind its PCI-to-PCI (AGP) bridges are looked at. */
static struct devnode *display_dn;

static void hex_to(char *o, u32 v, int digits)
{
    for (int i = digits - 1; i >= 0; i--, v >>= 4)
        o[i] = "0123456789ABCDEF"[v & 15];
    o[digits] = 0;
}

/* Plug and Play's driver match, in its simplest form: a node with no
 * HKLM\Enum key of its own takes the values (Driver=, DeviceDesc= ...) of
 * a device DRVINST installed for its hardware id PCI\VEN_v&DEV_d, or for
 * the same chip at another place (PCI\VEN_v&DEV_d&SUBSYS_...: DRVINST /F
 * given the device by /H, or a card that moved to another slot). */
static int ven_dev_of(const char *name, const char *vd)
{
    for (; *vd; vd++, name++)
        if ((*name & ~0x20) != (*vd & ~0x20))
            return 0;
    return *name == 0 || *name == '&';
}

static void pnp_match(const char *node, u32 id)
{
    struct rkey *e = reg_open(reg_predef(HKEY_LOCAL_MACHINE), "Enum", 0);
    /* the standard adapter (stdvga.h) gives way to an installed driver */
    char old[24] = "";
    const char *was = reg_str(reg_open(e, node, 0), "Driver");
    if (!e || (was && !stdvga_is(was)))
        return;
    if (was)
        cpy(old, sizeof old, was);
    char hw[24] = "PCI\\VEN_";
    hex_to(hw + 8, id & 0xFFFF, 4);
    cpy(hw + 12, sizeof hw - 12, "&DEV_");
    hex_to(hw + 17, id >> 16, 4);
    struct rkey *pci = reg_open(e, "PCI", 0), *hk = NULL, *sub = NULL;
    for (u32 k = 0; pci && (hk = reg_subkey(pci, k)); k++) {
        if (!hk->name || !ven_dev_of(hk->name, hw + 4))
            continue;
        for (u32 i = 0; (sub = reg_subkey(hk, i)); i++)
            if (reg_str(sub, "Driver") && !stdvga_is(reg_str(sub, "Driver")))
                break;
        if (sub)
            break;
    }
    if (hk && sub) {
        struct rkey *nk = reg_open(e, node, 1);
        struct rval *v;
        for (u32 j = 0; nk && (v = reg_value_at(sub, j)); j++)
            reg_set(nk, v->name, v->type, v->data, v->len);
        kprintf("configmg: %s: driver %s (installed for PCI\\%s)\n", node, reg_str(sub, "Driver"), hk->name);
        stdvga_drop(old);
    }
}

/* The PCI-to-PCI bridges configmg_pci found: secondary bus number, and
 * the bus and device/function (dev << 3 | fn) of the bridge itself. */
#define MAX_PCIBUS 8
static struct { u8 bus, up_bus, up_devfn; } pcibus[MAX_PCIBUS];
static u32 npcibus;

int cm_pci_bus(u32 i)
{
    return !i ? 0 : i <= npcibus ? pcibus[i - 1].bus : -1;
}

/* The node id Windows 98's PCI enumerator gives a function. On bus 0 the
 * instance is BUS_00&DEV_dd&FUNC_ff; behind a PCI-to-PCI bridge it is
 * the path of device/function bytes (dev << 3 | fn, two hex digits each)
 * from the function up through each bridge, then the root bus number:
 * the AGP card at 01:00.0 behind the 440BX bridge 00:01.0 is 000800,
 * cards behind a hub-to-PCI bridge at 00:1E.0 are 00F000, 08F000 ...
 * (configmg.md). */
static void pci_node_id(u32 bus, u32 dev, u32 fn, char *n, u32 cap)
{
    u32 id = pci_read(bus, dev, fn, 0), sub = pci_read(bus, dev, fn, 0x2C);
    u32 rev = pci_read(bus, dev, fn, 8) & 0xFF;
    char h[12];
    u32 k = 0;
    const char *parts[] = { "PCI\\VEN_", 0, "&DEV_", 0, "&SUBSYS_", 0, "&REV_", 0,
                            "\\BUS_", 0, "&DEV_", 0, "&FUNC_", 0 };
    u32 vals[] = { id & 0xFFFF, id >> 16, sub, rev, bus, dev, fn };
    int digs[] = { 4, 4, 8, 2, 2, 2, 2 };
    u32 last = bus ? 8 : 14;            /* behind a bridge: the path instead */
    for (u32 i = 0; i < last; i++) {
        const char *t = parts[i];
        if (!t) {
            hex_to(h, vals[i / 2], digs[i / 2]);
            t = h;
        }
        while (*t && k < cap - 1)
            n[k++] = *t++;
    }
    if (bus) {
        u32 devfn = dev << 3 | fn, hops = 0;
        if (k < cap - 1)
            n[k++] = '\\';
        for (;;) {
            hex_to(h, devfn, 2);
            for (const char *t = h; *t && k < cap - 1; )
                n[k++] = *t++;
            u32 i = 0;
            while (i < npcibus && pcibus[i].bus != bus)
                i++;
            if (!bus || i == npcibus || ++hops > MAX_PCIBUS) {
                hex_to(h, bus, 2);      /* the root bus */
                for (const char *t = h; *t && k < cap - 1; )
                    n[k++] = *t++;
                break;
            }
            devfn = pcibus[i].up_devfn;
            bus = pcibus[i].up_bus;
        }
    }
    n[k] = 0;
}

/* The function's address ranges, I/O ranges and IRQ as a boot
 * configuration of d (and, if r, for NTKERN). */
static void pci_boot_conf(struct devnode *d, u32 bus, u32 dev, u32 fn, struct ntk_dev *r)
{
    d->pci = 1;
    d->bus = bus;
    d->dev = dev;
    d->fn = fn;
    u32 irq = pci_read(bus, dev, fn, 0x3C) & 0xFF;
    struct logconf *l = cm_lc_add(d, BOOT_LOG_CONF, 1);
    for (u32 b = 0; l && b < 6; b++) {
        u32 reg = 0x10 + 4 * b, v = pci_read(bus, dev, fn, reg);
        if (!v || v == ~0u)
            continue;
        /* the size: write all ones, read the mask back, restore */
        pci_write(bus, dev, fn, reg, ~0u);
        u32 m = pci_read(bus, dev, fn, reg);
        pci_write(bus, dev, fn, reg, v);
        if (vmm_trace)
            kprintf("configmg: BAR%u %x, mask %x\n", b, v, m);
        if (v & 1) {
            m = (m | 0xFFFF0000u) & ~3u;
            if (m && (v & ~3u)) {
                add_io(l, (u16)(v & ~3u), (u16)(~m + 1));
                if (r && r->nio < NTK_MAX_RES) {
                    r->io_base[r->nio] = v & ~3u;
                    r->io_len[r->nio++] = ~m + 1;
                }
            }
        } else {
            m &= ~15u;
            if (m && (v & ~15u)) {
                add_mem(l, v & ~15u, ~m + 1);
                if (r && r->nmem < NTK_MAX_RES) {
                    r->mem_base[r->nmem] = v & ~15u;
                    r->mem_len[r->nmem++] = ~m + 1;
                }
            }
            if ((v & 6) == 4)       /* 64-bit BAR: skip its high half */
                b++;
        }
    }
    if (l && irq && irq < 16) {
        add_irq(l, (u8)irq);
        if (r)
            r->irq = irq;
    }
}

/* PCI: what the function has is what it gets, in the same order. */
static void pci_alloc_conf(struct devnode *d)
{
    struct logconf *a = cm_lc_add(d, ALLOC_LOG_CONF, 1), *b = d->lc;
    while (b && b->flags != BOOT_LOG_CONF)
        b = b->next;
    for (struct resdes *r = a && b ? b->rd : NULL; r; r = r->next)
        cm_rd_add(a, r->type, r->data, r->len);
}

void cm_dyn_key(struct devnode *d)
{
    char key[48] = "Config Manager\\Enum\\";
    hex_to(key + slen(key), (u32)d, 8);
    struct rkey *dk = reg_open(reg_predef(HKEY_DYN_DATA), key, 1);
    if (dk) {
        const u32 status = 0x0000600Au;
        reg_set_str(dk, "HardWareKey", d->id);
        /* Config Manager exposes both four-byte fields as REG_BINARY. */
        reg_set(dk, "Problem", REG_BINARY, &d->problem, sizeof d->problem);
        reg_set(dk, "Status", REG_BINARY, &status, sizeof status);
    }
}

static int same_file(const char *a, const char *b);
static const char *driver_list(struct rkey *sk);
static int by_configmg(struct rkey *sk, const char *name);

static void pci_display_node(u32 bus, u32 dev, u32 fn)
{
    u32 id = pci_read(bus, dev, fn, 0), irq = pci_read(bus, dev, fn, 0x3C) & 0xFF;
    char n[96];
    pci_node_id(bus, dev, fn, n, sizeof n);
    struct devnode *d = dn_new(n, root);
    if (!d)
        return;
    pci_boot_conf(d, bus, dev, fn, NULL);
    /* Windows 98 SE has I/O, memory and bus master on when the display
     * mini-VDD first reads the command register (configmg.md) */
    pci_write(bus, dev, fn, 4, pci_read(bus, dev, fn, 4) | 7);
    cm_dyn_key(d);
    pnp_match(d->id, id);
    /* Windows 98's PCI enumerator's ids; with no driver, the standard
     * adapter Windows 98 SE installs by the class code (stdvga.h) */
    struct rkey *ek = config_dev_key(d->id, 0, NULL, 1);
    stdvga_ids(ek, id, pci_read(bus, dev, fn, 0x2C), pci_read(bus, dev, fn, 8) & 0xFF, pci_read(bus, dev, fn, 8) >> 8);
    if (ek && !reg_str(ek, "Driver") && stdvga_install(ek))
        kprintf("configmg: %s: %s, driver %s\n", d->id, STDVGA_DESC, reg_str(ek, "Driver"));
    if (!display_dn)
        display_dn = d;
    kprintf("configmg: %s (node %x), IRQ %u\n", d->id, (u32)d, irq);
}

/* A PCI function whose driver key names a VxD (Driver=, DevLoader
 * mmdevldr.vxd or none, as sound cards' INFs write): a node with what the
 * function has as its boot and allocated configuration, started at the
 * end of the boot like the legacy cards (configmg_boot). */
#define MAX_PCIVXD 4
static struct devnode *pcivxd[MAX_PCIVXD];
static u32 npcivxd;

static void pci_vxd_node(u32 bus, u32 dev, u32 fn, const char *n, struct rkey *sk)
{
    const char *drv = driver_list(sk);
    u32 l = drv ? slen(drv) : 0;
    if ((drv ? l < 5 || !same_file(drv + l - 4, ".vxd") : !by_configmg(sk, "Enumerator")) || npcivxd >= MAX_PCIVXD)
        return;
    struct devnode *d = dn_new(n, root);
    if (!d)
        return;
    struct ntk_dev r;
    memset(&r, 0, sizeof r);
    pci_boot_conf(d, bus, dev, fn, &r);
    pci_alloc_conf(d);
    pci_write(bus, dev, fn, 4, pci_read(bus, dev, fn, 4) | 7);  /* I/O, memory, bus master: the BIOS may leave them off */
    cm_dyn_key(d);
    pcivxd[npcivxd++] = d;
    kprintf("configmg: %s (node %x), IRQ %u: driver %s\n", n, (u32)d, r.irq, drv ? drv : "none");
}

/* Any other PCI function: a node only when the registry gives it a WDM
 * driver (DevLoader=*NTKERN in its driver key, as Windows 98's INFs for
 * WDM drivers write), which NTKERN.VXD starts at the end of the boot
 * (ntk.c). Other functions are left alone, as before. */
static void pci_wdm_node(u32 bus, u32 dev, u32 fn)
{
    u32 id = pci_read(bus, dev, fn, 0);
    char n[96];
    pci_node_id(bus, dev, fn, n, sizeof n);
    pnp_match(n, id);
    struct rkey *sk = config_dev_key(n, 1, NULL, 0);
    const char *dl = reg_str(sk, "DevLoader");
    if (!dl || !same_file(dl, "*NTKERN")) {
        pci_vxd_node(bus, dev, fn, n, sk);
        return;
    }
    struct devnode *d = dn_new(n, root);
    if (!d)
        return;
    struct ntk_dev r;
    memset(&r, 0, sizeof r);
    pci_boot_conf(d, bus, dev, fn, &r);
    if (cm_disabled(n)) {
        d->problem = CM_PROB_DISABLED;
        cm_dyn_key(d);
        kprintf("configmg: %s: disabled in the device manager, WDM driver not started\n", n);
        return;
    }
    pci_alloc_conf(d);
    cm_dyn_key(d);
    cpy(r.id, sizeof r.id, n);
    cpy(r.hwkey, sizeof r.hwkey, n);
    cpy(r.swkey, sizeof r.swkey, reg_str(config_dev_key(n, 0, NULL, 0), "Driver"));
    r.node = (u32)d;
    r.bus = bus;
    r.dev = dev;
    r.fn = fn;
    ntk_add(&r);
    kprintf("configmg: %s (node %x), IRQ %u: WDM driver %s\n", n, (u32)d, r.irq, reg_str(sk, "NTMPDriver"));
}

/* ------------------------------------------------------ fixed disks */

/* The BIOS's fixed disks (the count at 0040:0075) get nodes the way
 * Windows 98 names an IDE disk it gives no model name,
 * ESDI\GENERIC_IDE__DISK_TYPE47_\<n>, with the HKLM\Enum values programs
 * read to find the disk behind a drive letter (Class DiskDrive,
 * DeviceDesc, CurrentDriveLetterAssignment) and a dynamic key pointing at
 * them. The first disk holds C:; the letters of the others are not known
 * here and are left out. */
static void disk_nodes(void)
{
    u32 n = peek8(0x475);
    struct rkey *e = reg_open(reg_predef(HKEY_LOCAL_MACHINE), "Enum", 1);
    for (u32 i = 0; e && i < n && i < 4; i++) {
        char id[48] = "ESDI\\GENERIC_IDE__DISK_TYPE47_\\";
        u32 k = slen(id);
        id[k++] = (char)('0' + i);
        id[k] = 0;
        struct devnode *d = dn_new(id, root);
        struct rkey *ek = d ? reg_open(e, id, 1) : NULL;
        if (!ek)
            continue;
        if (!reg_str(ek, "Class")) {
            static const u8 no = 0, yes = 1;
            reg_set_str(ek, "Class", "DiskDrive");
            reg_set_str(ek, "DeviceDesc", "GENERIC IDE  DISK TYPE47");
            reg_set_str(ek, "HardwareID", "GENERIC_IDE__DISK_TYPE47_,GenDisk");
            reg_set_str(ek, "Mfg", "(Standard disk drives)");
            reg_set(ek, "DeviceType", REG_BINARY, &no, 1);     /* a disk, as SCSI counts */
            reg_set(ek, "Removable", REG_BINARY, &no, 1);
            reg_set(ek, "Int13", REG_BINARY, &yes, 1);
            if (i == 0)
                reg_set_str(ek, "CurrentDriveLetterAssignment", "C");
        }
        cm_dyn_key(d);
    }
}

/* After the registry is loaded: the fixed disks and the PCI display adapters. */
void configmg_pci(void)
{
    disk_nodes();
    if (!pci_present())
        return;
    u32 old = inl(0xCF8);
    u32 buses[8] = { 0 }, nb = 1;
    for (u32 bi = 0; bi < nb; bi++) {
        u32 bus = buses[bi];
        for (u32 dev = 0; dev < 32; dev++) {
            u32 nf = (pci_read(bus, dev, 0, 0x0C) >> 16 & 0x80) ? 8 : 1;
            for (u32 fn = 0; fn < nf; fn++) {
                u32 id = pci_read(bus, dev, fn, 0);
                if ((id & 0xFFFF) == 0xFFFF)
                    continue;
                /* Windows 98 SE's PCI enumerator turns bus mastering on in
                 * every function it finds, host bridge included; drivers
                 * that scan the bus see it (configmg.md). Status bits are
                 * written as 0, which leaves them as they are. */
                pci_write(bus, dev, fn, 4, (pci_read(bus, dev, fn, 4) & 0xFFFF) | 4);
                u32 cls = pci_read(bus, dev, fn, 8) >> 16;
                if (cls == 0x0604 && nb < 8) {      /* PCI-to-PCI bridge */
                    u32 sec = pci_read(bus, dev, fn, 0x18) >> 8 & 0xFF;
                    if (sec && npcibus < MAX_PCIBUS) {
                        pcibus[npcibus].bus = (u8)sec;
                        pcibus[npcibus].up_bus = (u8)bus;
                        pcibus[npcibus++].up_devfn = (u8)(dev << 3 | fn);
                        buses[nb++] = sec;
                    }
                }
                else if ((cls >> 8) == 0x03)        /* display controller */
                    pci_display_node(bus, dev, fn);
                else
                    pci_wdm_node(bus, dev, fn);
            }
        }
    }
    outl(0xCF8, old);
}

/* ----------------------------------------------- IDE controller channels */

/* A legacy IDE channel the kernel's ATA driver leaves alone (it has an
 * ATAPI device) becomes the node of a standard IDE controller,
 * ROOT\*PNP0600\000<n>, with its ports and IRQ as boot and allocated
 * configuration; its driver key says what Windows 98's INF says for one:
 * the device loader is IOS and the port driver ESDI_506.PDR (ios.c loads
 * it and hands it this node). The node's handle, 0 if none. */
u32 configmg_ide_node(u32 ch)
{
    if (!root || ch > 1)
        return 0;
    char id[32] = "ROOT\\*PNP0600\\000";
    u32 k = slen(id);
    id[k++] = (char)('0' + ch);
    id[k] = 0;
    struct devnode *d = dn_new(id, root);
    if (!d)
        return 0;
    for (u32 pass = 0; pass < 2; pass++) {
        struct logconf *l = cm_lc_add(d, pass ? ALLOC_LOG_CONF : BOOT_LOG_CONF, 1);
        if (!l)
            return 0;
        add_io(l, ch ? 0x170 : 0x1F0, 8);
        add_io(l, ch ? 0x376 : 0x3F6, 1);
        add_irq(l, ch ? 15 : 14);
    }
    struct rkey *ek = config_dev_key(id, 0, NULL, 1);
    if (ek && !reg_str(ek, "Driver")) {
        char drv[16] = "hdc\\000";
        u32 j = slen(drv);
        drv[j++] = (char)('0' + ch);
        drv[j] = 0;
        reg_set_str(ek, "Class", "hdc");
        reg_set_str(ek, "DeviceDesc", ch ? "Secondary IDE controller (single fifo)" : "Primary IDE controller (single fifo)");
        reg_set_str(ek, "HardwareID", "*PNP0600");
        reg_set_str(ek, "Mfg", "(Standard hard disk drivers)");
        reg_set_str(ek, "Driver", drv);
    }
    struct rkey *sk = config_dev_key(id, 1, NULL, 1);
    if (sk) {
        if (!reg_str(sk, "DevLoader"))
            reg_set_str(sk, "DevLoader", "*IOS");
        if (!reg_str(sk, "PortDriver"))
            reg_set_str(sk, "PortDriver", "ESDI_506.PDR");
    }
    cm_dyn_key(d);
    kprintf("configmg: %s: I/O %x, %x, IRQ %u\n", id, ch ? 0x170 : 0x1F0, ch ? 0x376 : 0x3F6, ch ? 15 : 14);
    return (u32)d;
}

/* DISPLAYINFO names the display .DRV installed for this adapter. A
 * truncated name could identify a different driver, so use the generic
 * name when the full string including its terminator does not fit. */
u32 configmg_display_node(char *driver, u32 cap)
{
    const char *name = NULL;
    if (display_dn && !cm_disabled(display_dn->id))
        name = reg_str(config_dev_key(display_dn->id, 1, "DEFAULT", 0), "drv");
    cpy(driver, cap, name && *name && slen(name) < cap ? name : "DISPLAY");
    return (u32)display_dn;
}

/* The DEFAULT key of the enabled display node's Windows 98 driver
 * (DevLoader=*vdd), for dispdrv.c; id gets the device id. */
struct rkey *configmg_display_key(char *id, u32 cap)
{
    if (!display_dn || cm_disabled(display_dn->id))
        return NULL;
    struct rkey *sk = config_dev_key(display_dn->id, 1, NULL, 0);
    const char *loader = reg_str(sk, "DevLoader");
    if (!loader || !same_file(loader, "*vdd"))
        return NULL;
    cpy(id, cap, display_dn->id);
    return reg_open(sk, "DEFAULT", 0);
}

/* The Device Manager shows the code; the desktop runs on VBE. */
void configmg_display_failed(void)
{
    if (!display_dn)
        return;
    display_dn->problem = CM_PROB_FAILED_START;
    cm_dyn_key(display_dn);
}

/* The Sound Blaster's Plug and Play id; its driver comes from the registry. */
static const char sb_pnp[] = "*PNPB003";

static int same_file(const char *a, const char *b)
{
    return cfg_stricmp(a, b) == 0;
}

/* CONFIG_START through the config handler the driver registered. */
static void config_start(struct devnode *d, struct ddb *dd, const char *file)
{
    d->driver = dd;
    u32 cr = vmm_ccall5(d->handler, CONFIG_START, CONFIG_START_FIRST_START, (u32)d, d->refdata, 0);
    kprintf("configmg: %s started by %s: CR %x\n", d->id, file, cr);
    d->running = cr == CR_SUCCESS || cr == CR_DEFAULT;
    if (d->running && (d->enumh || cm_has_mf_children(d)))
        cm_later(d, CM_PEND_ENUM);  /* a card with more functions makes its nodes */
    if (cr == CR_DEVICE_NOT_THERE)      /* the problem codes SE's Config Manager key shows */
        d->problem = CM_PROB_DEVICE_NOT_THERE;
    else if (cr != CR_SUCCESS && cr != CR_DEFAULT)
        d->problem = CM_PROB_FAILED_START;
}

/* Offers a node to a driver: PNP_NEW_DEVNODE, then CONFIG_START through
 * the config handler it registers. */
static void start_node(struct devnode *d, struct ddb *dd, const char *file)
{
    u32 eax = CR_SUCCESS;
    int ok = vmm_control(dd, PNP_NEW_DEVNODE, (u32)d, DLVXD_LOAD_DRIVER, 0, 0, &eax);
    if (d == display_dn) {
        kprintf("configmg: mini-VDD %s PNP_NEW_DEVNODE: CR %x, CF %u\n", file, eax, !ok);
        /* The mini-VDD can update its dispatch table even if it declines
         * the node. Only an accepted node gets CONFIG_START. */
        if (!ok || eax != CR_SUCCESS || !d->handler)
            return;
    }
    if (!d->handler) {
        kprintf("configmg: %s did not take %s (CR %x)\n", file, d->id, eax);
        return;
    }
    config_start(d, dd, file);
}

/* Offer the enabled display node to the loaded mini-VDD that its
 * software key names, as Windows 98 SE does at boot (docs/cleanroom/
 * vdd.md, "Display devnode notification"): ATI BASE gives its display
 * driver valid selectors only after it. W98RW_VDD_PNP=0 turns this
 * off; a file name limits it to that mini-VDD. Never pick a VxD by load
 * order, or use the display setting to load a new one. */
static void display_boot(struct ddb *const *devs, const char *const *files, u32 n)
{
    const char *name = vmm_getenv("W98RW_VDD_PNP");
    if ((name && name[0] == '0' && !name[1]) || !display_dn || cm_disabled(display_dn->id))
        return;
    struct rkey *sk = config_dev_key(display_dn->id, 1, NULL, 0);
    const char *loader = reg_str(sk, "DevLoader");
    const char *mini = reg_str(reg_open(sk, "DEFAULT", 0), "minivdd");
    if (!loader || !same_file(loader, "*vdd") || !mini || (name && *name && !same_file(mini, name)))
        return;
    for (u32 i = 0; i < n; i++)
        if (files[i] && same_file(mini, files[i])) {
            start_node(display_dn, devs[i], files[i]);
            return;
        }
}

/* After the static VxDs are initialised: build the tree and start the
 * drivers of its nodes. */
static void blaster_boot(struct ddb *const *devs, const char *const *files, u32 n);

/* A legacy ISA card's node, ROOT\<pnp>\0000, with the same resources as
 * its boot and allocated configuration; its driver comes from the
 * registry and is loaded if it is not yet. */
static void driver_of(struct devnode *d, struct ddb *const *devs, const char *const *files, u32 n);
struct isares { u16 io[4], iolen[4]; u8 nio, irq, dma[2], ndma; };

static void isa_node(const char *pnp, const struct isares *rs, struct ddb *const *devs, const char *const *files,
                     u32 n)
{
    char id[40] = "ROOT\\";
    u32 k = 5;
    for (const char *p = pnp; *p; p++) id[k++] = *p;
    for (const char *p = "\\0000"; *p; p++) id[k++] = *p;
    id[k] = 0;
    struct devnode *d = dn_new(id, root);
    if (!d)
        return;
    for (u32 pass = 0; pass < 2; pass++) {
        struct logconf *l = cm_lc_add(d, pass ? ALLOC_LOG_CONF : BOOT_LOG_CONF, 1);
        if (!l)
            return;
        for (u32 i = 0; i < rs->nio; i++)
            add_io(l, rs->io[i], rs->iolen[i]);
        if (rs->irq < 16)           /* an AdLib has none */
            add_irq(l, rs->irq);
        for (u32 i = 0; i < rs->ndma; i++)
            add_dma(l, rs->dma[i]);
    }
    cm_dyn_key(d);                     /* as every node in Windows 98 */
    driver_of(d, devs, files, n);
    cm_dyn_key(d);                     /* its Problem after the driver */
}

/* The next VxD of a Driver value: names with blanks or commas between
 * them ("essolo.vxd essdm.vxd essswt.vxd"). 0 at the end. */
#define DRV_NAME 64
static int next_driver(const char **p, char name[DRV_NAME])
{
    u32 k = 0;
    while (**p == ' ' || **p == ',' || **p == '\t') ++*p;
    for (; **p && **p != ' ' && **p != ',' && **p != '\t'; ++*p)
        if (k < DRV_NAME - 1)
            name[k++] = **p;
    name[k] = 0;
    return k != 0;
}

/* a software key's DevLoader or Enumerator is the Configuration Manager itself */
static int by_configmg(struct rkey *sk, const char *name)
{
    const char *v = reg_str(sk, name);
    return v && same_file(v, "*CONFIGMG");
}

/* The VxDs that a software key names: Driver, or with DevLoader=*CONFIGMG
 * (the parent device of a card with several functions) DeviceDriver. */
static const char *driver_list(struct rkey *sk)
{
    return reg_str(sk, by_configmg(sk, "DevLoader") ? "DeviceDriver" : "Driver");
}

int cm_has_mf_children(struct devnode *d)
{
    return by_configmg(config_dev_key(d->id, 1, NULL, 0), "Enumerator");
}

/* The VxDs that the node's software key names, in their order, or NULL
 * and *problem (0: the device needs none). */
static const char *drivers_for(struct devnode *d, u32 *problem)
{
    struct rkey *sk = config_dev_key(d->id, 1, NULL, 0);
    const char *list = driver_list(sk);
    char name[DRV_NAME];
    const char *p = list;
    if (!list || !next_driver(&p, name)) {
        *problem = by_configmg(sk, "DevLoader") ? 0 : CM_PROB_NOT_CONFIGURED;
        return NULL;
    }
    if (cm_disabled(d->id)) {
        *problem = CM_PROB_DISABLED;
        kprintf("configmg: %s: disabled in the device manager, %s not started\n", d->id, list);
        return NULL;
    }
    return list;
}

/* One of them, loaded if it is not yet; NULL if it cannot be. */
static struct ddb *load_driver(struct devnode *d, const char *name, struct ddb *const *devs,
                               const char *const *files, u32 n)
{
    struct ddb *dd = NULL;
    for (u32 i = 0; i < n && !dd; i++)
        if (files[i] && same_file(name, files[i]))
            dd = devs[i];
    kprintf("configmg: %s: driver %s (registry)%s\n", d->id, name, dd ? "" : ", loading it");
    if (!dd) {                      /* through VXDLDR, which sends Sys_Dynamic_Device_Init */
        u32 h, e = vxdldr_load(name, VXDLDR_INIT_DEVICE, &dd, &h);
        if (e) {
            kprintf("configmg: %s: %s not loaded (VXDLDR error %u)\n", d->id, name, e);
            dd = NULL;
        }
    }
    return dd;
}

/* The registry's drivers for the node: all are loaded and offered the
 * node, then the one that registered for it starts it. */
static void driver_of(struct devnode *d, struct ddb *const *devs, const char *const *files, u32 n)
{
    char name[DRV_NAME];
    u32 problem = 0;
    const char *p = drivers_for(d, &problem);
    if (!p) {
        if (problem == CM_PROB_DISABLED)
            d->problem = problem;
        d->running = !problem;
        if (d->running && cm_has_mf_children(d))
            cm_later(d, CM_PEND_ENUM);
        return;
    }
    struct ddb *owner = NULL;
    char owner_name[DRV_NAME];
    while (next_driver(&p, name)) {
        u32 cr = CR_SUCCESS;
        struct ddb *dd = load_driver(d, name, devs, files, n);
        if (!dd)
            continue;
        vmm_control(dd, PNP_NEW_DEVNODE, (u32)d, DLVXD_LOAD_DRIVER, 0, 0, &cr);
        if (owner)
            continue;
        if (d->handler) {
            owner = dd;
            memcpy(owner_name, name, sizeof name);
        } else {
            kprintf("configmg: %s did not take %s (CR %x)\n", name, d->id, cr);
        }
    }
    if (owner)
        config_start(d, owner, owner_name);
}

/* the VxDs of the boot, while configmg_boot runs */
static struct ddb *const *boot_devs;
static const char *const *boot_files;
static u32 boot_n;

u32 cm_offer_driver(struct devnode *d)
{
    char name[DRV_NAME];
    u32 problem = 0;
    const char *p = drivers_for(d, &problem);
    if (!p)
        return problem;
    d->driver = NULL;
    int joystick = 0;
    while (next_driver(&p, name)) {
        u32 cr = CR_SUCCESS;
        struct ddb *dd = load_driver(d, name, boot_devs, boot_files, boot_n);
        if (!dd) {
            /* Windows' joystick VxD, which INFs copy from its disks. The
             * game port is read by WINMM and DINPUT here: the device only
             * needs its ports. */
            joystick |= same_file(name, "vjoyd.vxd");
            continue;
        }
        vmm_control(dd, PNP_NEW_DEVNODE, (u32)d, DLVXD_LOAD_DRIVER, 0, 0, &cr);
        kprintf("configmg: %s offered to %s: CR %x\n", d->id, name, cr);
        if (!d->driver && (cr == CR_SUCCESS || cr == CR_DEFAULT))
            d->driver = dd;
    }
    return d->driver || joystick ? 0 : CM_PROB_DEVLOADER_FAILED;
}

void configmg_boot(struct ddb *const *devs, const char *const *files, u32 n)
{
    boot_devs = devs;
    boot_files = files;
    boot_n = n;
    display_boot(devs, files, n);
    vdd_report();
    blaster_boot(devs, files, n);
    cm_booted();                    /* the nodes the drivers made meanwhile */
    boot_n = 0;                     /* later the list may have changed: VXDLDR knows */
    gart_boot();                    /* AGP: the chipset's GART miniport, if there is one */
    ntk_boot();                     /* the WDM devices, if there are any */
}

/* Device nodes require explicit, valid ISA resources. */
static int sound_resources(const struct isa_sound *cfg, struct isares *rs, u16 ports)
{
    u32 base = sound_get(cfg, SOUND_BASE, ~0u);
    u32 irq = sound_get(cfg, SOUND_IRQ, ~0u);
    u32 dma = sound_get(cfg, SOUND_DMA8, ~0u);
    if (base == ~0u || irq >= 16 || dma >= 8)
        return 0;
    *rs = (struct isares){ .irq = (u8)irq, .nio = 1, .io = { (u16)base }, .iolen = { ports },
                           .ndma = 1, .dma = { (u8)dma } };
    return 1;
}

/* Legacy devices installed by hand (DRVINST /H *ESS1681): every
 * HKLM\Enum\ROOT\<id>\0000 with a Driver and a Resources value gets a
 * node with those resources, unless the id has one already (BLASTER,
 * W98RW_WSS). docs/cleanroom/configmg.md, "Legacy devices from the
 * registry". display: only the first display adapter, as display_dn. */
static void root_devices(struct ddb *const *devs, const char *const *files, u32 n, int display)
{
    struct rkey *rk = reg_open(reg_predef(HKEY_LOCAL_MACHINE), "Enum\\ROOT", 0);
    for (u32 i = 0; rk; i++) {
        struct rkey *dk = reg_subkey(rk, i);
        if (!dk)
            break;
        struct rkey *ik = reg_open(dk, "0000", 0);
        const char *res = reg_str(ik, "Resources");
        char pnp[128], id[80] = "ROOT\\";
        if (!res || !reg_str(ik, "Driver") || reg_key_path(dk, pnp, sizeof pnp) == 0)
            continue;
        const char *leaf = pnp;
        for (const char *p = pnp; *p; p++)
            if (*p == '\\')
                leaf = p + 1;
        u32 k = 5;
        for (const char *p = leaf; *p && k < sizeof id - 6; p++) id[k++] = *p;
        for (const char *p = "\\0000"; *p; p++) id[k++] = *p;
        id[k] = 0;
        struct isa_res ir;
        if (configmg_node_of(id))
            continue;
        if (display) {
            const char *loader = reg_str(config_dev_key(id, 1, NULL, 0), "DevLoader");
            if (!loader || !same_file(loader, "*vdd"))
                continue;
        }
        if (!parse_isa_resources(res, &ir)) {
            kprintf("configmg: %s: cannot read Resources \"%s\"\n", id, res);
            continue;
        }
        struct isares rs = { .nio = ir.nio, .irq = ir.irq, .ndma = ir.ndma };
        for (u32 j = 0; j < ir.nio; j++)
            rs.io[j] = ir.io[j], rs.iolen[j] = ir.iolen[j];
        for (u32 j = 0; j < ir.ndma; j++)
            rs.dma[j] = ir.dma[j];
        kprintf("configmg: %s: I/O %x", id, rs.io[0]);
        if (rs.irq < 16)
            kprintf(", IRQ %u", rs.irq);
        if (rs.ndma)
            kprintf(", DMA %u", rs.dma[0]);
        kprintf(" (registry)\n");
        isa_node(leaf, &rs, devs, files, n);
        if (display && (display_dn = (struct devnode *)configmg_node_of(id)) != NULL)
            break;
    }
}

/* After configmg_pci: a display adapter on the VL or ISA bus, which only
 * the registry knows. A PCI one comes first. */
void configmg_root_display(void)
{
    if (!display_dn)
        root_devices(NULL, NULL, 0, 1);
}

/* The Sound Blaster from BLASTER=A I D H P T (*PNPB003: base, MPU-401,
 * AdLib ports, IRQ, 8- and 16-bit DMA), and a Windows Sound System codec
 * from W98RW_WSS=A I D (*PNPB007: the codec's 8 ports with the AdLib
 * ports, IRQ, DMA; QEMU's cs4231a is A530 I9 D3), as Windows 98's
 * detection would have found them. */
static void blaster_boot(struct ddb *const *devs, const char *const *files, u32 n)
{
    for (u32 i = 0; i < npcivxd; i++)
        driver_of(pcivxd[i], devs, files, n);
    if (!root)
        return;
    struct isares rs;
    struct isa_sound cfg = parse_isa_sound(vmm_getenv("BLASTER"), SOUND_LAST_VALID);
    if (sound_resources(&cfg, &rs, 16)) {
        u32 mpu = sound_get(&cfg, SOUND_MPU, ~0u);
        u32 d16 = sound_get(&cfg, SOUND_DMA16, ~0u);
        if (mpu != ~0u)
            rs.io[rs.nio] = (u16)mpu, rs.iolen[rs.nio++] = 2;
        rs.io[rs.nio] = 0x388, rs.iolen[rs.nio++] = 4;
        if (d16 < 8 && d16 != rs.dma[0])
            rs.dma[rs.ndma++] = (u8)d16;
        kprintf("configmg: ROOT\\%s\\0000: I/O %x, IRQ %u, DMA %u/%u (BLASTER)\n", sb_pnp, rs.io[0], rs.irq,
                rs.dma[0], d16 < 8 ? d16 : rs.dma[0]);
        isa_node(sb_pnp, &rs, devs, files, n);
    }
    cfg = parse_isa_sound(vmm_getenv("W98RW_WSS"), SOUND_LAST_VALID);
    if (sound_resources(&cfg, &rs, 8)) {
        rs.io[rs.nio] = 0x388, rs.iolen[rs.nio++] = 4;
        kprintf("configmg: ROOT\\*PNPB007\\0000: I/O %x, IRQ %u, DMA %u (W98RW_WSS)\n",
                rs.io[0], rs.irq, rs.dma[0]);
        isa_node("*PNPB007", &rs, devs, files, n);
    }
    root_devices(devs, files, n, 0);
}

/* ------------------------------------------------------------- PM API */

/* INT 2Fh AX=1684h BX=33h from a DPMI client (a display driver): AX =
 * the function, numbered as the VxD services; the CM_ call's arguments
 * are those of the VxD service, cdecl on the client's 16-bit stack at
 * SS:BP+4 (the CM_ wrapper's own frame, near return), pointers as 16:16
 * far pointers. Answer in AX. Observed with Windows 98's ATI driver; the
 * frame position is our choice (see docs/cleanroom/configmg.md). */
static const struct { u8 fn; const char *args; } pm_fns[] = {
    { 0x02, "ppd" }, { 0x03, "pdd" }, { 0x04, "pdd" }, { 0x05, "pdd" },
    { 0x06, "pdd" }, { 0x07, "dpdd" }, { 0x08, "pdd" }, { 0x09, "pddd" },
    { 0x0A, "dddd" }, { 0x1A, "pdd" }, { 0x1B, "pdd" }, { 0x1F, "pddpd" },
    { 0x21, "pdd" }, { 0x22, "dpdd" }, { 0x36, "ppdd" }, { 0x3B, "pdd" },
    { 0x3C, "pdpd" }, { 0x3D, "dppdd" }, { 0x3E, "dppdppd" }, { 0x3F, "dppdpdd" },
    { 0x44, "dppd" }, { 0x54, "dddpdd" },
};

void configmg_pm_api(struct regs *r)
{
    static u8 told[0x100 / 8];
    const u32 *tab = (const u32 *)configmg_ddb.svc_table;
    u32 fn = r->eax & 0xFFFF;
    u32 res = CR_FAILURE;
    if (fn == 0) {
        res = 0x0400;               /* version 4.00 */
    } else {
        const char *a = NULL;
        for (u32 i = 0; i < sizeof pm_fns / sizeof pm_fns[0]; i++)
            if (pm_fns[i].fn == fn)
                a = pm_fns[i].args;
        if (a) {
            u32 v[8] = { 0 }, n = 0;
            uptr sp = dpmi_sel_base((u16)r->ss) + (r->ebp & 0xFFFF) + 4;
            for (; a[n]; n++) {
                u32 x = *(const u32 *)sp;
                sp += 4;
                v[n] = a[n] == 'p' && x ? dpmi_sel_base((u16)(x >> 16)) + (x & 0xFFFF) : x;
            }
            res = ((u32 (*)(u32, u32, u32, u32, u32, u32, u32, u32))tab[fn])(
                    v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7]);
        } else if (fn < 0x100 && !(told[fn / 8] & (1u << (fn % 8)))) {
            told[fn / 8] |= (u8)(1u << (fn % 8));
            kprintf("configmg: PM API function %x not provided\n", fn);
        }
    }
    if (vmm_trace)
        kprintf("configmg: PM API %x -> %x\n", fn, res);
    r->eax = (r->eax & 0xFFFF0000u) | (res & 0xFFFF);
    if ((fn == 0x07 || fn == 0x3D) && res == CR_BUFFER_SMALL)
        r->eflags |= EFL_CF;
    else
        r->eflags &= ~EFL_CF;
}
