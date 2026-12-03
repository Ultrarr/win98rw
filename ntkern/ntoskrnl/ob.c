/* SPDX-License-Identifier: GPL-2.0-or-later
 * Objects and handles for WDM drivers (docs/WDM.md): a header in front
 * of devices, drivers, file objects, threads and the objects made by
 * name, with a reference count; handles are indices into one table of
 * kernel handles. Written from the Windows DDK documentation of the Ob
 * functions; the layout is our own. */
#include "ntk.h"

#define OB_MAGIC 0x6A624F6Eu    /* 'nObj' */

struct obh {
    ULONG magic;
    LONG refs;
    int type;
    void (*release)(void *);
    UNICODE_STRING name;
    struct obh *next_named;
    ULONG pad;
};

#define HDR(o) ((struct obh *)((char *)(o) - sizeof(struct obh)))
#define BODY(h) ((void *)((char *)(h) + sizeof(struct obh)))

struct _OBJECT_TYPE { int type; const char *name; };

static struct _OBJECT_TYPE type_tab[] = {
    { OBT_NONE, "" }, { OBT_DEVICE, "Device" }, { OBT_DRIVER, "Driver" }, { OBT_FILE, "File" },
    { OBT_EVENT, "Event" }, { OBT_THREAD, "Thread" }, { OBT_KEY, "Key" },
    { OBT_SEMAPHORE, "Semaphore" }, { OBT_TIMER, "Timer" }, { OBT_PROCESS, "Process" },
    { OBT_MUTANT, "Mutant" }, { OBT_SYMLINK, "SymbolicLink" }, { OBT_CALLBACK, "Callback" },
};

/* exported data, without the W98 (ntoskrnl.def) */
POBJECT_TYPE IoDeviceObjectTypeW98 = &type_tab[OBT_DEVICE];
POBJECT_TYPE IoDriverObjectTypeW98 = &type_tab[OBT_DRIVER];
POBJECT_TYPE IoFileObjectTypeW98 = &type_tab[OBT_FILE];
POBJECT_TYPE ExEventObjectTypeW98 = &type_tab[OBT_EVENT];
POBJECT_TYPE ExSemaphoreObjectTypeW98 = &type_tab[OBT_SEMAPHORE];
POBJECT_TYPE PsThreadTypeW98 = &type_tab[OBT_THREAD];
POBJECT_TYPE PsProcessTypeW98 = &type_tab[OBT_PROCESS];
POBJECT_TYPE CmKeyObjectTypeW98 = &type_tab[OBT_KEY];

static struct obh *named;

_Static_assert(sizeof(struct obh) % 8 == 0, "object bodies are 8-byte aligned");

void *ob_create(int type, ULONG size, void (*release)(void *))
{
    struct obh *h = pool_alloc(sizeof *h + size);
    if (!h)
        return NULL;
    memset(h, 0, sizeof *h + size);
    h->magic = OB_MAGIC;
    h->refs = 1;
    h->type = type;
    h->release = release;
    return BODY(h);
}

static struct obh *hdr(void *o)
{
    struct obh *h = o ? HDR(o) : NULL;
    if (!h || h->magic != OB_MAGIC) {
        void *ret = __builtin_return_address(0);
        struct ntk_module *m = ldr->at((uint32_t)ret);
        ntk_log("ntoskrnl: %p is not an object (from %s+%x)\n", o, m ? m->name : "?", m ? (ULONG)ret - m->base : 0);
        return NULL;
    }
    return h;
}

int ob_type(void *o)
{
    if (o == &ntk_sys0)
        return OBT_THREAD;
    if (o == &ntk_system_process)
        return OBT_PROCESS;
    struct obh *h = o ? HDR(o) : NULL;
    return h && h->magic == OB_MAGIC ? h->type : OBT_NONE;
}

/* thread 0 and the system process are not allocated: always there */
static int static_obj(PVOID o) { return o == &ntk_sys0 || o == &ntk_system_process; }

LONG_PTR FASTCALL ObfReferenceObject(PVOID o)
{
    if (static_obj(o))
        return 1;
    struct obh *h = hdr(o);
    return h ? ++h->refs : 0;
}

static void unname(struct obh *h)
{
    for (struct obh **p = &named; *p; p = &(*p)->next_named)
        if (*p == h) {
            *p = h->next_named;
            break;
        }
    if (h->name.Buffer)
        pool_free(h->name.Buffer);
    h->name.Buffer = NULL;
}

