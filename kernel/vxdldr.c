/* SPDX-License-Identifier: GPL-2.0-or-later
 * VXDLDR (device 27h), built into the kernel: loads and unloads dynamic
 * VxDs at run time, for other VxDs (IOS and CONFIGMG load their drivers
 * this way), for the CONFIGMG built into the kernel, and for DOS programs
 * through its V86 API.
 *
 * Written from docs/cleanroom/vxd-services.md (sections 1 and 6.1) under
 * docs/CLEANROOM.md. A loaded device gets a DeviceInfo record, laid out as
 * in the DDK's vxdldr.inc (packed); its address is the device handle, and
 * the records form the list that VXDLDR_GetDeviceList returns. Files are
 * read through DOS while the kernel boots (the loader's buffer carries the
 * data) and through the kernel's own file system later; with that off, or
 * on a drive it does not have, later loads fail with VXDLDR_ERR_IN_DOS. */
#include "kernel.h"
#include "vmmint.h"
#include "kfs.h"
#include <stddef.h>

#define ERR_OUT_OF_MEMORY 1
#define ERR_IN_DOS 2
#define ERR_FILE_OPEN_ERROR 3
#define ERR_FILE_READ 4
#define ERR_DUPLICATE_DEVICE 5
#define ERR_BAD_DEVICE_FILE 6
#define ERR_DEVICE_REFUSED 7
#define ERR_NO_SUCH_DEVICE 8
#define ERR_DEVICE_UNLOADABLE 9
#define ERR_BAD_API_FUNCTION 11

#define NOTIFY_OBJECTUNLOAD 0
#define NOTIFY_OBJECTLOAD 1
#define SVC_NOTIFY 15
#define NSVC 18

#define SYS_DYNAMIC_DEVICE_INIT 0x1B
#define SYS_DYNAMIC_DEVICE_EXIT 0x1C
#define LCODE_OBJ 1
#define LDATA_OBJ 2
#define LE_DYNAMIC 0x38000u          /* module flags of a dynamic VxD */
#define LE_OBJ_EXEC 4                /* object flag: executable */
#define DI_SIGNATURE 0x49446E57u     /* 'WnDI': our choice, the value is not documented */

struct __attribute__((packed)) devinfo {
    u32 next;                       /* DeviceInfo *, NULL at the end */
    u8 loadcount;
    u32 ddb;
    u16 id;
    u32 name;                       /* the module name from the LE header */
    u32 signature;
    u32 objcount;
    u32 objinfo;
    u32 v86_csip, pm_csip;
};
_Static_assert(sizeof(struct devinfo) == 0x23, "DeviceInfo is packed, 23h bytes");

struct objinfo { u32 lin, size, type, resident; };

struct dyn {                        /* the DeviceInfo first: its address is the handle */
    struct devinfo di;
    u8 pending;                     /* loaded with flags 0, no DevInitSucceeded/Failed yet */
    char modname[33];
    char file[13];
    struct objinfo obj[LE_MAX_OBJ];
    struct le_image img;
};

static struct dyn *zombies[4];      /* unloaded by VXDLDR_UnloadMe, freed later */
static u32 vxdldr_tab[NSVC];

/* The list in DeviceInfo order: VXDLDR_GetDeviceList walks the same. */
static struct dyn *head;

static struct dyn *of_handle(u32 h)
{
    for (struct dyn *d = head; d; d = (struct dyn *)d->di.next)
        if ((u32)d == h)
            return d;
    return NULL;
}

static struct dyn *by_name(const char *name)
{
    for (struct dyn *d = head; d; d = (struct dyn *)d->di.next) {
        const char *a = d->modname, *b = name;
        while (*a && *a == *b)      /* case-sensitive, as RBIL says */
            a++, b++;
        if (!*a && !*b)
            return d;
    }
    return NULL;
}

static struct dyn *by_id(u32 id)
{
    for (struct dyn *d = head; d; d = (struct dyn *)d->di.next)
        if (d->di.id == id)
            return d;
    return NULL;
}

