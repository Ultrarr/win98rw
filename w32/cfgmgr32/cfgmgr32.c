/* CFGMGR32.DLL for win98rw: the Configuration Manager's user-mode calls.
 *
 * Programs (and the control panel's device manager) use it to find a
 * device's node and read its status and resources. The nodes are the
 * kernel's CONFIGMG tree (kernel/configmg.c): CM_Locate_DevNode finds a
 * node by its device id (vendor API 448h), CM_Get_DevNode_Status and the
 * logical configuration calls read what vendor API 449h gives: status,
 * problem and the node's allocated configuration as a CMCONFIG, which is
 * served as the allocated (and boot) logical configuration with one
 * resource descriptor per range, in the Win32 SDK's cfgmgr32.h layout
 * (MEM_DES, IO_DES, DMA_DES, IRQ_DES with the allocated values and no
 * ranges). docs/cleanroom/configmg.md section 4. Walking the tree
 * (parent, child, sibling) finds nothing yet.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define _CFGMGR32_
#include "../lib/mini.h"
#include <cfgmgr32.h>

/* ---------------------------------------------------------- vendor API */

static struct { u32 off; u16 sel; } __attribute__((packed)) ventry;
static int vstate;                      /* 0 not looked, 1 have it, -1 none */

static u32 vendor(u32 fn, u32 *ebx, u32 esi)
{
    if (!vstate) {
        u32 eax = 0x168A, edi = 0;
        u16 es = 0;
        __asm__ volatile("push %%es\n\t"
                         "int $0x2f\n\t"
                         "movw %%es, %w1\n\t"
                         "pop %%es"
                         : "+a"(eax), "=r"(es), "+D"(edi)
                         : "S"("W98RW")
                         : "memory", "cc");
        vstate = (eax & 0xFF) || !es ? -1 : 1;
        ventry.sel = es;
        ventry.off = edi;
    }
    if (vstate < 0)
        return 1;
    u32 a = fn, b = ebx ? *ebx : 0, c = 0, d = 0, s = esi;
    __asm__ volatile("lcall *%[ep]" : "+a"(a), "+b"(b), "+c"(c), "+d"(d), "+S"(s)
                     : [ep] "m"(ventry) : "memory", "cc", "edi");
    if (ebx) *ebx = b;
    return a;
}

/* CMCONFIG (the DDK's configmg.h; the kernel's layout) */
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

struct nodeinfo {
    u32 status, problem;
    struct cmconfig c;
};

static int node_info(DEVINST dn, struct nodeinfo *ni)
{
    u32 b = dn;
    return dn && vendor(0x449, &b, (u32)ni) == 0;
}

/* Handles: a logical configuration is its node with the low bit set
 * (nodes are aligned, in the kernel's half); a resource descriptor is
 * RD_MAGIC + 2 x a slot of a small ring (node, type, index): even. */
#define RD_MAGIC 0x52440000u
struct rdslot { DEVINST dn; RESOURCEID type; u32 index; };
static struct rdslot rds[64];
static u32 nextrd;

static int lc_node(LOG_CONF lc, DEVINST *dn)
{
    if (!(lc & 1) || lc < 0x80000000u)
        return 0;
    *dn = lc & ~1u;
    return 1;
}

static struct rdslot *rd_of(RES_DES rd)
{
    if ((rd & 0xFFFF0001u) != RD_MAGIC || (rd & 0xFFFF) >> 1 >= 64)
        return 0;
    return &rds[(rd & 0xFFFF) >> 1];
}

static u32 count_of(const struct cmconfig *c, RESOURCEID t)
{
    switch (t) {
    case ResType_Mem: return c->nmem;
    case ResType_IO: return c->nio;
    case ResType_DMA: return c->ndma;
    case ResType_IRQ: return c->nirq;
    }
    return 0;
}

EXPORT CONFIGRET WINAPI CM_Locate_DevNodeA(PDEVINST dn, DEVINSTID_A id, ULONG flags)
{
    if (!dn)
        return CR_INVALID_POINTER;
    *dn = 0;
    u32 b = 0;
    if (!id || !*id || vendor(0x448, &b, (u32)id) || !b)
        return CR_NO_SUCH_DEVNODE;
    *dn = b;
    return CR_SUCCESS;
}

EXPORT CONFIGRET WINAPI CM_Get_DevNode_Status(PULONG st, PULONG prob, DEVINST dn, ULONG flags)
{
    struct nodeinfo ni;
    if (!st || !prob)
        return CR_INVALID_POINTER;
    if (!node_info(dn, &ni))
        return CR_INVALID_DEVNODE;
    *st = ni.status;
    *prob = ni.problem;
    return CR_SUCCESS;
}

/* ALLOC_LOG_CONF and BOOT_LOG_CONF: the allocated configuration, when
 * the node has any resource */
EXPORT CONFIGRET WINAPI CM_Get_First_Log_Conf(PLOG_CONF lc, DEVINST dn, ULONG flags)
{
    struct nodeinfo ni;
    if (lc)
        *lc = 0;
    if (!node_info(dn, &ni))
        return CR_INVALID_DEVNODE;
    if ((flags != ALLOC_LOG_CONF && flags != BOOT_LOG_CONF) ||
        !(ni.c.nmem + ni.c.nio + ni.c.ndma + ni.c.nirq))
        return CR_NO_MORE_LOG_CONF;
    if (lc)
        *lc = dn | 1;
    return CR_SUCCESS;
}