LONG_PTR FASTCALL ObfDereferenceObject(PVOID o)
{
    if (static_obj(o))
        return 1;
    struct obh *h = hdr(o);
    if (!h)
        return 0;
    LONG r = --h->refs;
    if (r == 0) {
        if (h->release)
            h->release(o);
        unname(h);
        h->magic = 0;
        pool_free(h);
    } else if (r < 0) {
        ntk_log("ntoskrnl: object %p dereferenced too often\n", o);
    }
    return r;
}

VOID NTAPI ObReferenceObjectW98(PVOID o) { ObfReferenceObject(o); }
VOID NTAPI ObDereferenceObjectW98(PVOID o) { ObfDereferenceObject(o); }
VOID NTAPI ObDereferenceObjectDeferDelete(PVOID o) { ObfDereferenceObject(o); }

NTSTATUS NTAPI ObReferenceObjectByPointer(PVOID o, ACCESS_MASK a, POBJECT_TYPE t, KPROCESSOR_MODE m)
{
    (void)a; (void)m;
    if (static_obj(o))
        return STATUS_SUCCESS;
    struct obh *h = hdr(o);
    if (!h)
        return STATUS_INVALID_PARAMETER;
    if (t && t->type != h->type)
        return STATUS_OBJECT_TYPE_MISMATCH;
    h->refs++;
    return STATUS_SUCCESS;
}

void ob_set_name(void *o, const UNICODE_STRING *name)
{
    struct obh *h = hdr(o);
    if (!h)
        return;
    unname(h);
    if (!name || !name->Length)
        return;
    h->name.Buffer = pool_alloc(name->Length + sizeof(WCHAR));
    if (!h->name.Buffer)
        return;
    memcpy(h->name.Buffer, name->Buffer, name->Length);
    h->name.Buffer[name->Length / 2] = 0;
    h->name.Length = name->Length;
    h->name.MaximumLength = name->Length + sizeof(WCHAR);
    h->next_named = named;
    named = h;
}

const UNICODE_STRING *ob_name(void *o)
{
    struct obh *h = hdr(o);
    return h && h->name.Buffer ? &h->name : NULL;
}

void *ob_find(const UNICODE_STRING *name, int type)
{
    for (struct obh *h = named; h; h = h->next_named)
        if ((type == OBT_NONE || h->type == type) && RtlEqualUnicodeString(&h->name, name, TRUE)) {
            h->refs++;
            return BODY(h);
        }
    return NULL;
}

NTSTATUS NTAPI ObReferenceObjectByName(PUNICODE_STRING name, ULONG attr, PACCESS_STATE as, ACCESS_MASK a,
                                       POBJECT_TYPE t, KPROCESSOR_MODE m, PVOID parse, PVOID *out)
{
    (void)attr; (void)as; (void)a; (void)m; (void)parse;
    void *o = ob_find(name, t ? t->type : OBT_NONE);
    if (!o)
        return STATUS_OBJECT_NAME_NOT_FOUND;
    *out = o;
    return STATUS_SUCCESS;
}

/* ------------------------------------------------------------ handles */

#define MAX_HANDLES 256
static void *htab[MAX_HANDLES];

HANDLE ob_handle(void *o, int type)
{
    (void)type;
    for (ULONG i = 0; i < MAX_HANDLES; i++)
        if (!htab[i]) {
            htab[i] = o;
            ObfReferenceObject(o);
            return (HANDLE)(ULONG_PTR)(0x80000000u | (i + 1) * 4);
        }
    ntk_log("ntoskrnl: out of handles\n");
    return NULL;
}

static void **slot(HANDLE h)
{
    ULONG v = (ULONG)(ULONG_PTR)h;
    ULONG i = (v & 0x7FFFFFFFu) / 4;
    if (!(v & 0x80000000u) || (v & 3) || !i || i > MAX_HANDLES || !htab[i - 1])
        return NULL;
    return &htab[i - 1];
}

void *ob_from_handle(HANDLE h, int type)
{
    void **s = slot(h);
    if (!s || (type != OBT_NONE && ob_type(*s) != type))
        return NULL;
    ObfReferenceObject(*s);
    return *s;
}

NTSTATUS NTAPI ObReferenceObjectByHandle(HANDLE h, ACCESS_MASK a, POBJECT_TYPE t, KPROCESSOR_MODE m,
                                         PVOID *out, POBJECT_HANDLE_INFORMATION info)
{
    (void)a; (void)m;
    if (h == NtCurrentThread()) {
        ObfReferenceObject(ntk_cur);
        *out = ntk_cur;
        return STATUS_SUCCESS;
    }
    void **s = slot(h);
    if (!s)
        return STATUS_INVALID_HANDLE;
    if (t && ob_type(*s) != t->type)
        return STATUS_OBJECT_TYPE_MISMATCH;
    ObfReferenceObject(*s);
    *out = *s;
    if (info) {
        info->HandleAttributes = 0;
        info->GrantedAccess = 0x1F0003;
    }
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI ZwClose(HANDLE h)
{
    void **s = slot(h);
    if (!s)
        return STATUS_INVALID_HANDLE;
    void *o = *s;
    *s = NULL;
    ObfDereferenceObject(o);
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI ObCloseHandle(HANDLE h, KPROCESSOR_MODE m) { (void)m; return ZwClose(h); }

NTSTATUS NTAPI ObOpenObjectByPointer(PVOID o, ULONG attr, PACCESS_STATE as, ACCESS_MASK a, POBJECT_TYPE t,
                                     KPROCESSOR_MODE m, PHANDLE out)
{
    (void)attr; (void)as; (void)a; (void)m;
    if (t && ob_type(o) != t->type)
        return STATUS_OBJECT_TYPE_MISMATCH;
    *out = ob_handle(o, ob_type(o));
    return *out ? STATUS_SUCCESS : STATUS_INSUFFICIENT_RESOURCES;
}

NTSTATUS NTAPI ObQueryNameString(PVOID o, POBJECT_NAME_INFORMATION info, ULONG len, PULONG ret)
{
    const UNICODE_STRING *n = ob_name(o);
    ULONG need = sizeof(*info) + (n ? n->Length + 2 : 2);
    if (ret)
        *ret = need;
    if (len < need)
        return STATUS_INFO_LENGTH_MISMATCH;
    info->Name.Buffer = (PWSTR)(info + 1);
    info->Name.Length = n ? n->Length : 0;
    info->Name.MaximumLength = (USHORT)(info->Name.Length + 2);
    if (n)
        memcpy(info->Name.Buffer, n->Buffer, n->Length);
    info->Name.Buffer[info->Name.Length / 2] = 0;
    return STATUS_SUCCESS;
}

/* events and semaphores made by Zw* calls or by name */
NTSTATUS NTAPI ZwCreateEvent(PHANDLE h, ACCESS_MASK a, POBJECT_ATTRIBUTES attr, EVENT_TYPE type, BOOLEAN state)
{
    (void)a;
    PKEVENT e = NULL;
    if (attr && attr->ObjectName && attr->ObjectName->Length)
        e = ob_find(attr->ObjectName, OBT_EVENT);
    if (!e) {
        e = ob_create(OBT_EVENT, sizeof(KEVENT), NULL);
        if (!e)
            return STATUS_INSUFFICIENT_RESOURCES;
        KeInitializeEvent(e, type, state);
        if (attr && attr->ObjectName)
            ob_set_name(e, attr->ObjectName);
    }
    *h = ob_handle(e, OBT_EVENT);
    ObfDereferenceObject(e);
    return *h ? STATUS_SUCCESS : STATUS_INSUFFICIENT_RESOURCES;
}

NTSTATUS NTAPI ZwSetEvent(HANDLE h, PLONG prev)
{
    PKEVENT e = ob_from_handle(h, OBT_EVENT);
    if (!e)
        return STATUS_INVALID_HANDLE;
    LONG p = KeSetEvent(e, 0, FALSE);
    if (prev)
        *prev = p;
    ObfDereferenceObject(e);
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI ZwClearEvent(HANDLE h)
{
    PKEVENT e = ob_from_handle(h, OBT_EVENT);
    if (!e)
        return STATUS_INVALID_HANDLE;
    KeClearEvent(e);
    ObfDereferenceObject(e);
    return STATUS_SUCCESS;
}

static PKEVENT named_event(PUNICODE_STRING name, EVENT_TYPE type, PHANDLE h)
{
    OBJECT_ATTRIBUTES a;
    InitializeObjectAttributes(&a, name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    if (ZwCreateEvent(h, EVENT_ALL_ACCESS, &a, type, TRUE))
        return NULL;
    return *(PKEVENT *)slot(*h);
}

PKEVENT NTAPI IoCreateNotificationEvent(PUNICODE_STRING name, PHANDLE h) { return named_event(name, NotificationEvent, h); }
PKEVENT NTAPI IoCreateSynchronizationEvent(PUNICODE_STRING name, PHANDLE h) { return named_event(name, SynchronizationEvent, h); }

NTSTATUS NTAPI ZwWaitForSingleObject(HANDLE h, BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    void *o = ob_from_handle(h, OBT_NONE);
    if (!o)
        return STATUS_INVALID_HANDLE;
    NTSTATUS st = KeWaitForSingleObject(o, Executive, KernelMode, alertable, timeout);
    ObfDereferenceObject(o);
    return st;
}