static void unlink_dyn(struct dyn *x)
{
    if (head == x) {
        head = (struct dyn *)x->di.next;
    } else {
        for (struct dyn *d = head; d; d = (struct dyn *)d->di.next)
            if (d->di.next == (u32)x) {
                d->di.next = x->di.next;
                break;
            }
    }
    x->di.next = 0;
}

/* VXDLDR_Notify goes through our own service 15, so hooks see it. */
static void notify(struct dyn *d, u32 code, u32 obj)
{
    struct cregs c = { code, (u32)&d->obj[obj], 0, obj, 0, (u32)&d->di, 0 };
    vmm_call(vxdldr_tab[SVC_NOTIFY], &c);
}

static void free_dyn(struct dyn *d)
{
    le_unload(&d->img);
    heap_free(d);
}

static void reap(void)
{
    for (u32 i = 0; i < sizeof zombies / sizeof zombies[0]; i++)
        if (zombies[i]) {
            free_dyn(zombies[i]);
            zombies[i] = NULL;
        }
}

/* Takes a device out of every list; frees it unless `later`. */
static void drop(struct dyn *d, int later)
{
    for (u32 i = d->di.objcount; i-- > 0;)
        notify(d, NOTIFY_OBJECTUNLOAD, i);
    vmm_remove_device((struct ddb *)d->di.ddb);
    unlink_dyn(d);
    if (later)
        for (u32 i = 0; i < sizeof zombies / sizeof zombies[0]; i++)
            if (!zombies[i]) {
                zombies[i] = d;
                return;
            }
    free_dyn(d);
}


/* The LE header of a file image, or NULL; *mflags = its module flags and
 * name = the module name (the first resident name). */
static const u8 *le_header(const u8 *f, u32 len, u32 *mflags, char *name, u32 cap)
{
    if (len < 0x40 || rd16(f) != 0x5A4D)
        return NULL;
    u32 lfa = rd32(f + 0x3C);
    if (lfa > len || len - lfa < 0xC4 || f[lfa] != 'L' || f[lfa + 1] != 'E')
        return NULL;
    const u8 *le = f + lfa;
    *mflags = rd32(le + 0x10);
    u32 rn = lfa + rd32(le + 0x58), n = 0;
    if (rn < len) {
        u32 k = f[rn];
        for (; n < k && n + 1 < cap && rn + 1 + n < len; n++)
            name[n] = (char)f[rn + 1 + n];
    }
    name[n] = 0;
    return le;
}

static const char *base_name(const char *p)
{
    const char *b = p;
    for (; *p; p++)
        if (*p == '\\' || *p == ':' || *p == '/')
            b = p + 1;
    return b;
}

static void join(char *out, u32 cap, const char *a, const char *b, const char *c)
{
    u32 n = 0;
    for (const char *s = a; *s && n + 1 < cap; s++) out[n++] = *s;
    for (const char *s = b; *s && n + 1 < cap; s++) out[n++] = *s;
    for (const char *s = c; *s && n + 1 < cap; s++) out[n++] = *s;
    out[n] = 0;
}

/* vmm_load_file once the system runs: contiguous frames with the file */
static u32 load_later(const char *path, u32 *len, u32 *err)
{
    u32 taken, phys = 0, done = 0;
    int e;
    void *h = kfs_r0_open(path, 0, 1, 0, &taken, &e);
    *err = 1;
    if (!h)
        return 0;
    *len = kfs_r0_size(h);
    if (!*len) {
        *err = 2;
    } else if (!(phys = frame_alloc_contig((*len + 4095) / 4096))) {
        *err = 3;
    } else if (kfs_r0_rw(h, 0, P2V(phys), *len, 0, &done) || done != *len) {
        frame_free_contig(phys, (*len + 4095) / 4096);
        phys = 0;
        *err = 2;
    }
    kfs_r0_close(h);
    return phys;
}

/* Reads the file. A name with a drive or directory is used as given; a
 * bare one is tried in the current directory, then the Windows SYSTEM
 * directory, SYSTEM\VMM32 and SYSTEM\IOSUBSYS (our choice of order: the
 * real one is not documented). 0 or an error code. */
static u32 read_vxd(const char *name, u32 *phys, u32 *len)
{
    static const char *const dirs[] = { "SYSTEM\\", "SYSTEM\\VMM32\\", "SYSTEM\\IOSUBSYS\\" };
    char path[160];
    int bare = base_name(name) == name;
    u32 err = 0, worst = ERR_FILE_OPEN_ERROR;
    int later = !vmm_boot_io();
    for (u32 k = later && bare ? 1 : 0; k <= (bare ? 3u : 0u); k++) {
        if (k == 0)
            join(path, sizeof path, name, "", "");
        else
            join(path, sizeof path, vmm_windir(), dirs[k - 1], name);
        *phys = later ? load_later(path, len, &err) : vmm_load_file(path, len, &err);
        if (*phys) {
            kprintf("vxdldr: %s\n", path);
            return 0;
        }
        if (err == 2)
            worst = ERR_FILE_READ;
        else if (err == 3 && worst != ERR_FILE_READ)
            worst = ERR_OUT_OF_MEMORY;
    }
    return worst;
}

/* The file's image f (len bytes), which the caller frees afterwards. */
static u32 load_image(const u8 *f, u32 len, const char *file, u32 flags, struct dyn **out)
{
    u32 mflags = 0;
    char mod[33];
    if (!le_header(f, len, &mflags, mod, sizeof mod)) {
        kprintf("vxdldr: %s is not an LE file\n", file);
        return ERR_BAD_DEVICE_FILE;
    }
    if ((mflags & LE_DYNAMIC) != LE_DYNAMIC) {
        kprintf("vxdldr: %s is not a dynamic VxD (module flags %x)\n", file, mflags);
        return ERR_BAD_DEVICE_FILE;     /* our choice of code */
    }
    struct dyn *d = by_name(mod);
    if (d) {                        /* loaded once only; a second load counts */
        if (d->di.loadcount < 255)
            d->di.loadcount++;
        *out = d;
        return 0;
    }
    d = heap_alloc(sizeof *d, 1);
    if (!d)
        return ERR_OUT_OF_MEMORY;
    const char *bn = base_name(file);
    for (u32 i = 0; i < sizeof d->file - 1 && bn[i]; i++)
        d->file[i] = bn[i];
    memcpy(d->modname, mod, sizeof mod);
    int ok = le_load(f, len, d->file, &d->img);
    if (!ok) {
        le_unload(&d->img);
        heap_free(d);
        return ERR_BAD_DEVICE_FILE;
    }
    if (ntk_links(&d->img))
        ntk_services();             /* NTKERN for its services, before it starts */
    struct ddb *ddb = (struct ddb *)d->img.ddb;
    if (ddb->req_device && vmm_dev_by_id(ddb->req_device)) {
        kprintf("vxdldr: %s: device id %x is taken\n", file, ddb->req_device);
        free_dyn(d);
        return ERR_DUPLICATE_DEVICE;
    }
    d->di.loadcount = 1;
    d->di.ddb = (u32)ddb;
    d->di.id = ddb->req_device;
    d->di.name = (u32)d->modname;
    d->di.signature = DI_SIGNATURE;
    d->di.objcount = d->img.nobj;
    d->di.objinfo = (u32)d->obj;
    for (u32 i = 0; i < d->img.nobj; i++) {
        d->obj[i].lin = d->img.base[i];
        d->obj[i].size = d->img.size[i];
        d->obj[i].type = (d->img.flags[i] & LE_OBJ_EXEC) ? LCODE_OBJ : LDATA_OBJ;
        d->obj[i].resident = 0;
    }
    if (!vmm_add_device(ddb, d->file)) {
        free_dyn(d);
        return ERR_OUT_OF_MEMORY;
    }
    if (!head) {                    /* at the tail: the list keeps load order */
        head = d;
    } else {
        struct dyn *t = head;
        while (t->di.next)
            t = (struct dyn *)t->di.next;
        t->di.next = (u32)d;
    }
    kprintf("vxdldr: %.8s (%s) loaded, id %x\n", ddb->name, d->modname, ddb->req_device);
    for (u32 i = 0; i < d->img.nobj; i++)
        notify(d, NOTIFY_OBJECTLOAD, i);
    if (!(flags & VXDLDR_INIT_DEVICE)) {
        d->pending = 1;             /* the caller sends Sys_Dynamic_Device_Init */
    } else if (!vmm_dyn_control(ddb, SYS_DYNAMIC_DEVICE_INIT)) {
        kprintf("vxdldr: %.8s refused Sys_Dynamic_Device_Init\n", ddb->name);
        drop(d, 0);
        return ERR_DEVICE_REFUSED;
    }
    *out = d;
    return 0;
}