EXPORT CONFIGRET WINAPI CM_Get_Next_Log_Conf(PLOG_CONF lc, LOG_CONF cur, ULONG flags)
{
    if (lc)
        *lc = 0;
    return CR_NO_MORE_LOG_CONF;
}

/* the descriptors in the order memory, I/O, DMA, IRQ */
EXPORT CONFIGRET WINAPI CM_Get_Next_Res_Des(PRES_DES rd, RES_DES cur, RESOURCEID for_id, PRESOURCEID id, ULONG flags)
{
    static const RESOURCEID order[4] = { ResType_Mem, ResType_IO, ResType_DMA, ResType_IRQ };
    DEVINST dn;
    u32 t = 0, i = 0;
    struct rdslot *r = 0;
    if (!rd)
        return CR_INVALID_POINTER;
    *rd = 0;
    if (!lc_node(cur, &dn)) {
        if (!(r = rd_of(cur)))
            return CR_INVALID_RES_DES;
        dn = r->dn;
        while (t < 4 && order[t] != r->type)
            t++;
        i = r->index + 1;
    }
    struct nodeinfo ni;
    if (!node_info(dn, &ni))
        return CR_INVALID_DEVNODE;
    for (; t < 4; t++, i = 0) {
        if (for_id != ResType_All && for_id != order[t])
            continue;
        if (i < count_of(&ni.c, order[t])) {
            u32 k = nextrd++ % 64;
            rds[k].dn = dn;
            rds[k].type = order[t];
            rds[k].index = i;
            *rd = RD_MAGIC | k << 1;
            if (id)
                *id = order[t];
            return CR_SUCCESS;
        }
    }
    return CR_NO_MORE_RES_DES;
}

static ULONG des_size(RESOURCEID t)
{
    switch (t) {
    case ResType_Mem: return sizeof(MEM_DES);
    case ResType_IO: return sizeof(IO_DES);
    case ResType_DMA: return sizeof(DMA_DES);
    case ResType_IRQ: return sizeof(IRQ_DES);
    }
    return 0;
}

EXPORT CONFIGRET WINAPI CM_Get_Res_Des_Data_Size(PULONG size, RES_DES rd, ULONG flags)
{
    struct rdslot *r = rd_of(rd);
    if (!size)
        return CR_INVALID_POINTER;
    *size = 0;
    if (!r)
        return CR_INVALID_RES_DES;
    *size = des_size(r->type);
    return CR_SUCCESS;
}

EXPORT CONFIGRET WINAPI CM_Get_Res_Des_Data(RES_DES rd, PVOID buf, ULONG len, ULONG flags)
{
    struct rdslot *r = rd_of(rd);
    struct nodeinfo ni;
    if (!buf)
        return CR_INVALID_POINTER;
    if (!r)
        return CR_INVALID_RES_DES;
    if (len < des_size(r->type))
        return CR_BUFFER_SMALL;
    if (!node_info(r->dn, &ni) || r->index >= count_of(&ni.c, r->type))
        return CR_INVALID_RES_DES;
    const struct cmconfig *c = &ni.c;
    u32 i = r->index;
    memset(buf, 0, des_size(r->type));
    switch (r->type) {
    case ResType_Mem: {
        MEM_DES *m = buf;
        m->MD_Type = sizeof(MEM_RANGE);
        m->MD_Alloc_Base = c->mem_base[i];
        m->MD_Alloc_End = (DWORDLONG)c->mem_base[i] + c->mem_len[i] - 1;
        m->MD_Flags = c->mem_attr[i];
        break;
    }
    case ResType_IO: {
        IO_DES *o = buf;
        o->IOD_Type = sizeof(IO_RANGE);
        o->IOD_Alloc_Base = c->io_base[i];
        o->IOD_Alloc_End = (DWORDLONG)c->io_base[i] + c->io_len[i] - 1;
        break;
    }
    case ResType_DMA: {
        DMA_DES *d = buf;
        d->DD_Type = sizeof(DMA_RANGE);
        d->DD_Flags = c->dma_attr[i];
        d->DD_Alloc_Chan = c->dma[i];
        break;
    }
    case ResType_IRQ: {
        IRQ_DES *q = buf;
        q->IRQD_Type = sizeof(IRQ_RANGE);
        q->IRQD_Flags = c->irq_attr[i];
        q->IRQD_Alloc_Num = c->irq[i];
        q->IRQD_Affinity = 1;
        break;
    }
    }
    return CR_SUCCESS;
}

EXPORT CONFIGRET WINAPI CM_Free_Log_Conf_Handle(LOG_CONF lc) { return CR_SUCCESS; }
EXPORT CONFIGRET WINAPI CM_Free_Res_Des_Handle(RES_DES rd) { return CR_SUCCESS; }
EXPORT CONFIGRET WINAPI CM_Get_Child(PDEVINST c, DEVINST dn, ULONG flags) { if (c) *c = 0; return CR_NO_SUCH_DEVNODE; }
EXPORT CONFIGRET WINAPI CM_Get_Sibling(PDEVINST s, DEVINST dn, ULONG flags) { if (s) *s = 0; return CR_NO_SUCH_DEVNODE; }
EXPORT CONFIGRET WINAPI CM_Get_Parent(PDEVINST p, DEVINST dn, ULONG flags) { if (p) *p = 0; return CR_NO_SUCH_DEVNODE; }
EXPORT CONFIGRET WINAPI CM_Get_Device_IDA(DEVINST dn, PSTR buf, ULONG len, ULONG flags) { return CR_NO_SUCH_DEVNODE; }

EXPORT BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }
