/* SPDX-License-Identifier: GPL-2.0-or-later
 * DeviceIoControl from Win32 programs to VxDs: the kernel's half of what
 * VWIN32 does on Windows 98. KERNEL32 opens "\\.\NAME" (a VxD that is
 * loaded, by its DDB name) or "\\.\FILE.VXD" (a dynamic VxD it has read
 * from disk) through the vendor API below; the VxD gets the
 * W32_DEVICEIOCONTROL control message with a DIOCParams block for the
 * open (DIOC_OPEN), each call and the close (DIOC_CLOSEHANDLE).
 *
 * Written from docs/cleanroom/dioc.md under docs/CLEANROOM.md.
 *
 * Vendor API (KERNEL32's, dpmi.c), EAX = 0 or a Win32 error code:
 *   440h  open the loaded VxD named by the string at ESI: EBX = handle
 *   441h  load the dynamic VxD whose file image is at ESI (ECX bytes,
 *         EDI = its file name) and open it; EDX bit 0: unload it when
 *         this handle is closed (FILE_FLAG_DELETE_ON_CLOSE): EBX = handle
 *   442h  close handle EBX
 *   443h  DeviceIoControl on handle EBX: ECX = code, ESI = 7 dwords (in,
 *         nin, out, nout, OVERLAPPED or 0, the Win32 handle, the count
 *         the program had): ECX = bytes returned
 * Our design. */
#include "kernel.h"
#include "vmmint.h"
#include "../common/vendor/devices.h"

#define W32_DEVICEIOCONTROL 0x23
#define DIOC_OPEN 0
#define DIOC_CLOSEHANDLE 0xFFFFFFFFu

#define E_FILE_NOT_FOUND 2
#define E_NOT_ENOUGH_MEMORY 8
#define E_INVALID_HANDLE 6
#define E_NOT_SUPPORTED 50
#define E_PARAM 87
#define E_TOO_MANY 4
#define E_BAD_EXE 193

struct diocparams {
    u32 internal1, vm, internal2, code;
    u32 in, nin, out, nout, pgot, overlapped, hdevice, tag;
};

#define MAX_DIOC 32
static struct dioc {
    struct ddb *ddb;                /* NULL: free */
    u32 ldr;                        /* VXDLDR's handle if we loaded it, else 0 */
    u8 unload;                      /* FILE_FLAG_DELETE_ON_CLOSE */
    u32 hwin32, tag;
} tab[MAX_DIOC];

/* the program's memory (below the kernel, mapped) */
static int user_ok(u32 p, u32 n) { return mm_mapped_range(p, n); }

/* A DeviceIoControl buffer: mapped below the kernel, or memory ring 3
 * may use itself. Windows 98 passes the pointers to the VxD unchecked;
 * ATI's ATI2CQAG.DLL hands its mini-VDD buffers inside the VxD's own
 * allocations (docs/cleanroom/dioc.md). */
static int buf_ok(u32 p, u32 n, int write) { return mm_mapped_range(p, n) || mm_ring3_range(p, n, write); }

static int user_str(u32 p, char *buf, u32 cap)
{
    for (u32 i = 0; i < cap; i++) {
        if (!user_ok(p + i, 1))
            return 0;
        buf[i] = *(const char *)(p + i);
        if (!buf[i])
            return 1;
    }
    return 0;
}

/* W32_DEVICEIOCONTROL: EAX the VxD returned (0 done, -1 pending, else a
 * Win32 error code). A VxD without the message leaves EAX as it was, the
 * message number, which counts as "not supported" at the open. */
static u32 send(struct dioc *d, u32 code, u32 in, u32 nin, u32 out, u32 nout, u32 *got)
{
    struct diocparams p = { 0 };
    u32 vm = vmm_handle(vm_cur);
    p.vm = vm;
    p.internal2 = (u32)d->ddb;
    p.code = code;
    p.in = in;
    p.nin = nin;
    p.out = out;
    p.nout = nout;
    p.pgot = (u32)got;
    p.hdevice = d->hwin32;
    p.tag = d->tag;
    /* EBX the DDB, ECX the code and EDX the Win32 handle, as on Windows
     * 98: the DDK's VxDs in C take them as arguments, and SMARTVSD
     * tells its requests apart by ECX */
    u32 eax = W32_DEVICEIOCONTROL;
    if (!vmm_control_ecx(d->ddb, W32_DEVICEIOCONTROL, (u32)d->ddb, code, d->hwin32, (u32)&p, 0, &eax) &&
        eax == W32_DEVICEIOCONTROL)
        eax = E_NOT_SUPPORTED;      /* carry set and nothing said */
    return eax;
}

static struct dioc *slot(void)
{
    for (u32 i = 0; i < MAX_DIOC; i++)
        if (!tab[i].ddb)
            return &tab[i];
    return NULL;
}

static struct dioc *of(u32 h)
{
    return h && h <= MAX_DIOC && tab[h - 1].ddb ? &tab[h - 1] : NULL;
}

/* DIOC_OPEN to a new handle's VxD: 0, or the error (the slot is freed). */
static u32 open_it(struct dioc *d, u32 tag)
{
    d->tag = tag;
    d->hwin32 = 0;
    u32 got = 0, e = send(d, DIOC_OPEN, 0, 0, 0, 0, &got);
    if (e) {
        kprintf("dioc: %.8s refused DIOC_OPEN (%x)\n", d->ddb->name, e);
        if (d->ldr)
            vxdldr_release(d->ldr);
        d->ddb = NULL;
        return E_NOT_SUPPORTED;
    }
    return 0;
}

