/* SPDX-License-Identifier: GPL-2.0-or-later
 * The I/O manager of WDM drivers (docs/WDM.md): drivers and devices,
 * names and symbolic links, device interfaces, the PCI bus driver whose
 * PDOs carry the devices CONFIGMG found, Plug and Play start, the calls of
 * Win32 programs (vendor API 430h-434h), DMA adapters, device properties
 * and the smaller Io* services. IRPs themselves are Wine's
 * (wine/iomgr.c). Everything is synchronous for the caller: a request
 * that pends is waited for, while timers, DPCs and threads run. Written
 * from the Windows DDK documentation of these functions. */
#include "ntk.h"
#include <initguid.h>
#include <wdmguid.h>
#include "../../common/vendor/devices.h"

#define NTKM_INITED 1                   /* DllInitialize was called */
#define NTKM_DRIVER 2                   /* loaded as a driver: DriverEntry instead */

static const WCHAR *const reg_services = L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\";

/* ---------------------------------------------------------- drivers */

static NTSTATUS NTAPI invalid_request(PDEVICE_OBJECT dev, PIRP irp)
{
    (void)dev;
    irp->IoStatus.Status = STATUS_INVALID_DEVICE_REQUEST;
    irp->IoStatus.Information = 0;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return STATUS_INVALID_DEVICE_REQUEST;
}

/* what IoAllocateDriverObjectExtension gave, by driver and id */
struct drvext { struct drvext *next; DRIVER_OBJECT *drv; PVOID id; ULONGLONG data[]; };
static struct drvext *drvexts;

static void release_driver(void *o)
{
    DRIVER_OBJECT *d = o;
    ntk_us_free(&d->DriverName);
    if (d->DriverExtension)
        ntk_us_free(&d->DriverExtension->ServiceKeyName);
    for (struct drvext **p = &drvexts, *e; (e = *p);) {
        if (e->drv != d) {
            p = &e->next;
            continue;
        }
        *p = e->next;
        pool_free(e);
    }
}

static DRIVER_OBJECT *new_driver(const char *svc)
{
    DRIVER_OBJECT *d = ob_create(OBT_DRIVER, sizeof(DRIVER_OBJECT) + sizeof(DRIVER_EXTENSION), release_driver);
    if (!d)
        return NULL;
    d->Type = 4;                        /* IO_TYPE_DRIVER */
    d->Size = sizeof(DRIVER_OBJECT);
    d->DriverExtension = (PDRIVER_EXTENSION)(d + 1);
    d->DriverExtension->DriverObject = d;
    for (int i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; i++)
        d->MajorFunction[i] = invalid_request;
    ntk_us_make(&d->DriverName, L"\\Driver\\", svc, NULL, 0);
    ntk_us_make(&d->DriverExtension->ServiceKeyName, NULL, svc, NULL, 0);
    ob_set_name(d, &d->DriverName);
    return d;
}

/* DllInitialize of export drivers (PORTCLS.SYS and the like) that came
 * in as imports, once each */
static void init_export_drivers(void)
{
    for (struct ntk_module *m = ldr->first(); m; m = m->next) {
        if (m->flags & NTKM_INITED)
            continue;
        m->flags |= NTKM_INITED;
        if (m->driver)
            continue;
        ULONG n = strlen(m->name);
        if (n < 5 || m->name[n - 4] != '.' || m->name[n - 3] != 'S')    /* .SYS only */
            continue;
        NTSTATUS (NTAPI *init)(PUNICODE_STRING) = (void *)ldr->export(m, "DllInitialize");
        if (!init)
            continue;
        char svc[32];
        ntk_fmt(svc, sizeof svc, "%.*s", (int)n - 4, m->name);
        UNICODE_STRING path;
        if (ntk_us_make(&path, reg_services, svc, NULL, 0))
            continue;
        NTSTATUS s = init(&path);
        ntk_log("ntoskrnl: %s DllInitialize: %x\n", m->name, s);
        ntk_us_free(&path);
    }
}

/* Whether a module nobody needs any more may leave the memory: a driver
 * that failed, or an export driver loaded for it, whose code may have run.
 * The latter needs a DllUnload that agrees (Windows DDK). */
static int may_unload(struct ntk_module *m)
{
    if (!(m->flags & NTKM_DRIVER)) {
        NTSTATUS (NTAPI *exit)(void) = (void *)ldr->export(m, "DllUnload");
        if (!exit)
            return 0;
        NTSTATUS s = exit();
        ntk_log("ntoskrnl: %s DllUnload: %x\n", m->name, s);
        if (!NT_SUCCESS(s))
            return 0;
    }
    const char *left = ke_uses(m->base, m->size);
    if (left)
        ntk_log("ntoskrnl: %s stays loaded: it left %s behind\n", m->name, left);
    return !left;
}

/* Loads a driver and calls its DriverEntry with the registry path regpath
 * (Windows 98 gives WDM drivers their software key). A driver that
 * answers with an error leaves the memory again. */