static u32 load(const char *file, u32 flags, struct dyn **out)
{
    reap();
    const char *dir = base_name(file) == file ? vmm_windir() : file;
    if (!vmm_boot_io() && (dir[1] != ':' || !kfs_vol((dir[0] | 0x20) - 'a'))) {
        kprintf("vxdldr: %s: files can only be loaded while the system starts\n", file);
        return ERR_IN_DOS;
    }
    u32 phys, len, e = read_vxd(file, &phys, &len);
    if (e)
        return e;
    e = load_image(P2V(phys), len, file, flags, out);
    frame_free_contig(phys, (len + 4095) / 4096);
    return e;
}

/* The device an image would load when SYSTEM.INI already loaded it at
 * boot: Windows 98 opens that one for CreateFile("\\.\NAME.VXD")
 * instead of loading the file again (ATI's Radeon driver opens its
 * mini-VDD so). NULL when the module is not a boot-time device. */
struct ddb *vxdldr_static_of(const u8 *f, u32 len)
{
    u32 mflags = 0;
    char mod[33];
    if (!le_header(f, len, &mflags, mod, sizeof mod) || by_name(mod))
        return NULL;
    return vmm_dev_by_name(mod);
}

u32 vxdldr_load_image(const u8 *f, u32 len, const char *file, struct ddb **ddb, u32 *handle)
{
    reap();
    struct dyn *d = NULL;
    u32 e = load_image(f, len, file, VXDLDR_INIT_DEVICE, &d);
    if (!e) {
        *ddb = (struct ddb *)d->di.ddb;
        *handle = (u32)d;
    }
    return e;
}

u32 vxdldr_load(const char *file, u32 flags, struct ddb **ddb, u32 *handle)
{
    struct dyn *d = NULL;
    u32 e = load(file, flags, &d);
    if (!e) {
        *ddb = (struct ddb *)d->di.ddb;
        *handle = (u32)d;
    }
    return e;
}

/* For IOS, which sends Sys_Dynamic_Device_Init itself (once per load
 * group) to a device it loaded with flags 0. */
int vxdldr_pending(u32 handle)
{
    struct dyn *d = of_handle(handle);
    return d && d->pending;
}

/* The device's initialisation is over: it stays, or it goes (no
 * Sys_Dynamic_Device_Exit: it never got going). */
void vxdldr_init_done(u32 handle, int ok)
{
    struct dyn *d = of_handle(handle);
    if (!d)
        return;
    if (ok)
        d->pending = 0;
    else
        drop(d, 0);
}

/* Sys_Dynamic_Device_Exit and out, whatever the load count. */
void vxdldr_unload_handle(u32 handle)
{
    reap();
    struct dyn *d = of_handle(handle);
    if (!d)
        return;
    vmm_dyn_control((struct ddb *)d->di.ddb, SYS_DYNAMIC_DEVICE_EXIT);
    kprintf("vxdldr: %.8s unloaded\n", ((struct ddb *)d->di.ddb)->name);
    drop(d, 0);
}

/* By id, or by module name when the id is the undefined one: the DDK
 * pages say 0 in one place and -1 in another, so both count (our choice). */