void dioc_vendor_call(struct regs *r)
{
    u32 base = dpmi_sel_base((u16)r->ds), e = E_PARAM;
    u32 tag = r->edx >> 1;          /* the process (our choice: KERNEL32 passes its index) */
    switch (r->eax) {
    case W98RW_CM_LOCATE_DEVNODE: {   /* the CONFIGMG device node of an id (WINMM, native drivers) */
        char id[200];
        if (!user_str(base + r->esi, id, sizeof id))
            break;
        r->ebx = configmg_node_of(id);
        e = r->ebx ? 0 : E_FILE_NOT_FOUND;
        break;
    }
    case W98RW_CM_NODE_INFO: {        /* a node's status, problem and CMCONFIG (CFGMGR32): EBX node, ESI buffer of 224 */
        u32 p = base + r->esi, st = 0, pr = 0;
        u8 cfg[216];
        if (!user_ok(p, 224))
            break;
        if (configmg_node_info(r->ebx, &st, &pr, cfg)) {
            e = E_FILE_NOT_FOUND;
            break;
        }
        *(u32 *)p = st;
        *(u32 *)(p + 4) = pr;
        memcpy((void *)(p + 8), cfg, sizeof cfg);
        e = 0;
        break;
    }
    case W98RW_CM_NODE_DRIVER:        /* the device id of the VxD that took a node (WINMM): EBX node -> EBX id */
        r->ebx = configmg_node_driver(r->ebx);
        e = r->ebx ? 0 : E_FILE_NOT_FOUND;
        break;
    case W98RW_CM_SETUP_NODE:         /* a driver was installed for a node (DRVINST): EBX node */
        e = configmg_setup_node(r->ebx) ? E_FILE_NOT_FOUND : 0;
        break;
    case W98RW_VXD_OPEN: {
        char name[16];
        if (!user_str(base + r->esi, name, sizeof name))
            break;
        struct ddb *dd = vmm_dev_by_name(name);
        if (!dd || !dd->control) {
            e = E_FILE_NOT_FOUND;
            break;
        }
        struct dioc *d = slot();
        if (!d) {
            e = E_TOO_MANY;
            break;
        }
        d->ddb = dd;
        d->ldr = 0;
        d->unload = 0;
        e = open_it(d, tag);
        if (!e)
            r->ebx = (u32)(d - tab) + 1;
        break;
    }
    case W98RW_VXD_LOAD_OPEN: {
        char name[80];
        u32 f = base + r->esi, n = r->ecx;
        if (!n || !user_ok(f, n) || !user_str(base + r->edi, name, sizeof name))
            break;
        struct dioc *d = slot();
        if (!d) {
            e = E_TOO_MANY;
            break;
        }
        struct ddb *dd = vxdldr_static_of((const u8 *)f, n);
        if (dd && dd->control) {        /* loaded at boot: that one, it stays */
            d->ddb = dd;
            d->ldr = 0;
            d->unload = 0;
            e = open_it(d, tag);
            if (!e)
                r->ebx = (u32)(d - tab) + 1;
            break;
        }
        u32 h, le = vxdldr_load_image((const u8 *)f, n, name, &dd, &h);
        if (le && (dd = vxdldr_duplicate()) != NULL && dd->control) {
            d->ddb = dd;
            d->ldr = 0;
            d->unload = 0;
            e = open_it(d, tag);
            if (!e)
                r->ebx = (u32)(d - tab) + 1;
            break;
        }
        if (le) {
            kprintf("dioc: %s not loaded (VXDLDR error %u)\n", name, le);
            e = le == 1 ? E_NOT_ENOUGH_MEMORY : le == 6 ? E_BAD_EXE : E_NOT_SUPPORTED;
            break;
        }
        d->ddb = dd;
        d->ldr = h;
        d->unload = r->edx & 1;
        if (!d->unload)             /* stays for good: it keeps its load count */
            d->ldr = 0;
        e = open_it(d, tag);
        if (!e)
            r->ebx = (u32)(d - tab) + 1;
        break;
    }
    case W98RW_VXD_CLOSE: {
        struct dioc *d = of(r->ebx);
        if (!d) {
            e = E_INVALID_HANDLE;
            break;
        }
        u32 got = 0;
        send(d, DIOC_CLOSEHANDLE, 0, 0, 0, 0, &got);
        if (d->unload && d->ldr)
            vxdldr_release(d->ldr);
        d->ddb = NULL;
        e = 0;
        break;
    }
    case W98RW_VXD_IOCTL: {
        struct dioc *d = of(r->ebx);
        if (!d) {
            e = E_INVALID_HANDLE;
            break;
        }
        if (!user_ok(base + r->esi, 28))
            break;
        const u32 *a = (const u32 *)(base + r->esi);
        u32 in = a[0] ? base + a[0] : 0, out = a[2] ? base + a[2] : 0;
        if ((a[1] && (!in || !buf_ok(in, a[1], 0))) || (a[3] && (!out || !buf_ok(out, a[3], 1))))
            break;
        d->hwin32 = a[5];
        u32 got = a[6];             /* a VxD may leave the program's value */
        /* our choice: the call is always made synchronously (no
         * OVERLAPPED for the VxD), so it never answers "pending" */
        e = send(d, r->ecx, in, a[1], out, a[3], &got);
        if (e == 0xFFFFFFFFu)
            e = 0;
        r->ecx = got;
        break;
    }
    default:
        e = 1;                      /* ERROR_INVALID_FUNCTION */
        break;
    }
    r->eax = e;
}