NTSTATUS io_load_driver(const char *file, const char *regpath, DRIVER_OBJECT **out)
{
    char svc[32];
    ULONG n = 0;
    for (const char *p = file; *p; p++)
        if (*p == '\\' || *p == ':')
            file = p + 1;
    while (file[n] && file[n] != '.' && n < sizeof svc - 1) {
        svc[n] = file[n] >= 'a' && file[n] <= 'z' ? file[n] - 32 : file[n];
        n++;
    }
    svc[n] = 0;
    struct ntk_module *m = ldr->load(file);
    ntk_fs_enter();                     /* reading the file ran DOS, which reloads FS */
    if (!m) {
        ntk_log("ntoskrnl: driver %s not loaded\n", file);
        return STATUS_DRIVER_UNABLE_TO_LOAD;
    }
    if (m->driver) {
        *out = m->driver;
        return STATUS_SUCCESS;
    }
    m->flags |= NTKM_INITED | NTKM_DRIVER;
    init_export_drivers();
    DRIVER_OBJECT *d = new_driver(svc);
    if (!d) {
        ldr->unload(m, may_unload);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    d->DriverStart = (PVOID)m->base;
    d->DriverSize = m->size;
    d->DriverInit = (PDRIVER_INITIALIZE)m->entry;
    d->HardwareDatabase = NULL;
    UNICODE_STRING path;
    ntk_us_make(&path, NULL, regpath, NULL, 0);
    m->driver = d;
    NTSTATUS s = d->DriverInit(d, &path);
    ntk_us_free(&path);
    ntk_log("ntoskrnl: %s DriverEntry: %x\n", m->name, s);
    if (!NT_SUCCESS(s)) {
        m->driver = NULL;
        if (d->DeviceObject) {          /* its devices can still be opened */
            ntk_log("ntoskrnl: %s stays loaded: it left a device behind\n", m->name);
            return s;
        }
        ObfDereferenceObject(d);
        ldr->unload(m, may_unload);
        return s;
    }
    *out = d;
    return STATUS_SUCCESS;
}

PVOID NTAPI IoGetDriverObjectExtension(PDRIVER_OBJECT drv, PVOID id)
{
    for (struct drvext *e = drvexts; e; e = e->next)
        if (e->drv == drv && e->id == id)
            return e->data;
    return NULL;
}

NTSTATUS NTAPI IoAllocateDriverObjectExtension(PDRIVER_OBJECT drv, PVOID id, ULONG size, PVOID *out)
{
    *out = NULL;
    if (IoGetDriverObjectExtension(drv, id))
        return STATUS_OBJECT_NAME_COLLISION;
    struct drvext *e = pool_alloc(sizeof *e + size);
    if (!e)
        return STATUS_INSUFFICIENT_RESOURCES;
    memset(e, 0, sizeof *e + size);
    e->drv = drv;
    e->id = id;
    e->next = drvexts;
    drvexts = e;
    *out = e->data;
    return STATUS_SUCCESS;
}

/* ---------------------------------------------------------- devices */

/* a device keeps its driver object: a work item may still use both */
static void release_device(void *o) { ObfDereferenceObject(((DEVICE_OBJECT *)o)->DriverObject); }

NTSTATUS NTAPI IoCreateDevice(PDRIVER_OBJECT drv, ULONG extsize, PUNICODE_STRING name, DEVICE_TYPE type,
                              ULONG chars, BOOLEAN exclusive, PDEVICE_OBJECT *out)
{
    *out = NULL;
    int named = name && name->Length;
    PVOID same = named ? ob_find(name, OBT_DEVICE) : NULL;
    if (same) {
        ObfDereferenceObject(same);
        return STATUS_OBJECT_NAME_COLLISION;
    }
    ULONG ext = (extsize + 7) & ~7u;
    DEVICE_OBJECT *d = ob_create(OBT_DEVICE, sizeof(DEVICE_OBJECT) + ext + sizeof(struct ntk_devext), release_device);
    if (!d)
        return STATUS_INSUFFICIENT_RESOURCES;
    d->Type = 3;                        /* IO_TYPE_DEVICE */
    d->Size = (USHORT)(sizeof(DEVICE_OBJECT) + extsize);
    d->ReferenceCount = 0;
    d->DriverObject = drv;
    ObfReferenceObject(drv);
    d->DeviceExtension = extsize ? (PVOID)(d + 1) : NULL;
    d->DeviceObjectExtension = (PDEVOBJ_EXTENSION)((char *)(d + 1) + ext);
    d->DeviceObjectExtension->Type = 13;    /* IO_TYPE_DEVICE_OBJECT_EXTENSION */
    d->DeviceObjectExtension->Size = sizeof(struct ntk_devext);
    d->DeviceObjectExtension->DeviceObject = d;
    d->DeviceType = type;
    d->Characteristics = chars;
    d->Flags = DO_DEVICE_INITIALIZING | (exclusive ? DO_EXCLUSIVE : 0);
    if (named)
        d->Flags |= DO_DEVICE_HAS_NAME;
    d->StackSize = 1;
    d->AlignmentRequirement = FILE_BYTE_ALIGNMENT;
    d->SectorSize = (type == FILE_DEVICE_DISK || type == FILE_DEVICE_CD_ROM) ? 512 : 0;
    KeInitializeDeviceQueue(&d->DeviceQueue);
    KeInitializeEvent(&d->DeviceLock, SynchronizationEvent, TRUE);
    if (named)
        ob_set_name(d, name);
    d->NextDevice = drv->DeviceObject;
    drv->DeviceObject = d;
    *out = d;
    if (NTK_TRACE)
        ntk_log("ntoskrnl: device %p (driver %p, extension %u)\n", d, drv, extsize);
    return STATUS_SUCCESS;
}

VOID NTAPI IoDeleteDevice(PDEVICE_OBJECT d)
{
    DRIVER_OBJECT *drv = d->DriverObject;
    for (PDEVICE_OBJECT *p = &drv->DeviceObject; *p; p = &(*p)->NextDevice)
        if (*p == d) {
            *p = d->NextDevice;
            break;
        }
    if (DEVEXT(d)->AttachedTo && DEVEXT(d)->AttachedTo->AttachedDevice == d)
        DEVEXT(d)->AttachedTo->AttachedDevice = NULL;
    if (d->Timer)
        pool_free(d->Timer);
    d->Timer = NULL;
    ObfDereferenceObject(d);
}

/* the device for a name: the longest named device that begins it; *rest
 * is what follows (a file name for the device) */
static DEVICE_OBJECT *device_of(const UNICODE_STRING *name, UNICODE_STRING *rest)
{
    UNICODE_STRING n = *name;
    for (;;) {
        DEVICE_OBJECT *d = ob_find(&n, OBT_DEVICE);
        if (d) {
            rest->Buffer = name->Buffer + n.Length / 2;
            rest->Length = rest->MaximumLength = name->Length - n.Length;
            return d;
        }
        while (n.Length && n.Buffer[n.Length / 2 - 1] != '\\')
            n.Length -= 2;
        if (n.Length <= 2)
            return NULL;
        n.Length -= 2;
    }
}

PDEVICE_OBJECT NTAPI IoGetRelatedDeviceObject(PFILE_OBJECT f) { return IoGetAttachedDevice(f->DeviceObject); }

PDEVICE_OBJECT NTAPI IoGetLowerDeviceObject(PDEVICE_OBJECT d)
{
    DEVICE_OBJECT *l = DEVEXT(d)->AttachedTo;
    if (l)
        ObfReferenceObject(l);
    return l;
}

PDEVICE_OBJECT NTAPI IoGetDeviceAttachmentBaseRef(PDEVICE_OBJECT d)
{
    while (DEVEXT(d)->AttachedTo)
        d = DEVEXT(d)->AttachedTo;
    ObfReferenceObject(d);
    return d;
}

NTSTATUS NTAPI IoAttachDeviceToDeviceStackSafe(PDEVICE_OBJECT src, PDEVICE_OBJECT target, PDEVICE_OBJECT *out)
{
    *out = IoAttachDeviceToDeviceStack(src, target);
    return *out ? STATUS_SUCCESS : STATUS_NO_SUCH_DEVICE;
}

/* ------------------------------------------------- symbolic links */

struct symlink { UNICODE_STRING target; };

static void release_link(void *o) { ntk_us_free(&((struct symlink *)o)->target); }

/* \DosDevices\X and \??\X are the same name: kept as \??\X */
static NTSTATUS link_name(const UNICODE_STRING *in, UNICODE_STRING *out)
{
    static const WCHAR *const pre[] = { L"\\DosDevices\\", L"\\GLOBAL??\\" };
    for (int k = 0; k < 2; k++) {
        ULONG n = wcslen(pre[k]);
        if (in->Length >= n * 2 && !_wcsnicmp(in->Buffer, pre[k], n))
            return ntk_us_make(out, L"\\??\\", NULL, in->Buffer + n, in->Length - n * 2);
    }
    return ntk_us_make(out, NULL, NULL, in->Buffer, in->Length);
}

NTSTATUS NTAPI IoCreateSymbolicLink(PUNICODE_STRING link, PUNICODE_STRING target)
{
    UNICODE_STRING n;
    NTSTATUS s = link_name(link, &n);
    if (s)
        return s;
    struct symlink *l = ob_find(&n, OBT_SYMLINK);
    if (l) {
        ObfDereferenceObject(l);
        ntk_us_free(&n);
        return STATUS_OBJECT_NAME_COLLISION;
    }
    l = ob_create(OBT_SYMLINK, sizeof *l, release_link);
    if (!l || link_name(target, &l->target)) {
        if (l)
            ObfDereferenceObject(l);
        ntk_us_free(&n);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    ob_set_name(l, &n);
    ntk_us_free(&n);
    if (NTK_TRACE)
        ntk_log("ntoskrnl: symbolic link %p\n", l);
    return STATUS_SUCCESS;     /* the reference keeps it until IoDeleteSymbolicLink */
}

NTSTATUS NTAPI IoCreateUnprotectedSymbolicLink(PUNICODE_STRING link, PUNICODE_STRING target)
{
    return IoCreateSymbolicLink(link, target);
}

NTSTATUS NTAPI IoDeleteSymbolicLink(PUNICODE_STRING link)
{
    UNICODE_STRING n;
    NTSTATUS s = link_name(link, &n);
    if (s)
        return s;
    struct symlink *l = ob_find(&n, OBT_SYMLINK);
    ntk_us_free(&n);
    if (!l)
        return STATUS_OBJECT_NAME_NOT_FOUND;
    ObfDereferenceObject(l);
    ObfDereferenceObject(l);
    return STATUS_SUCCESS;
}

/* A name through the links that begin it; the result is pool memory. */
static NTSTATUS resolve(const UNICODE_STRING *in, UNICODE_STRING *out)
{
    NTSTATUS s = link_name(in, out);
    for (int depth = 0; !s && depth < 8; depth++) {
        UNICODE_STRING n = *out;
        struct symlink *l = NULL;
        while (n.Length > 2 && !(l = ob_find(&n, OBT_SYMLINK))) {
            n.Length -= 2;
            while (n.Length && n.Buffer[n.Length / 2 - 1] != '\\')
                n.Length -= 2;
            if (n.Length)
                n.Length -= 2;
        }
        if (!l)
            return STATUS_SUCCESS;
        UNICODE_STRING r;
        s = ntk_us_make(&r, l->target.Buffer, NULL, out->Buffer + n.Length / 2, out->Length - n.Length);
        ObfDereferenceObject(l);
        ntk_us_free(out);
        *out = r;
    }
    if (!s)                             /* a link that leads to itself */
        ntk_us_free(out);
    return s ? s : STATUS_INSUFFICIENT_RESOURCES;
}

/* ------------------------------------------------- device interfaces */

struct iface {
    struct iface *next;
    DEVICE_OBJECT *pdo;
    GUID guid;
    UNICODE_STRING link;                /* \??\PCI#VEN_...#{guid}\ref */
    UNICODE_STRING ref;
    BOOLEAN on;
};
static struct iface *ifaces;

static void guid_a(const GUID *g, char d[39])
{
    ntk_guid_text(d, g);
    _strlwr(d);
}

NTSTATUS NTAPI IoRegisterDeviceInterface(PDEVICE_OBJECT pdo, CONST GUID *guid, PUNICODE_STRING ref, PUNICODE_STRING out)
{
    const struct ntk_dev *nd = DEVEXT(pdo)->pnp;
    if (!nd)
        return STATUS_INVALID_DEVICE_REQUEST;
    for (struct iface *i = ifaces; i; i = i->next)
        if (i->pdo == pdo && !memcmp(&i->guid, guid, sizeof *guid) &&
            (ref ? RtlEqualUnicodeString(ref, &i->ref, TRUE) : !i->ref.Length))
            return RtlDuplicateUnicodeString(1, &i->link, out);
    char a[200], g[39];
    guid_a(guid, g);
    ntk_fmt(a, sizeof a, "%.120s#%s", nd->id, g);
    for (char *p = a; *p; p++)
        if (*p == '\\')
            *p = '#';
    struct iface *i = pool_alloc(sizeof *i);
    if (!i)
        return STATUS_INSUFFICIENT_RESOURCES;
    memset(i, 0, sizeof *i);
    i->pdo = pdo;
    i->guid = *guid;
    if (ref && ref->Length) {
        ntk_fmt(a + strlen(a), 2, "\\");
        ntk_us_make(&i->ref, NULL, NULL, ref->Buffer, ref->Length < 124 ? ref->Length : 124);
    }
    if (ntk_us_make(&i->link, L"\\??\\", a, i->ref.Buffer, i->ref.Length)) {
        ntk_us_free(&i->ref);
        pool_free(i);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    i->next = ifaces;
    ifaces = i;
    ntk_log("ntoskrnl: interface %s for %s\n", g, nd->id);
    return RtlDuplicateUnicodeString(1, &i->link, out);
}

static struct iface *iface_of(const UNICODE_STRING *link)
{
    for (struct iface *i = ifaces; i; i = i->next)
        if (RtlEqualUnicodeString((PUNICODE_STRING)link, &i->link, TRUE))
            return i;
    /* \\?\ from a Win32 program or a name with \??\ */
    if (link->Length > 8)
        for (struct iface *i = ifaces; i; i = i->next) {
            UNICODE_STRING a = *link, b = i->link;
            a.Buffer += 4, a.Length -= 8;
            b.Buffer += 4, b.Length -= 8;
            if (RtlEqualUnicodeString(&a, &b, TRUE))
                return i;
        }
    return NULL;
}

NTSTATUS NTAPI IoSetDeviceInterfaceState(PUNICODE_STRING link, BOOLEAN on)
{
    struct iface *i = iface_of(link);
    if (!i)
        return STATUS_OBJECT_NAME_NOT_FOUND;
    if (i->on == !!on)
        return STATUS_SUCCESS;
    i->on = !!on;
    /* the link's name without the reference string leads to the PDO */
    UNICODE_STRING ln = i->link, pdo_name;
    if (i->ref.Length)
        ln.Length -= i->ref.Length + 2;
    const UNICODE_STRING *pn = ob_name(i->pdo);
    if (!pn)
        return STATUS_INVALID_DEVICE_REQUEST;
    pdo_name = *pn;
    if (on) {
        IoCreateSymbolicLink(&ln, &pdo_name);
        return STATUS_SUCCESS;
    }
    /* the device's other interfaces of the class share the link */
    for (struct iface *o = ifaces; o; o = o->next)
        if (o->on && o->pdo == i->pdo && !memcmp(&o->guid, &i->guid, sizeof i->guid))
            return STATUS_SUCCESS;
    IoDeleteSymbolicLink(&ln);
    return STATUS_SUCCESS;
}

/* GUID_DEVINTERFACE_* names of the enabled interfaces of a class */
static int iface_listed(const struct iface *i, const GUID *guid, PDEVICE_OBJECT pdo, ULONG flags)
{
    return !memcmp(&i->guid, guid, sizeof *guid) && (!pdo || i->pdo == pdo) &&
           (i->on || (flags & DEVICE_INTERFACE_INCLUDE_NONACTIVE));
}

NTSTATUS NTAPI IoGetDeviceInterfaces(CONST GUID *guid, PDEVICE_OBJECT pdo, ULONG flags, PWSTR *out)
{
    ULONG len = 1;
    for (struct iface *i = ifaces; i; i = i->next)
        if (iface_listed(i, guid, pdo, flags))
            len += i->link.Length / 2 + 1;
    WCHAR *w = pool_alloc(len * sizeof(WCHAR)), *p = w;
    if (!w)
        return STATUS_INSUFFICIENT_RESOURCES;
    for (struct iface *i = ifaces; i; i = i->next)
        if (iface_listed(i, guid, pdo, flags)) {
            memcpy(p, i->link.Buffer, i->link.Length);
            p += i->link.Length / 2;
            *p++ = 0;
        }
    *p = 0;
    *out = w;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI IoOpenDeviceInterfaceRegistryKey(PUNICODE_STRING link, ACCESS_MASK a, PHANDLE h)
{
    (void)a;
    struct iface *i = iface_of(link);
    if (!i)
        return STATUS_OBJECT_NAME_NOT_FOUND;
    char k[200], g[39];
    guid_a(&i->guid, g);
    ULONG n = ntk_fmt(k, sizeof k, "System\\CurrentControlSet\\Control\\DeviceClasses\\%s\\", g);
    for (ULONG j = 0; j < i->link.Length / 2 && n < sizeof k - 20; j++)
        k[n++] = i->link.Buffer[j] == '\\' ? '#' : (char)i->link.Buffer[j];
    ntk_fmt(k + n, sizeof k - n, "\\Device Parameters");
    return reg_give(reg_open_hklm(k, 1), h);
}

/* ------------------------------------------------- synchronous calls */

static NTSTATUS NTAPI sync_done(PDEVICE_OBJECT d, PIRP irp, PVOID ctx)
{
    (void)d; (void)irp;
    KeSetEvent(ctx, IO_NO_INCREMENT, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

/* Sends irp (its next stack location set up) to dev and waits for it;
 * the request is ours to complete or free afterwards. */
NTSTATUS io_sync_irp(DEVICE_OBJECT *dev, IRP *irp)
{
    KEVENT e;
    KeInitializeEvent(&e, NotificationEvent, FALSE);
    IoSetCompletionRoutine(irp, sync_done, &e, TRUE, TRUE, TRUE);
    NTSTATUS s = IoCallDriver(dev, irp);
    if (s == STATUS_PENDING)
        KeWaitForSingleObject(&e, Executive, KernelMode, FALSE, NULL);
    return irp->IoStatus.Status;
}

/* a PnP or power request to the top of pdo's stack */
static NTSTATUS pnp_call(DEVICE_OBJECT *pdo, UCHAR major, UCHAR minor, IO_STACK_LOCATION *params, ULONG_PTR *info)
{
    DEVICE_OBJECT *top = IoGetAttachedDevice(pdo);
    IRP *irp = IoAllocateIrp(top->StackSize, FALSE);
    if (!irp)
        return STATUS_INSUFFICIENT_RESOURCES;
    irp->IoStatus.Status = STATUS_NOT_SUPPORTED;
    irp->RequestorMode = KernelMode;
    irp->Tail.Overlay.Thread = (PETHREAD)KeGetCurrentThread();
    IO_STACK_LOCATION *sp = IoGetNextIrpStackLocation(irp);
    if (params)
        sp->Parameters = params->Parameters;
    sp->MajorFunction = major;
    sp->MinorFunction = minor;
    NTSTATUS s = io_sync_irp(top, irp);
    if (info)
        *info = irp->IoStatus.Information;
    IoFreeIrp(irp);
    return s;
}

/* ------------------------------------------------------ the PCI bus */

static DRIVER_OBJECT *pci_driver;

/* a as UTF-16 with its NUL; a list (multi) has commas for the NULs inside
 * it and ends in two */
static ULONG wstr_size(const char *a, int multi) { return (strlen(a) + 1 + multi) * sizeof(WCHAR); }

static WCHAR *wstr_fill(WCHAR *w, const char *a, int multi)
{
    ULONG i = 0;
    for (; a[i]; i++)
        w[i] = (UCHAR)(multi && a[i] == ',' ? 0 : a[i]);
    w[i] = 0;
    if (multi)
        w[i + 1] = 0;
    return w;
}

static WCHAR *pool_wstr(const char *a, int multi)
{
    WCHAR *w = ExAllocatePoolWithTag(PagedPool, wstr_size(a, multi), 'pnpk');
    return w ? wstr_fill(w, a, multi) : NULL;
}

/* PCI\VEN_v&DEV_d&SUBSYS_s&REV_r and the shorter IDs Windows lists after it */
static void hardware_ids(const struct ntk_dev *nd, char *out, ULONG cap, int device_only)
{
    char full[96];
    const char *inst = strchr(nd->id + 4, '\\');         /* the instance follows */
    ntk_fmt(full, sizeof full, "%.*s", inst ? (int)(inst - nd->id) : -1, nd->id);
    ULONG o = ntk_fmt(out, cap, "%s", full);
    if (device_only)        /* PCI\VEN_v&DEV_d&SUBSYS_s&REV_r */
        return;
    /* full, without REV, VEN&DEV&REV, VEN&DEV: separated by commas */
    const char *rev = strstr(full, "&REV"), *sub = strstr(full, "&SUB");
    if (rev)
        o += ntk_fmt(out + o, cap - o, ",%.*s", (int)(rev - full), full);
    if (sub) {
        int n = (int)(sub - full);
        if (rev)
            o += ntk_fmt(out + o, cap - o, ",%.*s%s", n, full, rev);
        ntk_fmt(out + o, cap - o, ",%.*s", n, full);
    }
}

/* reads or writes len bytes of a function's configuration space at off:
 * how many were in it */
ULONG io_pci_config(ULONG bus, ULONG dev, ULONG fn, PVOID buf, ULONG off, ULONG len, int write)
{
    if (off >= 256)
        return 0;
    if (len > 256 - off)
        len = 256 - off;
    UCHAR *b = buf;
    for (ULONG i = 0; i < len; i++) {
        ULONG r = (off + i) & ~3u, sh = ((off + i) & 3) * 8;
        ULONG v = kapi->pci_read(bus, dev, fn, r);
        if (write)
            kapi->pci_write(bus, dev, fn, r, (v & ~(0xFFu << sh)) | (ULONG)b[i] << sh);
        else
            b[i] = (UCHAR)(v >> sh);
    }
    return len;
}

static ULONG pci_bus_data(PVOID ctx, ULONG space, PVOID buf, ULONG off, ULONG len, int write)
{
    const struct ntk_dev *nd = ctx;
    return space == PCI_WHICHSPACE_CONFIG ? io_pci_config(nd->bus, nd->dev, nd->fn, buf, off, len, write) : 0;
}

static ULONG NTAPI bus_get_data(PVOID ctx, ULONG space, PVOID buf, ULONG off, ULONG len)
{
    return pci_bus_data(ctx, space, buf, off, len, 0);
}

static ULONG NTAPI bus_set_data(PVOID ctx, ULONG space, PVOID buf, ULONG off, ULONG len)
{
    return pci_bus_data(ctx, space, buf, off, len, 1);
}

static BOOLEAN NTAPI bus_translate(PVOID ctx, PHYSICAL_ADDRESS a, ULONG len, PULONG space, PPHYSICAL_ADDRESS out)
{
    (void)ctx; (void)len;
    *out = a;           /* ports stay ports, memory stays memory */
    (void)space;
    return TRUE;
}

static VOID NTAPI bus_ref(PVOID ctx) { (void)ctx; }

PDMA_ADAPTER NTAPI IoGetDmaAdapter(PDEVICE_OBJECT pdo, PDEVICE_DESCRIPTION desc, PULONG nregs);

static PDMA_ADAPTER NTAPI bus_dma(PVOID ctx, PDEVICE_DESCRIPTION desc, PULONG nregs)
{
    (void)ctx;
    return IoGetDmaAdapter(NULL, desc, nregs);
}

static NTSTATUS pdo_query_interface(DEVICE_OBJECT *pdo, IO_STACK_LOCATION *sp)
{
    const GUID *g = sp->Parameters.QueryInterface.InterfaceType;
    if (!memcmp(g, &GUID_BUS_INTERFACE_STANDARD, sizeof *g)) {
        if (sp->Parameters.QueryInterface.Size < sizeof(BUS_INTERFACE_STANDARD))
            return STATUS_BUFFER_TOO_SMALL;
        BUS_INTERFACE_STANDARD *b = (BUS_INTERFACE_STANDARD *)sp->Parameters.QueryInterface.Interface;
        b->Size = sizeof *b;
        b->Version = 1;
        b->Context = (PVOID)DEVEXT(pdo)->pnp;
        b->InterfaceReference = bus_ref;
        b->InterfaceDereference = bus_ref;
        b->TranslateBusAddress = bus_translate;
        b->GetDmaAdapter = bus_dma;
        b->SetBusData = bus_set_data;
        b->GetBusData = bus_get_data;
        return STATUS_SUCCESS;
    }
    return STATUS_NOT_SUPPORTED;
}

static void fill_resources(const struct ntk_dev *nd, CM_RESOURCE_LIST *l, int translated)
{
    CM_FULL_RESOURCE_DESCRIPTOR *f = &l->List[0];
    l->Count = 1;
    f->InterfaceType = PCIBus;
    f->BusNumber = nd->bus;
    f->PartialResourceList.Version = 1;
    f->PartialResourceList.Revision = 1;
    ULONG n = 0;
    CM_PARTIAL_RESOURCE_DESCRIPTOR *d = f->PartialResourceList.PartialDescriptors;
    for (ULONG i = 0; i < nd->nio; i++, n++) {
        d[n].Type = CmResourceTypePort;
        d[n].ShareDisposition = CmResourceShareDeviceExclusive;
        d[n].Flags = CM_RESOURCE_PORT_IO | CM_RESOURCE_PORT_16_BIT_DECODE;
        d[n].u.Port.Start.QuadPart = nd->io_base[i];
        d[n].u.Port.Length = nd->io_len[i];
    }
    for (ULONG i = 0; i < nd->nmem; i++, n++) {
        d[n].Type = CmResourceTypeMemory;
        d[n].ShareDisposition = CmResourceShareDeviceExclusive;
        d[n].Flags = CM_RESOURCE_MEMORY_READ_WRITE;
        d[n].u.Memory.Start.QuadPart = nd->mem_base[i];
        d[n].u.Memory.Length = nd->mem_len[i];
    }
    if (nd->irq) {
        d[n].Type = CmResourceTypeInterrupt;
        d[n].ShareDisposition = CmResourceShareShared;
        d[n].Flags = CM_RESOURCE_INTERRUPT_LEVEL_SENSITIVE;
        d[n].u.Interrupt.Level = translated ? 27 - nd->irq : nd->irq;     /* DIRQL as x86 Windows counts */
        d[n].u.Interrupt.Vector = translated ? 0x50 + nd->irq : nd->irq;  /* the kernel's IDT */
        d[n].u.Interrupt.Affinity = 1;
        n++;
    }
    f->PartialResourceList.Count = n;
}

static ULONG resources_size(const struct ntk_dev *nd)
{
    ULONG n = nd->nio + nd->nmem + (nd->irq ? 1 : 0);
    return sizeof(CM_RESOURCE_LIST) + (n ? n - 1 : 0) * sizeof(CM_PARTIAL_RESOURCE_DESCRIPTOR);
}

static NTSTATUS NTAPI pdo_pnp(PDEVICE_OBJECT pdo, PIRP irp)
{
    IO_STACK_LOCATION *sp = IoGetCurrentIrpStackLocation(irp);
    const struct ntk_dev *nd = DEVEXT(pdo)->pnp;
    NTSTATUS s = irp->IoStatus.Status;
    char a[300];
    switch (sp->MinorFunction) {
    case IRP_MN_START_DEVICE: {
        /* the bus driver's part: decode its I/O and memory, and let it master
         * the bus (the BIOS leaves bus mastering off) */
        ULONG c = kapi->pci_read(nd->bus, nd->dev, nd->fn, 4) & 0xFFFF;
        kapi->pci_write(nd->bus, nd->dev, nd->fn, 4, c | 7);
        s = STATUS_SUCCESS;
        break;
    }
    case IRP_MN_QUERY_STOP_DEVICE:
    case IRP_MN_CANCEL_STOP_DEVICE:
    case IRP_MN_STOP_DEVICE:
    case IRP_MN_QUERY_REMOVE_DEVICE:
    case IRP_MN_CANCEL_REMOVE_DEVICE:
    case IRP_MN_REMOVE_DEVICE:
    case IRP_MN_SURPRISE_REMOVAL:
    case IRP_MN_DEVICE_USAGE_NOTIFICATION:
    case IRP_MN_QUERY_PNP_DEVICE_STATE:
        s = STATUS_SUCCESS;
        break;
    case IRP_MN_QUERY_CAPABILITIES: {
        DEVICE_CAPABILITIES *c = sp->Parameters.DeviceCapabilities.Capabilities;
        c->DeviceD1 = c->DeviceD2 = FALSE;
        c->LockSupported = c->EjectSupported = c->Removable = c->DockDevice = FALSE;
        c->UniqueID = FALSE;
        c->SilentInstall = TRUE;
        c->RawDeviceOK = FALSE;
        c->SurpriseRemovalOK = FALSE;
        c->Address = nd->dev << 16 | nd->fn;
        c->UINumber = (ULONG)-1;
        c->DeviceState[PowerSystemWorking] = PowerDeviceD0;
        for (int i = PowerSystemSleeping1; i < PowerSystemMaximum; i++)
            c->DeviceState[i] = PowerDeviceD3;
        c->SystemWake = PowerSystemUnspecified;
        c->DeviceWake = PowerDeviceUnspecified;
        c->D1Latency = c->D2Latency = c->D3Latency = 0;
        s = STATUS_SUCCESS;
        break;
    }
    case IRP_MN_QUERY_ID: {
        WCHAR *w = NULL;
        switch (sp->Parameters.QueryId.IdType) {
        case BusQueryDeviceID:
            hardware_ids(nd, a, sizeof a, 1);
            w = pool_wstr(a, 0);
            break;
        case BusQueryHardwareIDs:
            hardware_ids(nd, a, sizeof a, 0);
            w = pool_wstr(a, 1);
            break;
        case BusQueryCompatibleIDs: {
            ULONG cc = kapi->pci_read(nd->bus, nd->dev, nd->fn, 8) >> 8;
            ntk_fmt(a, sizeof a, "PCI\\CC_%06X,PCI\\CC_%04X", cc, cc >> 8);
            w = pool_wstr(a, 1);
            break;
        }
        case BusQueryInstanceID: {
            const char *last = strrchr(nd->id, '\\');
            w = pool_wstr(last ? last + 1 : nd->id, 0);
            break;
        }
        default:
            break;
        }
        if (w) {
            irp->IoStatus.Information = (ULONG_PTR)w;
            s = STATUS_SUCCESS;
        }
        break;
    }
    case IRP_MN_QUERY_RESOURCES: {
        CM_RESOURCE_LIST *l = ExAllocatePoolWithTag(PagedPool, resources_size(nd), 'pnpk');
        if (l) {
            memset(l, 0, resources_size(nd));
            fill_resources(nd, l, 0);
            irp->IoStatus.Information = (ULONG_PTR)l;
            s = STATUS_SUCCESS;
        }
        break;
    }
    case IRP_MN_QUERY_BUS_INFORMATION: {
        PNP_BUS_INFORMATION *b = ExAllocatePoolWithTag(PagedPool, sizeof *b, 'pnpk');
        if (b) {
            b->BusTypeGuid = GUID_BUS_TYPE_PCI;
            b->LegacyBusType = PCIBus;
            b->BusNumber = nd->bus;
            irp->IoStatus.Information = (ULONG_PTR)b;
            s = STATUS_SUCCESS;
        }
        break;
    }
    case IRP_MN_QUERY_DEVICE_RELATIONS:
        if (sp->Parameters.QueryDeviceRelations.Type == TargetDeviceRelation) {
            DEVICE_RELATIONS *r = ExAllocatePoolWithTag(PagedPool, sizeof *r, 'pnpk');
            if (r) {
                r->Count = 1;
                r->Objects[0] = pdo;
                ObfReferenceObject(pdo);
                irp->IoStatus.Information = (ULONG_PTR)r;
                s = STATUS_SUCCESS;
            }
        }
        break;
    case IRP_MN_QUERY_INTERFACE:
        if (pdo_query_interface(pdo, sp) == STATUS_SUCCESS)
            s = STATUS_SUCCESS;
        break;
    case IRP_MN_READ_CONFIG:
    case IRP_MN_WRITE_CONFIG:
        irp->IoStatus.Information = pci_bus_data((PVOID)nd, sp->Parameters.ReadWriteConfig.WhichSpace,
                                                 sp->Parameters.ReadWriteConfig.Buffer,
                                                 sp->Parameters.ReadWriteConfig.Offset,
                                                 sp->Parameters.ReadWriteConfig.Length,
                                                 sp->MinorFunction == IRP_MN_WRITE_CONFIG);
        s = STATUS_SUCCESS;
        break;
    default:
        break;
    }
    irp->IoStatus.Status = s;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return s;
}

static NTSTATUS NTAPI pdo_power(PDEVICE_OBJECT pdo, PIRP irp)
{
    IO_STACK_LOCATION *sp = IoGetCurrentIrpStackLocation(irp);
    NTSTATUS s = irp->IoStatus.Status;
    if (sp->MinorFunction == IRP_MN_SET_POWER || sp->MinorFunction == IRP_MN_QUERY_POWER) {
        if (sp->MinorFunction == IRP_MN_SET_POWER && sp->Parameters.Power.Type == DevicePowerState)
            DEVEXT(pdo)->power = sp->Parameters.Power.State.DeviceState;
        s = STATUS_SUCCESS;
    }
    PoStartNextPowerIrp(irp);
    irp->IoStatus.Status = s;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return s;
}

static NTSTATUS NTAPI pdo_other(PDEVICE_OBJECT pdo, PIRP irp)
{
    (void)pdo;
    NTSTATUS s = irp->IoStatus.Status;     /* WMI and the rest: as it came */
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return s;
}

#define CLASS_KEYS "System\\CurrentControlSet\\Services\\Class\\"

/* the software key's value (MEDIA\0001\NTMPDriver) */
static const char *sw_value(const struct ntk_dev *nd, const char *name)
{
    char k[128];
    ntk_fmt(k, sizeof k, CLASS_KEYS "%s", nd->swkey);
    void *rk = reg_open_hklm(k, 0);
    const struct k_rval *v = rk ? kapi->reg_value(rk, name) : NULL;
    return v && v->len && (v->type == REG_SZ || v->type == REG_EXPAND_SZ) ? (const char *)v->data : NULL;
}

/* Starts one device: its driver, a PDO, AddDevice, START_DEVICE. */
static int start_device(const struct ntk_dev *nd, int index)
{
    const char *file = sw_value(nd, "NTMPDriver");
    if (!file) {
        ntk_log("ntoskrnl: %s has no NTMPDriver\n", nd->id);
        return 0;
    }
    char drvname[64];
    const char *comma = strchr(file, ',');                          /* the first of a list */
    ULONG n = ntk_fmt(drvname, sizeof drvname, "%.*s", comma ? (int)(comma - file) : -1, file);
    while (n && drvname[n - 1] == ' ')
        drvname[--n] = 0;
    char regpath[160];
    ntk_fmt(regpath, sizeof regpath, "\\Registry\\Machine\\" CLASS_KEYS "%s", nd->swkey);
    DRIVER_OBJECT *drv;
    NTSTATUS s = io_load_driver(drvname, regpath, &drv);
    if (!NT_SUCCESS(s))
        return 0;
    if (!drv->DriverExtension->AddDevice) {
        ntk_log("ntoskrnl: %s has no AddDevice\n", drvname);
        return 0;
    }
    char pn[40];
    ntk_fmt(pn, sizeof pn, "\\Device\\NTPNP_PCI%04X", index);
    UNICODE_STRING name;
    ntk_us_make(&name, NULL, pn, NULL, 0);
    DEVICE_OBJECT *pdo;
    s = IoCreateDevice(pci_driver, 0, &name, FILE_DEVICE_BUS_EXTENDER, FILE_AUTOGENERATED_DEVICE_NAME, FALSE, &pdo);
    ntk_us_free(&name);
    if (!NT_SUCCESS(s))
        return 0;
    DEVEXT(pdo)->pnp = nd;
    pdo->Flags &= ~DO_DEVICE_INITIALIZING;
    pdo->Flags |= DO_BUS_ENUMERATED_DEVICE | DO_POWER_PAGABLE;
    s = drv->DriverExtension->AddDevice(drv, pdo);
    ntk_log("ntoskrnl: %s AddDevice: %x\n", drvname, s);
    if (!NT_SUCCESS(s))
        return 0;
    IO_STACK_LOCATION p;
    DEVICE_CAPABILITIES caps;
    memset(&p, 0, sizeof p);
    memset(&caps, 0, sizeof caps);
    caps.Size = sizeof caps;
    caps.Version = 1;
    caps.Address = caps.UINumber = (ULONG)-1;
    p.Parameters.DeviceCapabilities.Capabilities = &caps;
    pnp_call(pdo, IRP_MJ_PNP, IRP_MN_QUERY_CAPABILITIES, &p, NULL);
    /* the resources, as found and as the processor sees them */
    ULONG sz = resources_size(nd);
    CM_RESOURCE_LIST *raw = pool_alloc(sz), *tr = pool_alloc(sz);
    if (!raw || !tr)
        return 0;
    memset(raw, 0, sz);
    memset(tr, 0, sz);
    fill_resources(nd, raw, 0);
    fill_resources(nd, tr, 1);
    memset(&p, 0, sizeof p);
    p.Parameters.StartDevice.AllocatedResources = raw;
    p.Parameters.StartDevice.AllocatedResourcesTranslated = tr;
    s = pnp_call(pdo, IRP_MJ_PNP, IRP_MN_START_DEVICE, &p, NULL);
    ntk_log("ntoskrnl: %s START_DEVICE: %x\n", nd->id, s);
    if (!NT_SUCCESS(s)) {
        /* as Windows 98 SE: the driver is told to stop, and stays loaded */
        memset(&p, 0, sizeof p);
        pnp_call(pdo, IRP_MJ_PNP, IRP_MN_STOP_DEVICE, &p, NULL);
        return 0;
    }
    ULONG_PTR info = 0;
    memset(&p, 0, sizeof p);
    pnp_call(pdo, IRP_MJ_PNP, IRP_MN_QUERY_PNP_DEVICE_STATE, &p, &info);
    memset(&p, 0, sizeof p);
    p.Parameters.QueryDeviceRelations.Type = BusRelations;
    info = 0;
    if (NT_SUCCESS(pnp_call(pdo, IRP_MJ_PNP, IRP_MN_QUERY_DEVICE_RELATIONS, &p, &info)) && info) {
        DEVICE_RELATIONS *r = (DEVICE_RELATIONS *)info;
        if (r->Count)
            ntk_log("ntoskrnl: %s has %u child device(s), not started\n", nd->id, r->Count);
        for (ULONG i = 0; i < r->Count; i++)
            ObfDereferenceObject(r->Objects[i]);
        ExFreePool(r);
    }
    return 1;
}

int io_start_devices(const struct ntk_devs *devs)
{
    pci_driver = new_driver("PCI");
    if (!pci_driver)
        return 0;
    pci_driver->MajorFunction[IRP_MJ_PNP] = pdo_pnp;
    pci_driver->MajorFunction[IRP_MJ_POWER] = pdo_power;
    pci_driver->MajorFunction[IRP_MJ_SYSTEM_CONTROL] = pdo_other;
    int n = 0;
    for (ULONG i = 0; i < devs->n; i++)
        n += start_device(&devs->dev[i], (int)i);
    return n;
}

/* --------------------------------------------- what the PDO tells */

NTSTATUS NTAPI IoGetDeviceProperty(PDEVICE_OBJECT pdo, DEVICE_REGISTRY_PROPERTY prop, ULONG len, PVOID buf, PULONG ret)
{
    const struct ntk_dev *nd = DEVEXT(pdo)->pnp;
    if (!nd)
        return STATUS_INVALID_DEVICE_REQUEST;
    char a[300];
    const char *str = NULL;
    int multi = 0;
    ULONG num;
    const void *bin = NULL;
    ULONG binlen = 0;
    void *hk = reg_open_hklm("Enum", 0);
    hk = hk ? kapi->reg_open(hk, nd->hwkey, 0) : NULL;
#define HWVAL(n) ({ const struct k_rval *v_ = hk ? kapi->reg_value(hk, n) : NULL; v_ && v_->len ? (const char *)v_->data : NULL; })
    switch (prop) {
    case DevicePropertyDeviceDescription: str = HWVAL("DeviceDesc"); break;
    case DevicePropertyFriendlyName: str = HWVAL("FriendlyName"); if (!str) str = HWVAL("DeviceDesc"); break;
    case DevicePropertyManufacturer: str = HWVAL("Mfg"); break;
    case DevicePropertyClassName: str = HWVAL("Class"); break;
    case DevicePropertyClassGuid: str = HWVAL("ClassGUID"); break;
    case DevicePropertyHardwareID: hardware_ids(nd, a, sizeof a, 0); str = a; multi = 1; break;
    case DevicePropertyCompatibleIDs: str = HWVAL("CompatibleIDs"); multi = 1; break;
    case DevicePropertyDriverKeyName: str = nd->swkey; break;
    case DevicePropertyEnumeratorName: str = "PCI"; break;
    case DevicePropertyLocationInformation:
        ntk_fmt(a, sizeof a, "PCI bus %u, device %u, function %u", nd->bus, nd->dev, nd->fn);
        str = a;
        break;
    case DevicePropertyPhysicalDeviceObjectName: {
        const UNICODE_STRING *u = ob_name(pdo);
        if (u) {
            reg_name_a(u, a, sizeof a);
            str = a;
        }
        break;
    }
    case DevicePropertyBusTypeGuid: bin = &GUID_BUS_TYPE_PCI; binlen = sizeof(GUID); break;
    case DevicePropertyLegacyBusType: num = PCIBus; bin = &num; binlen = 4; break;
    case DevicePropertyBusNumber: num = nd->bus; bin = &num; binlen = 4; break;
    case DevicePropertyAddress: num = nd->dev << 16 | nd->fn; bin = &num; binlen = 4; break;
    case DevicePropertyUINumber: return STATUS_INVALID_DEVICE_REQUEST;
    default:
        if (NTK_TRACE)
            ntk_log("ntoskrnl: IoGetDeviceProperty %u\n", prop);
        return STATUS_INVALID_PARAMETER_2;
    }
#undef HWVAL
    if (!str && !bin)
        return STATUS_OBJECT_NAME_NOT_FOUND;
    if (str)
        binlen = wstr_size(str, multi);
    *ret = binlen;
    if (len < binlen)
        return STATUS_BUFFER_TOO_SMALL;
    if (str)
        wstr_fill(buf, str, multi);
    else
        memcpy(buf, bin, binlen);
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI IoOpenDeviceRegistryKey(PDEVICE_OBJECT pdo, ULONG which, ACCESS_MASK a, PHANDLE h)
{
    (void)a;
    const struct ntk_dev *nd = DEVEXT(pdo)->pnp;
    if (!nd)
        return STATUS_INVALID_DEVICE_REQUEST;
    char k[200];
    if (which & PLUGPLAY_REGKEY_DRIVER)
        ntk_fmt(k, sizeof k, CLASS_KEYS "%s", nd->swkey);
    else
        ntk_fmt(k, sizeof k, "Enum\\%s\\Device Parameters", nd->hwkey);
    return reg_give(reg_open_hklm(k, 1), h);
}

VOID NTAPI IoInvalidateDeviceRelations(PDEVICE_OBJECT d, DEVICE_RELATION_TYPE t) { (void)d; (void)t; }
VOID NTAPI IoInvalidateDeviceState(PDEVICE_OBJECT d) { (void)d; }
VOID NTAPI IoRequestDeviceEject(PDEVICE_OBJECT d) { (void)d; }
NTSTATUS NTAPI IoReportTargetDeviceChange(PDEVICE_OBJECT d, PVOID n) { (void)d; (void)n; return STATUS_SUCCESS; }
NTSTATUS NTAPI IoReportTargetDeviceChangeAsynchronous(PDEVICE_OBJECT d, PVOID n, PDEVICE_CHANGE_COMPLETE_CALLBACK cb, PVOID ctx)
{
    (void)d; (void)n; (void)cb; (void)ctx;
    return STATUS_SUCCESS;
}

/* notifications: devices come only at boot, so none is ever sent; the
 * entry is kept for the unregistration */
NTSTATUS NTAPI IoRegisterPlugPlayNotification(IO_NOTIFICATION_EVENT_CATEGORY cat, ULONG flags, PVOID data,
                                              PDRIVER_OBJECT drv, PDRIVER_NOTIFICATION_CALLBACK_ROUTINE cb,
                                              PVOID ctx, PVOID *entry)
{
    (void)cat; (void)flags; (void)data; (void)drv; (void)cb; (void)ctx;
    *entry = pool_alloc(4);
    return *entry ? STATUS_SUCCESS : STATUS_INSUFFICIENT_RESOURCES;
}

NTSTATUS NTAPI IoUnregisterPlugPlayNotification(PVOID entry) { pool_free(entry); return STATUS_SUCCESS; }

NTSTATUS NTAPI IoRegisterShutdownNotification(PDEVICE_OBJECT d) { (void)d; return STATUS_SUCCESS; }
NTSTATUS NTAPI IoRegisterLastChanceShutdownNotification(PDEVICE_OBJECT d) { (void)d; return STATUS_SUCCESS; }
VOID NTAPI IoUnregisterShutdownNotification(PDEVICE_OBJECT d) { (void)d; }
NTSTATUS NTAPI IoWMIRegistrationControl(PDEVICE_OBJECT d, ULONG a) { (void)d; (void)a; return STATUS_SUCCESS; }

BOOLEAN NTAPI IoIsWdmVersionAvailable(UCHAR major, UCHAR minor)
{
    return major < 1 || (major == 1 && minor <= 0x10);      /* Windows 98 SE: WDM 1.10 */
}

/* ------------------------------------------------------------- power */

VOID NTAPI PoStartNextPowerIrp(PIRP irp) { (void)irp; }
NTSTATUS NTAPI PoCallDriver(PDEVICE_OBJECT d, PIRP irp) { return IoCallDriver(d, irp); }

POWER_STATE NTAPI PoSetPowerState(PDEVICE_OBJECT d, POWER_STATE_TYPE t, POWER_STATE st)
{
    POWER_STATE old;
    old.DeviceState = (DEVICE_POWER_STATE)DEVEXT(d)->power;
    if (t == DevicePowerState)
        DEVEXT(d)->power = st.DeviceState;
    return old;
}

struct preq { PREQUEST_POWER_COMPLETE fn; PVOID ctx; UCHAR minor; POWER_STATE st; };

static NTSTATUS NTAPI power_done(PDEVICE_OBJECT d, PIRP irp, PVOID ctx)
{
    (void)d;
    struct preq *r = ctx;
    if (r->fn)
        r->fn(IoGetCurrentIrpStackLocation(irp)->DeviceObject, r->minor, r->st, r->ctx, &irp->IoStatus);
    pool_free(r);
    IoFreeIrp(irp);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

NTSTATUS NTAPI PoRequestPowerIrp(PDEVICE_OBJECT pdo, UCHAR minor, POWER_STATE st, PREQUEST_POWER_COMPLETE fn,
                                 PVOID ctx, PIRP *out)
{
    if (minor != IRP_MN_SET_POWER && minor != IRP_MN_QUERY_POWER && minor != IRP_MN_WAIT_WAKE)
        return STATUS_INVALID_PARAMETER_2;
    if (minor == IRP_MN_WAIT_WAKE)
        return STATUS_NOT_SUPPORTED;
    DEVICE_OBJECT *top = IoGetAttachedDevice(pdo);
    IRP *irp = IoAllocateIrp(top->StackSize + 1, FALSE);
    struct preq *r = pool_alloc(sizeof *r);
    if (!irp || !r) {
        if (irp) IoFreeIrp(irp);
        pool_free(r);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    r->fn = fn;
    r->ctx = ctx;
    r->minor = minor;
    r->st = st;
    /* the first location is the caller's: it carries the PDO for the callback */
    IoSetNextIrpStackLocation(irp);
    IoGetCurrentIrpStackLocation(irp)->DeviceObject = pdo;
    irp->IoStatus.Status = STATUS_NOT_SUPPORTED;
    IO_STACK_LOCATION *sp = IoGetNextIrpStackLocation(irp);
    sp->MajorFunction = IRP_MJ_POWER;
    sp->MinorFunction = minor;
    sp->Parameters.Power.Type = DevicePowerState;
    sp->Parameters.Power.State = st;
    IoSetCompletionRoutine(irp, power_done, r, TRUE, TRUE, TRUE);
    if (out)
        *out = irp;
    PoCallDriver(top, irp);
    return STATUS_PENDING;
}

PULONG NTAPI PoRegisterDeviceForIdleDetection(PDEVICE_OBJECT d, ULONG c, ULONG p, DEVICE_POWER_STATE st)
{
    (void)d; (void)c; (void)p; (void)st;
    static ULONG counter;
    return &counter;
}

VOID NTAPI PoSetSystemState(EXECUTION_STATE f) { (void)f; }
PVOID NTAPI PoRegisterSystemState(PVOID h, EXECUTION_STATE f) { (void)f; return h ? h : (PVOID)1; }
VOID NTAPI PoUnregisterSystemState(PVOID h) { (void)h; }

/* ------------------------------------------------- work items */

struct _IO_WORKITEM { DEVICE_OBJECT *dev; PIO_WORKITEM_ROUTINE fn; PVOID ctx; };

PIO_WORKITEM NTAPI IoAllocateWorkItem(PDEVICE_OBJECT d)
{
    struct _IO_WORKITEM *w = pool_alloc(sizeof *w);
    if (w) {
        memset(w, 0, sizeof *w);
        w->dev = d;
    }
    return w;
}

VOID NTAPI IoFreeWorkItem(PIO_WORKITEM w) { pool_free(w); }

static void run_work_item(PVOID p)
{
    struct _IO_WORKITEM *w = p;
    DEVICE_OBJECT *dev = w->dev;
    w->fn(dev, w->ctx);             /* it may free w */
    ObfDereferenceObject(dev);
}

VOID NTAPI IoQueueWorkItem(PIO_WORKITEM w, PIO_WORKITEM_ROUTINE fn, WORK_QUEUE_TYPE q, PVOID ctx)
{
    (void)q;
    w->fn = fn;
    w->ctx = ctx;
    ObfReferenceObject(w->dev);     /* the device stays while the item waits */
    ke_queue_work(run_work_item, w, fn);
}

/* -------------------------------------------- device timer (1 s) */

struct iotimer { KTIMER t; KDPC dpc; PIO_TIMER_ROUTINE fn; PVOID ctx; DEVICE_OBJECT *dev; };

static VOID NTAPI iotimer_dpc(PKDPC dpc, PVOID ctx, PVOID a, PVOID b)
{
    (void)dpc; (void)a; (void)b;
    struct iotimer *t = ctx;
    t->fn(t->dev, t->ctx);
}

NTSTATUS NTAPI IoInitializeTimer(PDEVICE_OBJECT d, PIO_TIMER_ROUTINE fn, PVOID ctx)
{
    struct iotimer *t = d->Timer ? (struct iotimer *)d->Timer : pool_alloc(sizeof *t);
    if (!t)
        return STATUS_INSUFFICIENT_RESOURCES;
    memset(t, 0, sizeof *t);
    KeInitializeTimer(&t->t);
    KeInitializeDpc(&t->dpc, iotimer_dpc, t);
    t->fn = fn;
    t->ctx = ctx;
    t->dev = d;
    d->Timer = (PIO_TIMER)t;
    return STATUS_SUCCESS;
}

VOID NTAPI IoStartTimer(PDEVICE_OBJECT d)
{
    struct iotimer *t = (struct iotimer *)d->Timer;
    LARGE_INTEGER due;
    due.QuadPart = -10000000;
    if (t)
        KeSetTimerEx(&t->t, due, 1000, &t->dpc);
}

VOID NTAPI IoStopTimer(PDEVICE_OBJECT d)
{
    struct iotimer *t = (struct iotimer *)d->Timer;
    if (t)
        KeCancelTimer(&t->t);
}

/* --------------------------------- device queues, StartIo packets */

VOID NTAPI KeInitializeDeviceQueue(PKDEVICE_QUEUE q)
{
    q->Type = 20;                       /* DeviceQueueObject */
    q->Size = sizeof *q;
    InitializeListHead(&q->DeviceListHead);
    KeInitializeSpinLock(&q->Lock);
    q->Busy = FALSE;
}

/* the first entry with a key of at least key, or the end of the list */
static LIST_ENTRY *queue_find(PKDEVICE_QUEUE q, ULONGLONG key)
{
    LIST_ENTRY *p = q->DeviceListHead.Flink;
    while (p != &q->DeviceListHead && CONTAINING_RECORD(p, KDEVICE_QUEUE_ENTRY, DeviceListEntry)->SortKey < key)
        p = p->Flink;
    return p;
}

/* e before p if the device is busy; else e is the caller's to start */
static BOOLEAN queue_put(PKDEVICE_QUEUE q, PKDEVICE_QUEUE_ENTRY e, LIST_ENTRY *p)
{
    KIRQL old = KfRaiseIrql(DISPATCH_LEVEL);
    BOOLEAN busy = q->Busy;
    if (busy)
        InsertTailList(p, &e->DeviceListEntry);
    q->Busy = TRUE;
    e->Inserted = busy;
    KfLowerIrql(old);
    return busy;
}

/* p, or the first one if p is the end; an empty queue is no longer busy */
static PKDEVICE_QUEUE_ENTRY queue_take(PKDEVICE_QUEUE q, LIST_ENTRY *p)
{
    KIRQL old = KfRaiseIrql(DISPATCH_LEVEL);
    PKDEVICE_QUEUE_ENTRY e = NULL;
    if (IsListEmpty(&q->DeviceListHead)) {
        q->Busy = FALSE;
    } else {
        if (p == &q->DeviceListHead)
            p = p->Flink;
        RemoveEntryList(p);
        e = CONTAINING_RECORD(p, KDEVICE_QUEUE_ENTRY, DeviceListEntry);
        e->Inserted = FALSE;
    }
    KfLowerIrql(old);
    return e;
}

BOOLEAN NTAPI KeInsertDeviceQueue(PKDEVICE_QUEUE q, PKDEVICE_QUEUE_ENTRY e) { return queue_put(q, e, &q->DeviceListHead); }

BOOLEAN NTAPI KeInsertByKeyDeviceQueue(PKDEVICE_QUEUE q, PKDEVICE_QUEUE_ENTRY e, ULONG key)
{
    e->SortKey = key;
    return queue_put(q, e, queue_find(q, (ULONGLONG)key + 1));      /* behind the same key */
}

PKDEVICE_QUEUE_ENTRY NTAPI KeRemoveDeviceQueue(PKDEVICE_QUEUE q) { return queue_take(q, &q->DeviceListHead); }
PKDEVICE_QUEUE_ENTRY NTAPI KeRemoveByKeyDeviceQueue(PKDEVICE_QUEUE q, ULONG key) { return queue_take(q, queue_find(q, key)); }

BOOLEAN NTAPI KeRemoveEntryDeviceQueue(PKDEVICE_QUEUE q, PKDEVICE_QUEUE_ENTRY e)
{
    KIRQL old = KfRaiseIrql(DISPATCH_LEVEL);
    BOOLEAN was = e->Inserted;
    if (was) {
        RemoveEntryList(&e->DeviceListEntry);
        e->Inserted = FALSE;
    }
    KfLowerIrql(old);
    (void)q;
    return was;
}

VOID NTAPI IoStartPacket(PDEVICE_OBJECT d, PIRP irp, PULONG key, PDRIVER_CANCEL cancel)
{
    KIRQL old = KfRaiseIrql(DISPATCH_LEVEL);
    if (cancel) {
        KIRQL c;
        IoAcquireCancelSpinLock(&c);
        IoSetCancelRoutine(irp, cancel);
        IoReleaseCancelSpinLock(c);
    }
    BOOLEAN busy = key ? KeInsertByKeyDeviceQueue(&d->DeviceQueue, &irp->Tail.Overlay.DeviceQueueEntry, *key)
                       : KeInsertDeviceQueue(&d->DeviceQueue, &irp->Tail.Overlay.DeviceQueueEntry);
    if (!busy) {
        d->CurrentIrp = irp;
        d->DriverObject->DriverStartIo(d, irp);
    }
    KfLowerIrql(old);
}

static void start_next(PDEVICE_OBJECT d, PKDEVICE_QUEUE_ENTRY e)
{
    d->CurrentIrp = NULL;
    if (e) {
        IRP *irp = CONTAINING_RECORD(e, IRP, Tail.Overlay.DeviceQueueEntry);
        d->CurrentIrp = irp;
        d->DriverObject->DriverStartIo(d, irp);
    }
}

VOID NTAPI IoStartNextPacket(PDEVICE_OBJECT d, BOOLEAN cancelable)
{
    start_next(d, KeRemoveDeviceQueue(&d->DeviceQueue));
}

VOID NTAPI IoStartNextPacketByKey(PDEVICE_OBJECT d, BOOLEAN cancelable, ULONG key)
{
    start_next(d, KeRemoveByKeyDeviceQueue(&d->DeviceQueue, key));
}

/* the cancel spin lock: one processor, so the IRQL is the lock */
VOID NTAPI IoAcquireCancelSpinLock(PKIRQL old) { *old = KfRaiseIrql(DISPATCH_LEVEL); }
VOID NTAPI IoReleaseCancelSpinLock(KIRQL old) { KfLowerIrql(old); }

/* --------------------------------------------------- error log */

PVOID NTAPI IoAllocateErrorLogEntry(PVOID obj, UCHAR size)
{
    (void)obj;
    PVOID p = pool_alloc(size);
    if (p)
        memset(p, 0, size);
    return p;
}

VOID NTAPI IoWriteErrorLogEntry(PVOID e)
{
    IO_ERROR_LOG_PACKET *p = e;
    ntk_log("ntoskrnl: error log: code %x, status %x\n", p->ErrorCode, p->FinalStatus);
    pool_free(e);
}

VOID NTAPI IoFreeErrorLogEntry(PVOID e) { pool_free(e); }

/* --------------------------------------------------------- files */

static void release_file(void *o)
{
    FILE_OBJECT *f = o;
    ntk_us_free(&f->FileName);
    if (f->DeviceObject)
        ObfDereferenceObject(f->DeviceObject);
    if (f->RelatedFileObject)
        ObfDereferenceObject(f->RelatedFileObject);
}

/* an IRP for the top of dev's stack: the request major of the file f */
static IRP *file_irp(FILE_OBJECT *f, UCHAR major, KPROCESSOR_MODE mode, DEVICE_OBJECT **top)
{
    *top = IoGetRelatedDeviceObject(f);
    IRP *irp = IoAllocateIrp((*top)->StackSize, FALSE);
    if (!irp)
        return NULL;
    irp->RequestorMode = mode;
    irp->Tail.Overlay.OriginalFileObject = f;
    irp->Tail.Overlay.Thread = (PETHREAD)KeGetCurrentThread();
    IO_STACK_LOCATION *sp = IoGetNextIrpStackLocation(irp);
    sp->MajorFunction = major;
    sp->FileObject = f;
    return irp;
}

/* opens dev (the named device; requests go to the top of its stack), or,
 * with a related file, a name relative to it on its device (how kernel
 * streaming creates pins on a filter: the name holds binary data) */
static NTSTATUS open_file(DEVICE_OBJECT *dev, const UNICODE_STRING *rest, KPROCESSOR_MODE mode, FILE_OBJECT *related,
                          FILE_OBJECT **out)
{
    FILE_OBJECT *f = ob_create(OBT_FILE, sizeof *f, release_file);
    if (!f)
        return STATUS_INSUFFICIENT_RESOURCES;
    f->Type = 5;                        /* IO_TYPE_FILE */
    f->Size = sizeof *f;
    if (related) {
        dev = related->DeviceObject;
        f->RelatedFileObject = related;
        ObfReferenceObject(related);
    }
    f->DeviceObject = dev;
    ObfReferenceObject(dev);
    KeInitializeEvent(&f->Lock, SynchronizationEvent, FALSE);
    KeInitializeEvent(&f->Event, NotificationEvent, FALSE);
    if (rest && rest->Length)
        ntk_us_make(&f->FileName, NULL, NULL, rest->Buffer, rest->Length);
    DEVICE_OBJECT *top;
    IRP *irp = file_irp(f, IRP_MJ_CREATE, mode, &top);
    if (!irp) {
        ObfDereferenceObject(f);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    IO_SECURITY_CONTEXT sc;
    memset(&sc, 0, sizeof sc);
    sc.DesiredAccess = FILE_GENERIC_READ | FILE_GENERIC_WRITE;
    irp->Flags = IRP_CREATE_OPERATION | IRP_SYNCHRONOUS_API;
    IO_STACK_LOCATION *sp = IoGetNextIrpStackLocation(irp);
    sp->Parameters.Create.SecurityContext = &sc;
    sp->Parameters.Create.Options = FILE_OPEN << 24;
    sp->Parameters.Create.ShareAccess = FILE_SHARE_READ | FILE_SHARE_WRITE;
    NTSTATUS s = io_sync_irp(top, irp);
    IoFreeIrp(irp);
    if (!NT_SUCCESS(s)) {
        ObfDereferenceObject(f);        /* release_file lets go of the device and the related file */
        return s;
    }
    *out = f;
    return STATUS_SUCCESS;
}

/* CLEANUP and CLOSE: the program let go of the file */
static void close_file(FILE_OBJECT *f)
{
    static const UCHAR majors[2] = { IRP_MJ_CLEANUP, IRP_MJ_CLOSE };
    for (int k = 0; k < 2; k++) {
        DEVICE_OBJECT *top;
        IRP *irp = file_irp(f, majors[k], KernelMode, &top);
        if (!irp)
            break;
        irp->Flags = k ? IRP_CLOSE_OPERATION | IRP_SYNCHRONOUS_API : IRP_SYNCHRONOUS_API;
        io_sync_irp(top, irp);
        IoFreeIrp(irp);
    }
}

/* opens what a name says: a device, or a file name for one */
static NTSTATUS open_name(const UNICODE_STRING *name, KPROCESSOR_MODE mode, FILE_OBJECT **out)
{
    UNICODE_STRING n, rest;
    NTSTATUS s = resolve(name, &n);
    if (s)
        return s;
    DEVICE_OBJECT *d = device_of(&n, &rest);
    s = d ? open_file(d, &rest, mode, NULL, out) : STATUS_OBJECT_NAME_NOT_FOUND;
    ntk_us_free(&n);
    if (d)
        ObfDereferenceObject(d);
    return s;
}

/* the handle of a file just opened (st, from open_file), which then owns it */
static NTSTATUS file_handle(NTSTATUS st, FILE_OBJECT *f, HANDLE *h)
{
    if (!NT_SUCCESS(st))
        return st;
    *h = ob_handle(f, OBT_FILE);
    if (!*h)
        close_file(f);
    ObfDereferenceObject(f);
    return *h ? STATUS_SUCCESS : STATUS_INSUFFICIENT_RESOURCES;
}

NTSTATUS NTAPI IoGetDeviceObjectPointer(PUNICODE_STRING name, ACCESS_MASK a, PFILE_OBJECT *fo, PDEVICE_OBJECT *dev)
{
    (void)a;
    FILE_OBJECT *f;
    NTSTATUS s = open_name(name, KernelMode, &f);
    if (!NT_SUCCESS(s))
        return s;
    *fo = f;
    *dev = IoGetRelatedDeviceObject(f);
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI IoAttachDevice(PDEVICE_OBJECT src, PUNICODE_STRING target, PDEVICE_OBJECT *out)
{
    FILE_OBJECT *f;
    DEVICE_OBJECT *d;
    NTSTATUS s = IoGetDeviceObjectPointer(target, 0, &f, &d);
    if (!NT_SUCCESS(s))
        return s;
    *out = IoAttachDeviceToDeviceStack(src, d);
    ObfDereferenceObject(f);
    return *out ? STATUS_SUCCESS : STATUS_NO_SUCH_DEVICE;
}

/* a name, or a name relative to an open file (RootDirectory) */
NTSTATUS NTAPI IoCreateFile(PHANDLE h, ACCESS_MASK a, POBJECT_ATTRIBUTES oa, PIO_STATUS_BLOCK iosb, PLARGE_INTEGER size,
                            ULONG attrs, ULONG share, ULONG disp, ULONG opts, PVOID ea, ULONG ealen,
                            CREATE_FILE_TYPE type, PVOID extra, ULONG flags)
{
    (void)a; (void)size; (void)attrs; (void)share; (void)disp; (void)opts; (void)ea; (void)ealen; (void)type;
    (void)extra; (void)flags;
    FILE_OBJECT *f = NULL, *related = NULL;
    NTSTATUS s;
    if (oa->RootDirectory) {
        related = ob_from_handle(oa->RootDirectory, OBT_FILE);
        if (!related)
            return STATUS_INVALID_HANDLE;
        s = open_file(NULL, oa->ObjectName, KernelMode, related, &f);
        ObfDereferenceObject(related);
    } else {
        s = open_name(oa->ObjectName, KernelMode, &f);
    }
    if (iosb) {
        iosb->Status = s;
        iosb->Information = NT_SUCCESS(s) ? FILE_OPENED : 0;
    }
    return file_handle(s, f, h);
}

/* sends the request one level down and waits; the caller completes it */
BOOLEAN NTAPI IoForwardIrpSynchronously(PDEVICE_OBJECT dev, PIRP irp)
{
    if (irp->CurrentLocation <= 1)
        return FALSE;
    IoCopyCurrentIrpStackLocationToNext(irp);
    io_sync_irp(dev, irp);
    return TRUE;
}

PGENERIC_MAPPING NTAPI IoGetFileObjectGenericMapping(VOID)
{
    static GENERIC_MAPPING m = { FILE_GENERIC_READ, FILE_GENERIC_WRITE, FILE_GENERIC_EXECUTE, FILE_ALL_ACCESS };
    return &m;
}

/* ----------------------------------- Win32 calls (vendor API 430h) */

#define E_OK 0
#define E_FILE_NOT_FOUND 2
#define E_ACCESS_DENIED 5
#define E_INVALID_HANDLE 6
#define E_NOT_ENOUGH_MEMORY 8
#define E_PARAM 87
#define E_INSUFFICIENT_BUFFER 122
#define E_MORE_DATA 234
#define E_NOT_SUPPORTED 50
#define E_GEN_FAILURE 31
#define E_IO_PENDING 997

static ULONG win32_error(NTSTATUS s)
{
    switch (s) {
    case STATUS_SUCCESS: return E_OK;
    case STATUS_PENDING: return E_IO_PENDING;
    case STATUS_NO_MORE_ENTRIES: return 259;    /* ERROR_NO_MORE_ITEMS */
    case STATUS_BUFFER_OVERFLOW: return E_MORE_DATA;
    case STATUS_BUFFER_TOO_SMALL: return E_INSUFFICIENT_BUFFER;
    case STATUS_INVALID_PARAMETER: return E_PARAM;
    case STATUS_INSUFFICIENT_RESOURCES: case STATUS_NO_MEMORY: return E_NOT_ENOUGH_MEMORY;
    case STATUS_OBJECT_NAME_NOT_FOUND: case STATUS_NO_SUCH_DEVICE: return E_FILE_NOT_FOUND;
    case STATUS_ACCESS_DENIED: return E_ACCESS_DENIED;
    case STATUS_NOT_SUPPORTED: case STATUS_INVALID_DEVICE_REQUEST: return 1;   /* ERROR_INVALID_FUNCTION */
    case STATUS_NOT_IMPLEMENTED: return 1;
    case STATUS_INVALID_HANDLE: return E_INVALID_HANDLE;
    case STATUS_DEVICE_NOT_READY: return 21;
    case STATUS_IO_TIMEOUT: return 1460;
    case STATUS_CANCELLED: return 995;
    default: return NT_SUCCESS(s) ? E_OK : E_GEN_FAILURE;
    }
}

static NTSTATUS vc_open(struct ntk_vcall *c)
{
    char a[256];
    ULONG n = ntk_fmt(a, sizeof a, "\\??\\");
    const char *p = (const char *)c->esi;
    while (*p && n < sizeof a - 1 && kapi->user_ok((uint32_t)p, 1))
        a[n++] = *p++;
    a[n] = 0;
    UNICODE_STRING name;
    if (ntk_us_make(&name, NULL, a, NULL, 0))
        return STATUS_INSUFFICIENT_RESOURCES;
    FILE_OBJECT *f;
    NTSTATUS s = open_name(&name, UserMode, &f);
    ntk_us_free(&name);
    s = file_handle(s, f, (HANDLE *)&c->ebx);
    if (NTK_TRACE && !s)
        ntk_log("ntoskrnl: %s opened: file %p\n", a, f);
    return s;
}

/* a read, write or device control from a program (or, KernelMode, from a
 * VxD through NTKERN's services): waits for it */
static NTSTATUS vc_request(FILE_OBJECT *f, UCHAR major, ULONG code, PVOID in, ULONG nin, PVOID out, ULONG nout,
                           ULONG_PTR *info, KPROCESSOR_MODE mode)
{
    DEVICE_OBJECT *top;
    IRP *irp = file_irp(f, major, mode, &top);
    if (!irp)
        return STATUS_INSUFFICIENT_RESOURCES;
    IO_STATUS_BLOCK iosb = { { STATUS_PENDING }, 0 };
    KEVENT done;
    KeInitializeEvent(&done, NotificationEvent, FALSE);
    irp->UserIosb = &iosb;
    irp->UserEvent = &done;
    irp->UserBuffer = out;
    irp->Flags = IRP_SYNCHRONOUS_API;
    IO_STACK_LOCATION *sp = IoGetNextIrpStackLocation(irp);
    int rw = major == IRP_MJ_READ || major == IRP_MJ_WRITE;
    ULONG method;
    if (!rw) {
        sp->Parameters.DeviceIoControl.IoControlCode = code;
        sp->Parameters.DeviceIoControl.InputBufferLength = nin;
        sp->Parameters.DeviceIoControl.OutputBufferLength = nout;
        method = code & 3;
    } else {
        sp->Parameters.Read.Length = nout;
        sp->Parameters.Read.ByteOffset = f->CurrentByteOffset;
        method = (top->Flags & DO_BUFFERED_IO) ? METHOD_BUFFERED : (top->Flags & DO_DIRECT_IO) ? METHOD_OUT_DIRECT
                                                                                                : METHOD_NEITHER;
        irp->Flags |= major == IRP_MJ_WRITE ? IRP_WRITE_OPERATION : IRP_READ_OPERATION;
    }
    /* the system buffer: both ways for METHOD_BUFFERED, the input of a
     * direct device control */
    ULONG nsys = method == METHOD_BUFFERED ? (nin > nout ? nin : nout) : method == METHOD_NEITHER || rw ? 0 : nin;
    if (nsys) {
        PVOID sys = ExAllocatePoolWithTag(NonPagedPool, nsys, 'fubI');
        if (!sys) {
            IoFreeIrp(irp);
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        if (nin)
            memcpy(sys, in, nin);
        irp->AssociatedIrp.SystemBuffer = sys;
        irp->Flags |= IRP_BUFFERED_IO | IRP_DEALLOCATE_BUFFER;
        if (method == METHOD_BUFFERED && nout && major != IRP_MJ_WRITE)
            irp->Flags |= IRP_INPUT_OPERATION;
    }
    if (method == METHOD_NEITHER) {
        sp->Parameters.DeviceIoControl.Type3InputBuffer = in;
    } else if (method != METHOD_BUFFERED && nout) {
        MDL *mdl = IoAllocateMdl(out, nout, FALSE, FALSE, irp);
        if (!mdl) {
            pool_free(irp->AssociatedIrp.SystemBuffer);
            IoFreeIrp(irp);
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        MmProbeAndLockPages(mdl, mode, method == METHOD_IN_DIRECT ? IoReadAccess : IoWriteAccess);
    }
    NTSTATUS s = IoCallDriver(top, irp);
    if (s == STATUS_PENDING)
        KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, NULL);
    if (iosb.Status != STATUS_PENDING)
        s = iosb.Status;
    *info = iosb.Information;
    if (*info > nout && major != IRP_MJ_WRITE)
        *info = nout;
    if (rw && NT_SUCCESS(s))
        f->CurrentByteOffset.QuadPart += *info;
    return s;
}

/* 435h: a file relative to an open one (kernel streaming's pins: the
 * name is binary, a GUID string and the connection's structures) */
static NTSTATUS vc_open_related(FILE_OBJECT *parent, struct ntk_vcall *c)
{
    if (c->ecx > 0x1000 || !kapi->user_ok(c->esi, c->ecx))
        return STATUS_INVALID_PARAMETER;
    UNICODE_STRING name;
    if (ntk_us_make(&name, NULL, NULL, (const WCHAR *)c->esi, c->ecx))
        return STATUS_INSUFFICIENT_RESOURCES;
    FILE_OBJECT *f;
    NTSTATUS s = open_file(NULL, &name, UserMode, parent, &f);
    ntk_us_free(&name);
    return file_handle(s, f, (HANDLE *)&c->ebx);
}

/* 436h and 437h: kernel streaming's IOCTL_KS_WRITE_STREAM and
 * IOCTL_KS_READ_STREAM complete later, when the device has played or
 * recorded the data, and a program's memory is only there while it calls
 * us. So such a request gets a copy of its stream headers and data in
 * pool, runs as a kernel-mode request, and the program asks for the
 * result (437h), which copies what was recorded back. Our design, for the
 * Windows semantics of overlapped DeviceIoControl. */
#define IOCTL_KS_WRITE_STREAM_ 0x2F8013u
#define IOCTL_KS_READ_STREAM_ 0x2F4017u
struct ks_header {                      /* KSSTREAM_HEADER */
    ULONG Size, TypeSpecificFlags;
    LONGLONG Time;
    ULONG Numerator, Denominator;
    LONGLONG Duration;
    ULONG FrameExtent, DataUsed;
    ULONG Data;
    ULONG OptionsFlags;
};
struct async {
    struct async *next;
    FILE_OBJECT *f;
    ULONG id, read;
    IO_STATUS_BLOCK iosb;
    KEVENT done;
    ULONG user_hdrs, nbytes;            /* the program's headers (linear) */
    UCHAR *copy;                        /* headers, then each one's data */
    ULONG event;                        /* the OVERLAPPED's event, a ring-0 handle (0: none) */
};
static struct async *asyncs;
static ULONG async_ids;

static void async_free(struct async *a)
{
    for (struct async **p = &asyncs; *p; p = &(*p)->next)
        if (*p == a) {
            *p = a->next;
            break;
        }
    ObfDereferenceObject(a->f);
    pool_free(a->copy);
    pool_free(a);
}

static NTSTATUS NTAPI async_done(DEVICE_OBJECT *dev, IRP *irp, PVOID ctx)
{
    struct async *a = ctx;
    (void)dev;
    (void)irp;
    kapi->w32_event_set(a->event);      /* the waiter runs once this completion is over */
    return STATUS_CONTINUE_COMPLETION;
}

static NTSTATUS vc_async(FILE_OBJECT *f, struct ntk_vcall *c)
{
    const uint32_t *arg = (const uint32_t *)c->esi;
    if (!kapi->user_ok(c->esi, 20))
        return STATUS_INVALID_PARAMETER;
    ULONG code = c->ecx, hdrs = arg[2] ? c->base + arg[2] : 0, n = arg[3];
    c->edx = 0;
    if (code != IOCTL_KS_WRITE_STREAM_ && code != IOCTL_KS_READ_STREAM_) {
        ULONG_PTR info = 0;             /* anything else is done at once */
        uint32_t in = arg[0] ? c->base + arg[0] : 0, nin = arg[1];
        if ((nin && !kapi->user_ok(in, nin)) || (n && !kapi->user_ok(hdrs, n)))
            return STATUS_INVALID_PARAMETER;
        NTSTATUS s = vc_request(f, IRP_MJ_DEVICE_CONTROL, code, (PVOID)in, nin, (PVOID)hdrs, n, &info, UserMode);
        c->ecx = info;
        return s;
    }
    if (!n || n > 0x1000 || !kapi->user_ok(hdrs, n))
        return STATUS_INVALID_PARAMETER;
    /* the size of the copy: the headers, and every header's frame */
    ULONG total = n, off;
    for (off = 0; off + sizeof(struct ks_header) <= n;) {
        const struct ks_header *h = (const struct ks_header *)(hdrs + off);
        if (h->Size < sizeof *h || h->FrameExtent > 0x100000 ||
            (h->FrameExtent && !kapi->user_ok(c->base + h->Data, h->FrameExtent)))
            return STATUS_INVALID_PARAMETER;
        total += (h->FrameExtent + 7) & ~7u;
        off += h->Size;
    }
    struct async *a = pool_alloc(sizeof *a);
    UCHAR *copy = pool_alloc(total);
    if (!a || !copy) {
        pool_free(a);
        pool_free(copy);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    memset(a, 0, sizeof *a);
    memcpy(copy, (const void *)hdrs, n);
    ULONG data = n;
    for (off = 0; off + sizeof(struct ks_header) <= n;) {
        struct ks_header *h = (struct ks_header *)(copy + off);
        if (h->FrameExtent) {
            if (code == IOCTL_KS_WRITE_STREAM_)
                memcpy(copy + data, (const void *)(c->base + h->Data), h->FrameExtent);
            h->Data = (ULONG)(copy + data);
            data += (h->FrameExtent + 7) & ~7u;
        }
        off += h->Size;
    }
    a->f = f;
    ObfReferenceObject(f);
    a->id = ++async_ids ? async_ids : ++async_ids;
    a->read = code == IOCTL_KS_READ_STREAM_;
    a->user_hdrs = hdrs - c->base;
    a->nbytes = n;
    a->copy = copy;
    a->event = arg[4];
    KeInitializeEvent(&a->done, NotificationEvent, FALSE);
    a->iosb.Status = STATUS_PENDING;
    a->next = asyncs;
    asyncs = a;
    DEVICE_OBJECT *top;
    IRP *irp = file_irp(f, IRP_MJ_DEVICE_CONTROL, KernelMode, &top);
    if (!irp) {
        async_free(a);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    irp->UserIosb = &a->iosb;
    irp->UserEvent = &a->done;
    irp->UserBuffer = copy;
    IO_STACK_LOCATION *sp = IoGetNextIrpStackLocation(irp);
    sp->Parameters.DeviceIoControl.IoControlCode = code;
    sp->Parameters.DeviceIoControl.OutputBufferLength = n;
    /* the program's event is set when the request ends, as Windows 98
     * sets an OVERLAPPED's event: a program may wait for it rather than
     * ask GetOverlappedResult (DirectMusic's capture thread does) */
    if (a->event)
        IoSetCompletionRoutine(irp, async_done, a, TRUE, TRUE, TRUE);
    NTSTATUS s = IoCallDriver(top, irp);
    if (s != STATUS_PENDING && a->iosb.Status == STATUS_PENDING) {
        a->iosb.Status = s;             /* failed without completing it */
        KeSetEvent(&a->done, IO_NO_INCREMENT, FALSE);
    }
    c->edx = a->id;
    return STATUS_PENDING;
}

static NTSTATUS vc_async_result(FILE_OBJECT *f, struct ntk_vcall *c)
{
    struct async *a = asyncs;
    while (a && (a->id != c->ecx || a->f != f))
        a = a->next;
    if (!a)
        return STATUS_INVALID_PARAMETER;
    if (!KeReadStateEvent(&a->done))
        return STATUS_PENDING;
    NTSTATUS s = a->iosb.Status;
    ULONG hdrs = c->base + a->user_hdrs;
    if (kapi->user_ok(hdrs, a->nbytes)) {
        /* the headers back (DataUsed and the times), with the program's
         * data pointers; a recording's data too */
        for (ULONG off = 0; off + sizeof(struct ks_header) <= a->nbytes;) {
            struct ks_header *k = (struct ks_header *)(a->copy + off), *u = (struct ks_header *)(hdrs + off);
            ULONG user_data = u->Data;
            if (a->read && k->DataUsed && k->DataUsed <= u->FrameExtent &&
                kapi->user_ok(c->base + user_data, k->DataUsed))
                memcpy((void *)(c->base + user_data), (const void *)k->Data, k->DataUsed);
            memcpy(u, k, sizeof *k);
            u->Data = user_data;
            off += k->Size;
        }
    }
    c->ecx = a->iosb.Information;
    async_free(a);
    return s;
}

/* 438h: the Nth (ECX) interface of a class (the GUID at ESI) that is on,
 * as a Win32 name (\\?\...) into EDI, EDX bytes */
static NTSTATUS vc_interface(struct ntk_vcall *c)
{
    if (!kapi->user_ok(c->esi, 16) || !c->edx || !kapi->user_ok(c->edi, c->edx))
        return STATUS_INVALID_PARAMETER;
    ULONG k = 0;
    for (struct iface *i = ifaces; i; i = i->next) {
        if (memcmp(&i->guid, (const void *)c->esi, 16) || !i->on || k++ != c->ecx)
            continue;
        char *o = (char *)c->edi;
        ULONG n = i->link.Length / 2;
        if (n + 1 > c->edx) {
            c->edx = n + 1;
            return STATUS_BUFFER_TOO_SMALL;
        }
        for (ULONG j = 0; j < n; j++)
            o[j] = (char)i->link.Buffer[j];
        o[n] = 0;
        o[1] = '\\';                    /* \??\ to \\?\ */
        c->edx = n + 1;
        return STATUS_SUCCESS;
    }
    return STATUS_NO_MORE_ENTRIES;
}

/* a closed file: its finished requests go (closing cancels the others) */
static void async_drop(FILE_OBJECT *f)
{
    for (struct async *a = asyncs, *next; a; a = next) {
        next = a->next;
        if (a->f == f && KeReadStateEvent(&a->done))
            async_free(a);
    }
}

void io_vcall(struct ntk_vcall *c)
{
    USHORT fs = ntk_fs_enter();
    ntk_depth++;
    NTSTATUS s = STATUS_INVALID_PARAMETER;
    if (c->fn == W98RW_WDM_OPEN) {
        s = vc_open(c);
    } else if (c->fn == W98RW_WDM_INTERFACE) {
        s = vc_interface(c);
    } else {
        FILE_OBJECT *f = ob_from_handle((HANDLE)c->ebx, OBT_FILE);
        if (!f) {
            c->eax = E_INVALID_HANDLE;
            ntk_depth--;
            ntk_fs_leave(fs);
            return;
        }
        ULONG_PTR info = 0;
        switch (c->fn) {
        case W98RW_WDM_CLOSE:
            close_file(f);
            async_drop(f);
            ZwClose((HANDLE)c->ebx);
            s = STATUS_SUCCESS;
            break;
        case W98RW_WDM_OPEN_RELATIVE:
            s = vc_open_related(f, c);
            break;
        case W98RW_WDM_IOCTL_ASYNC:
            s = vc_async(f, c);
            break;
        case W98RW_WDM_RESULT:
            s = vc_async_result(f, c);
            break;
        case W98RW_WDM_IOCTL: {
            const uint32_t *a = (const uint32_t *)c->esi;
            if (!kapi->user_ok(c->esi, 16))
                break;
            uint32_t in = a[0] ? c->base + a[0] : 0, nin = a[1], out = a[2] ? c->base + a[2] : 0, nout = a[3];
            if ((nin && !kapi->user_ok(in, nin)) || (nout && !kapi->user_ok(out, nout)))
                break;
            s = vc_request(f, IRP_MJ_DEVICE_CONTROL, c->ecx, (PVOID)in, nin, (PVOID)out, nout, &info, UserMode);
            c->ecx = info;
            break;
        }
        case W98RW_WDM_READ:
        case W98RW_WDM_WRITE:
            if (c->ecx && !kapi->user_ok(c->esi, c->ecx))
                break;
            s = vc_request(f, c->fn == W98RW_WDM_READ ? IRP_MJ_READ : IRP_MJ_WRITE, 0,
                           (PVOID)c->esi, c->ecx, (PVOID)c->esi, c->ecx, &info, UserMode);
            c->ecx = info;
            break;
        default:
            break;
        }
        ObfDereferenceObject(f);
    }
    c->eax = win32_error(s);
    if (NTK_TRACE)
        ntk_log("ntoskrnl: call %x: %x\n", c->fn, s);
    ntk_depth--;
    ke_service();
    ntk_fs_leave(fs);
}

/* --------------------------------- file calls from drivers and VxDs */

/* The Zw file calls of kernel mode, which NTKERN.VXD's VxD services
 * (W98NtkVxdService below) also reach. Requests are synchronous: they
 * are over when the call returns, so an event is set and an APC routine
 * is not called (our choice; nothing is ever pending). The offset of a
 * read or write is the file's own position unless ByteOffset gives one. */
NTSTATUS NTAPI ZwCreateFile(PHANDLE h, ACCESS_MASK a, POBJECT_ATTRIBUTES oa, PIO_STATUS_BLOCK iosb,
                            PLARGE_INTEGER size, ULONG attrs, ULONG share, ULONG disp, ULONG opts, PVOID ea, ULONG ealen)
{
    if (!h || !oa || !oa->ObjectName)
        return STATUS_INVALID_PARAMETER;
    return IoCreateFile(h, a, oa, iosb, size, attrs, share, disp, opts, ea, ealen, CreateFileTypeNone, NULL, 0);
}

static NTSTATUS file_request(HANDLE h, HANDLE ev, PIO_STATUS_BLOCK iosb, UCHAR major, ULONG code,
                             PVOID in, ULONG nin, PVOID out, ULONG nout, PLARGE_INTEGER off)
{
    FILE_OBJECT *f = ob_from_handle(h, OBT_FILE);
    if (!f)
        return STATUS_INVALID_HANDLE;
    if (off && off->QuadPart >= 0)      /* -1, -2: at the file's position */
        f->CurrentByteOffset = *off;
    ULONG_PTR info = 0;
    NTSTATUS s = vc_request(f, major, code, in, nin, out, nout, &info, KernelMode);
    ObfDereferenceObject(f);
    if (iosb) {
        iosb->Status = s;
        iosb->Information = info;
    }
    if (ev)
        ZwSetEvent(ev, NULL);
    return s;
}

NTSTATUS NTAPI ZwReadFile(HANDLE h, HANDLE ev, PIO_APC_ROUTINE apc, PVOID apcctx, PIO_STATUS_BLOCK iosb,
                          PVOID buf, ULONG len, PLARGE_INTEGER off, PULONG key)
{
    return file_request(h, ev, iosb, IRP_MJ_READ, 0, buf, len, buf, len, off);
}

NTSTATUS NTAPI ZwWriteFile(HANDLE h, HANDLE ev, PIO_APC_ROUTINE apc, PVOID apcctx, PIO_STATUS_BLOCK iosb,
                           PVOID buf, ULONG len, PLARGE_INTEGER off, PULONG key)
{
    return file_request(h, ev, iosb, IRP_MJ_WRITE, 0, buf, len, buf, len, off);
}

NTSTATUS NTAPI ZwDeviceIoControlFile(HANDLE h, HANDLE ev, PIO_APC_ROUTINE apc, PVOID apcctx, PIO_STATUS_BLOCK iosb,
                                     ULONG code, PVOID in, ULONG nin, PVOID out, ULONG nout)
{
    return file_request(h, ev, iosb, IRP_MJ_DEVICE_CONTROL, code, in, nin, out, nout, NULL);
}

/* nothing is pending, so there is nothing to cancel */
static NTSTATUS cancel_io(HANDLE h, PIO_STATUS_BLOCK iosb)
{
    FILE_OBJECT *f = ob_from_handle(h, OBT_FILE);
    if (!f)
        return STATUS_INVALID_HANDLE;
    ObfDereferenceObject(f);
    if (iosb) {
        iosb->Status = STATUS_SUCCESS;
        iosb->Information = 0;
    }
    return STATUS_SUCCESS;
}

/* A legacy driver by its service key (\Registry\Machine\System\
 * CurrentControlSet\Services\NAME): the file is the key's ImagePath, else
 * NAME.SYS; its DriverEntry gets the key. Only while the system starts,
 * when files can be read. */
NTSTATUS NTAPI ZwLoadDriver(PUNICODE_STRING path)
{
    if (!path || !path->Buffer || !path->Length || path->Length / 2 >= 160)
        return STATUS_INVALID_PARAMETER;
    char rp[160], file[96];
    ULONG n = path->Length / 2, last = 0;
    for (ULONG i = 0; i < n; i++) {
        rp[i] = (char)path->Buffer[i];
        if (rp[i] == '\\')
            last = i + 1;
    }
    rp[n] = 0;
    struct k_rkey *k = reg_from_path(path, 0);
    if (!k)
        return STATUS_OBJECT_NAME_NOT_FOUND;
    const struct k_rval *v = kapi->reg_value(k, "ImagePath");
    if (v && v->len > 1 && v->len < sizeof file && (v->type == REG_SZ || v->type == REG_EXPAND_SZ)) {
        memcpy(file, v->data, v->len);
        file[v->len] = 0;
    } else {
        ntk_fmt(file, sizeof file, "%.91s.SYS", rp + last);
    }
    DRIVER_OBJECT *d;
    return io_load_driver(file, rp, &d);
}

/* NTKERN's _NtKernPhysicalDeviceObjectToDevNode: the CONFIGMG device node
 * of one of our PDOs, 0 for anything else */
static ULONG pdo_devnode(DEVICE_OBJECT *pdo)
{
    if (!pdo || !pci_driver)
        return 0;
    for (DEVICE_OBJECT *d = pci_driver->DeviceObject; d; d = d->NextDevice)
        if (d == pdo)
            return DEVEXT(d)->pnp ? DEVEXT(d)->pnp->node : 0;
    return 0;
}

/* NTKERN.VXD's VxD services that need us (ntkern/vxd/ntkern.c): service
 * n of the NTKERN service table, a[] its arguments as the VxD got them */
uint32_t __cdecl W98NtkVxdService(uint32_t n, const uint32_t *a)
{
    USHORT fs = ntk_fs_enter();
    ntk_depth++;
    NTSTATUS s = STATUS_NOT_IMPLEMENTED;
    switch (n) {
    case 1:
        s = ZwCreateFile((PHANDLE)a[0], a[1], (POBJECT_ATTRIBUTES)a[2], (PIO_STATUS_BLOCK)a[3],
                         (PLARGE_INTEGER)a[4], a[5], a[6], a[7], a[8], (PVOID)a[9], a[10]);
        break;
    case 2: {
        FILE_OBJECT *f = ob_from_handle((HANDLE)a[0], OBT_FILE);
        if (f) {                        /* the driver sees the close, as with a program's */
            close_file(f);
            ObfDereferenceObject(f);
        }
        s = ZwClose((HANDLE)a[0]);
        break;
    }
    case 3:
    case 4:
        s = file_request((HANDLE)a[0], (HANDLE)a[1], (PIO_STATUS_BLOCK)a[4], n == 3 ? IRP_MJ_READ : IRP_MJ_WRITE, 0,
                         (PVOID)a[5], a[6], (PVOID)a[5], a[6], (PLARGE_INTEGER)a[7]);
        break;
    case 5:
    case 14:
        s = file_request((HANDLE)a[0], (HANDLE)a[1], (PIO_STATUS_BLOCK)a[4],
                         n == 5 ? IRP_MJ_DEVICE_CONTROL : IRP_MJ_INTERNAL_DEVICE_CONTROL, a[5],
                         (PVOID)a[6], a[7], (PVOID)a[8], a[9], NULL);
        break;
    case 7:
        s = ZwLoadDriver((PUNICODE_STRING)a[0]);
        break;
    case 8:
        if (a[0]) {
            ExQueueWorkItem((PWORK_QUEUE_ITEM)a[0], (WORK_QUEUE_TYPE)a[1]);
            s = STATUS_SUCCESS;
        } else {
            s = STATUS_INVALID_PARAMETER;
        }
        break;
    case 9:
        s = (NTSTATUS)pdo_devnode((DEVICE_OBJECT *)a[0]);
        break;
    case 12:
        s = cancel_io((HANDLE)a[0], (PIO_STATUS_BLOCK)a[1]);
        break;
    }
    if (NTK_TRACE)
        ntk_log("ntoskrnl: NTKERN service %u: %x\n", n, s);
    if (!--ntk_depth)
        ke_service();
    ntk_fs_leave(fs);
    return (uint32_t)s;
}

/* --------------------------------------------------------------- DMA */

/* Bus masters write memory themselves: a logical address is the physical
 * one, there are no map registers and no copies. ISA (system) DMA is not
 * offered. */
struct adapter { DMA_ADAPTER a; ULONG below; };

static VOID NTAPI dma_put(PDMA_ADAPTER a) { pool_free(a); }

static PVOID NTAPI dma_common(PDMA_ADAPTER a, ULONG len, PPHYSICAL_ADDRESS pa, BOOLEAN cached)
{
    (void)cached;
    PHYSICAL_ADDRESS hi;
    hi.QuadPart = ((struct adapter *)a)->below - 1;
    PVOID p = MmAllocateContiguousMemory(len, hi);
    if (p) {
        memset(p, 0, len);
        pa->QuadPart = mm_phys(p);
    }
    return p;
}

static VOID NTAPI dma_free_common(PDMA_ADAPTER a, ULONG len, PHYSICAL_ADDRESS pa, PVOID va, BOOLEAN cached)
{
    (void)a; (void)len; (void)pa; (void)cached;
    MmFreeContiguousMemory(va);
}

static NTSTATUS NTAPI dma_channel(PDMA_ADAPTER a, PDEVICE_OBJECT d, ULONG n, PDRIVER_CONTROL fn, PVOID ctx)
{
    (void)a; (void)n;
    IO_ALLOCATION_ACTION r = fn(d, d->CurrentIrp, NULL, ctx);
    (void)r;
    return STATUS_SUCCESS;
}

/* the physical address at va inside mdl and how much of len is contiguous */
static PHYSICAL_ADDRESS mdl_run(PMDL mdl, PVOID va, PULONG len)
{
    PHYSICAL_ADDRESS r;
    ULONG off = (ULONG)va - (ULONG)MmGetMdlVirtualAddress(mdl) + mdl->ByteOffset;
    PPFN_NUMBER pfn = MmGetMdlPfnArray(mdl);
    ULONG page = off >> 12, in = off & 0xFFF;
    r.QuadPart = ((ULONGLONG)pfn[page] << 12) + in;
    ULONG run = 4096 - in;
    while (run < *len && pfn[page + 1] == pfn[page] + 1) {
        page++;
        run += 4096;
    }
    if (run < *len)
        *len = run;
    return r;
}

static PHYSICAL_ADDRESS NTAPI dma_map(PDMA_ADAPTER a, PMDL mdl, PVOID mrb, PVOID va, PULONG len, BOOLEAN w)
{
    (void)a; (void)mrb; (void)w;
    return mdl_run(mdl, va, len);
}

static ULONG NTAPI dma_align(PDMA_ADAPTER a) { (void)a; return 1; }

static NTSTATUS NTAPI dma_sg(PDMA_ADAPTER a, PDEVICE_OBJECT d, PMDL mdl, PVOID va, ULONG len,
                             PDRIVER_LIST_CONTROL fn, PVOID ctx, BOOLEAN w)
{
    (void)a; (void)w;
    ULONG pages = ADDRESS_AND_SIZE_TO_SPAN_PAGES(va, len);
    SCATTER_GATHER_LIST *sg = pool_alloc(sizeof *sg + pages * sizeof(SCATTER_GATHER_ELEMENT));
    if (!sg)
        return STATUS_INSUFFICIENT_RESOURCES;
    ULONG n = 0;
    char *p = va;
    while (len) {
        ULONG l = len;
        sg->Elements[n].Address = mdl_run(mdl, p, &l);
        sg->Elements[n].Length = l;
        sg->Elements[n].Reserved = 0;
        n++;
        p += l;
        len -= l;
    }
    sg->NumberOfElements = n;
    sg->Reserved = 0;
    fn(d, d->CurrentIrp, sg, ctx);
    return STATUS_SUCCESS;
}

static VOID NTAPI dma_put_sg(PDMA_ADAPTER a, PSCATTER_GATHER_LIST sg, BOOLEAN w)
{
    (void)a; (void)w;
    pool_free(sg);
}

static DMA_OPERATIONS dma_ops = {
    .Size = sizeof(DMA_OPERATIONS),
    .PutDmaAdapter = dma_put,
    .AllocateCommonBuffer = dma_common,
    .FreeCommonBuffer = dma_free_common,
    .AllocateAdapterChannel = dma_channel,
    .FlushAdapterBuffers = (PFLUSH_ADAPTER_BUFFERS)IoFlushAdapterBuffers,
    .FreeAdapterChannel = (PFREE_ADAPTER_CHANNEL)IoFreeAdapterChannel,
    .FreeMapRegisters = (PFREE_MAP_REGISTERS)IoFreeMapRegisters,
    .MapTransfer = dma_map,
    .GetDmaAlignment = dma_align,
    .ReadDmaCounter = (PREAD_DMA_COUNTER)HalReadDmaCounter,
    .GetScatterGatherList = dma_sg,
    .PutScatterGatherList = dma_put_sg,
};

PDMA_ADAPTER NTAPI IoGetDmaAdapter(PDEVICE_OBJECT pdo, PDEVICE_DESCRIPTION desc, PULONG nregs)
{
    (void)pdo;
    if (!desc->Master) {
        ntk_log("ntoskrnl: system DMA (channel %u) is not offered\n", desc->DmaChannel);
        return NULL;
    }
    struct adapter *a = pool_alloc(sizeof *a);
    if (!a)
        return NULL;
    memset(a, 0, sizeof *a);
    a->a.Version = 1;
    a->a.Size = sizeof a->a;
    a->a.DmaOperations = &dma_ops;
    a->below = desc->Dma32BitAddresses || desc->Dma64BitAddresses ? 0 : 0x1000000;
    ULONG n = (desc->MaximumLength + 4095) / 4096 + 1;
    *nregs = n > 256 ? 256 : n;
    return &a->a;
}