static u32 unload(u32 id, const char *name, int later)
{
    reap();
    id &= 0xFFFF;
    struct dyn *d = id == 0 || id == 0xFFFF ? (name ? by_name(name) : NULL) : by_id(id);
    if (!d)
        return ERR_NO_SUCH_DEVICE;
    if (d->di.loadcount > 1) {      /* our choice: only the last unload counts */
        d->di.loadcount--;
        return 0;
    }
    struct ddb *ddb = (struct ddb *)d->di.ddb;
    if (ddb->svc_table && ddb->svc_size)
        return ERR_DEVICE_UNLOADABLE;   /* others may have linked to its services */
    if (!vmm_dyn_control(ddb, SYS_DYNAMIC_DEVICE_EXIT))
        return ERR_DEVICE_REFUSED;
    kprintf("vxdldr: %.8s unloaded\n", ddb->name);
    drop(d, later);
    return 0;
}

/* One load less (a Win32 handle opened with FILE_FLAG_DELETE_ON_CLOSE was
 * closed): the last one sends Sys_Dynamic_Device_Exit and unloads. */
u32 vxdldr_release(u32 handle)
{
    reap();
    struct dyn *d = of_handle(handle);
    return d ? unload(0xFFFF, d->modname, 0) : ERR_NO_SUCH_DEVICE;
}

/* ------------------------------------------------------------ services */

static void result(struct sregs *f, u32 err)
{
    if (err) {
        f->eax = err;
        f->eflags |= EFL_CF;
    } else {
        f->eflags &= ~EFL_CF;
    }
}

static void s_get_version(struct sregs *f)
{
    f->eax = 0x0400;                /* 4.0: our choice */
    f->eflags &= ~EFL_CF;
}

/* EDX = file name, EAX = flags -> EAX = DDB, EDX = handle */
static void s_load_device(struct sregs *f)
{
    struct dyn *d = NULL;
    u32 e = f->edx ? load((const char *)f->edx, f->eax, &d) : ERR_FILE_OPEN_ERROR;
    if (e && f->edx) {
        /* a device the kernel has built in (DSOUND.VXD, which sound VxDs
         * load): no file, but the device is there, as it would be once
         * Windows 98 had loaded the file. EDX = 0: no handle to unload. */
        const char *p = (const char *)f->edx, *b = p;
        for (; *p; p++)
            if (*p == '\\' || *p == '/' || *p == ':')
                b = p + 1;
        char nm[9];
        u32 n = 0;
        while (n < 8 && b[n] && b[n] != '.') {
            nm[n] = b[n];
            n++;
        }
        nm[n] = 0;
        struct ddb *bi = n ? vmm_dev_by_name(nm) : NULL;
        if (bi && vmm_is_builtin(bi)) {
            kprintf("vxdldr: %s is built in: %.8s\n", (const char *)f->edx, bi->name);
            f->eax = (u32)bi;
            f->edx = 0;
            f->eflags &= ~EFL_CF;
            return;
        }
    }
    result(f, e);
    if (!e) {
        f->eax = d->di.ddb;
        f->edx = (u32)d;
    }
}

/* BX = device id, or the undefined id and EDX = module name */
static void s_unload_device(struct sregs *f) { result(f, unload(f->ebx, (const char *)f->edx, 0)); }

/* The same for the caller itself: its code must survive until it has
 * returned, so the memory goes at the next VXDLDR call (our choice). */
static void s_unload_me(struct sregs *f) { result(f, unload(f->ebx, (const char *)f->edx, 1)); }

/* EDX = handle */
static void s_init_succeeded(struct sregs *f)
{
    struct dyn *d = of_handle(f->edx);
    if (d)
        d->pending = 0;
    result(f, d ? 0 : ERR_NO_SUCH_DEVICE);
}

/* The device never got going: no Sys_Dynamic_Device_Exit (our choice). */
static void s_init_failed(struct sregs *f)
{
    struct dyn *d = of_handle(f->edx);
    if (d) {
        kprintf("vxdldr: %.8s failed its initialisation\n", ((struct ddb *)d->di.ddb)->name);
        drop(d, 1);                 /* the caller may be inside it */
    }
    result(f, d ? 0 : ERR_NO_SUCH_DEVICE);
}

static void s_device_list(struct sregs *f)
{
    f->eax = (u32)head;
    f->eflags &= ~EFL_CF;
}

/* Hook point: the hooks chain to this one, which does nothing. */
static void s_notify(struct sregs *f) { (void)f; }

/* V86 API (INT 2Fh AX=1684h BX=27h): AX = function.
 *   0  CF=0, AX=0, DX=version (DH major, DL minor)
 *   1  load and initialise the VxD named at DS:DX: AX=0 and ES:DI = its
 *      V86 API entry point, or CF=1 and AX=error
 *   2  unload: BX=device id, or FFFFh and DS:DX=module name
 *   else CF=1, AX=0Bh */
static void client_str(const struct regs *r, char *buf, u32 cap)
{
    uptr a = ((uptr)r->v86_ds << 4) + (r->edx & 0xFFFF);
    u32 n = 0;
    for (; n + 1 < cap && peek8(a + n); n++)
        buf[n] = (char)peek8(a + n);
    buf[n] = 0;
}

static void s_v86_api(struct sregs *f)
{
    struct regs *r = (struct regs *)(f->ebp - offsetof(struct regs, edi));
    char name[128];
    u32 e = 0;
    switch (r->eax & 0xFFFF) {
    case 0:
        r->eax &= 0xFFFF0000u;
        r->edx = (r->edx & 0xFFFF0000u) | 0x0400;
        break;
    case 1: {
        struct dyn *d = NULL;
        client_str(r, name, sizeof name);
        e = load(name, VXDLDR_INIT_DEVICE, &d);
        if (!e) {
            u16 seg, off;
            vmm_v86_api_addr((struct ddb *)d->di.ddb, &seg, &off);
            r->eax &= 0xFFFF0000u;
            r->v86_es = seg;
            r->edi = (r->edi & 0xFFFF0000u) | off;
        }
        break;
    }
    case 2:
        client_str(r, name, sizeof name);
        e = unload(r->ebx & 0xFFFF, name, 0);
        if (!e)
            r->eax &= 0xFFFF0000u;
        break;
    default:
        e = ERR_BAD_API_FUNCTION;
        break;
    }
    if (e) {
        r->eax = (r->eax & 0xFFFF0000u) | e;
        r->eflags |= EFL_CF;
    } else {
        r->eflags &= ~EFL_CF;
    }
}

struct ddb vxdldr_ddb = { .req_device = 0x27, .name = "VXDLDR  " };

void vxdldr_services(void)
{
    /* 7-14, 16, 17 are the PE loader's: logged as not implemented */
    static const struct builtin_svc s[] = {
        { 0, s_get_version },
        { 1, s_load_device },
        { 2, s_unload_device },
        { 3, s_init_succeeded },
        { 4, s_init_failed },
        { 5, s_device_list },
        { 6, s_unload_me },
        { SVC_NOTIFY, s_notify },
    };
    vmm_builtin(&vxdldr_ddb, vxdldr_tab, NSVC, s, sizeof s / sizeof s[0]);
    vxdldr_ddb.v86_api = vmm_thunk(0x277FFF, s_v86_api);
}

/* For VMM_GetVxDLocationList and _GetVxDName (vmm.c): the i-th dynamic
 * VxD's DDB and objects; 0 after the last. */
int vxdldr_module(u32 i, u32 *ddb, u32 *nobj, u32 *base, u32 *size)
{
    struct dyn *d = head;
    while (d && i--)
        d = (struct dyn *)d->di.next;
    if (!d)
        return 0;
    *ddb = d->di.ddb;
    *nobj = d->img.nobj;
    for (u32 k = 0; k < d->img.nobj; k++) {
        base[k] = d->obj[k].lin;
        size[k] = d->obj[k].size;
    }
    return 1;
}
