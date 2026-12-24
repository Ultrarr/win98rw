/* SPDX-License-Identifier: GPL-2.0-or-later
 * NTOSKRNL.EXE inside: what its parts share (docs/WDM.md). NTOSKRNL is
 * the kernel-mode API of WDM drivers, running in ring 0 under our kernel:
 * one processor, interrupts off except where we wait, no paging. */
#ifndef NTK_H
#define NTK_H
#define _NTSYSTEM_
#define _NTOSKRNL_
#define _NTHALDLL_
#define NTOSAPI
#define DECLSPEC_IMPORT
#include <ntddk.h>
#include <ntifs.h>
#include <stdarg.h>
#include "../../kernel/ntkapi.h"
#include "../vxd/ntkern.h"

extern const struct ntk_kapi *kapi;
extern const struct ntk_loader *ldr;

#define NTK_TRACE (ntk_trace)
extern int ntk_trace;                   /* W98RW_NTKTRACE: log the calls of drivers */
void ntk_log(const char *fmt, ...);     /* our printf (printf.c) into the kernel log */
void ntk_stub(const char *name);        /* an API without an implementation was called (once) */
#define STUB() ntk_stub(__func__)
ULONG ntk_fmt(char *d, ULONG cap, const char *fmt, ...);    /* text that always ends within cap; its length */
const char *ntk_where(const void *code);    /* "MODULE+offset" of an address, for a message */

/* ------------------------------------------------------------ ke.c */

struct _KTHREAD {
    DISPATCHER_HEADER Header;           /* signalled when it ends */
    struct _KTHREAD *next;              /* all threads */
    ULONG esp;                          /* while it does not run */
    void *stack;
    int state;                          /* TH_* */
    /* a wait: the objects, WaitAny/WaitAll, until when (100 ns interrupt time) */
    ULONG wcount;
    PVOID *wobjs;
    WAIT_TYPE wtype;
    ULONGLONG wdue;                     /* ~0: no time limit */
    PKSTART_ROUTINE start;
    PVOID ctx;
    KPRIORITY prio;
    CLIENT_ID cid;
    LONG crit;                          /* KeEnterCriticalRegion depth */
    NTSTATUS exit;
    BOOLEAN system;
    UCHAR previous_mode;
    ULONG exlist;                       /* fs:[0] while it does not run */
};

struct _ETHREAD { struct _KTHREAD kthread; };

struct _EPROCESS {
    DISPATCHER_HEADER Header;
    char name[16];
};

#define TH_READY 1
#define TH_WAIT 2
#define TH_DONE 3

/* the processor control region (KPCR) that FS selects in driver code */
extern UCHAR ntk_pcr[0x1000];
#define PCR_U32(off) (*(ULONG *)(ntk_pcr + (off)))
#define PCR_EXCEPTION_LIST 0x00
#define ntk_irql (*(KIRQL *)(ntk_pcr + 0x24))
#define ntk_cur (*(struct _KTHREAD **)(ntk_pcr + 0x124))    /* the thread that runs (ntk_sys0: whoever called NTOSKRNL) */
USHORT ntk_fs_enter(void);              /* entries from the kernel: FS = the KPCR */
void ntk_fs_leave(USHORT fs);
extern struct _KTHREAD ntk_sys0;
extern struct _EPROCESS ntk_system_process;
extern int ntk_depth;                   /* calls from the kernel into NTOSKRNL in progress */

void ke_init(void);
ULONGLONG ke_time(void);                /* interrupt time: 100 ns units since boot */
void ke_service(void);                  /* timers, DPCs and threads: at PASSIVE_LEVEL */
void ke_drain_dpcs(void);
int ke_isr(uint32_t irq);               /* the kernel's IRQ hook */
void ke_tick(void);                     /* the kernel's timer hook */
NTSTATUS ke_create_thread(PKSTART_ROUTINE start, PVOID ctx, struct _KTHREAD **out);
void ke_fast(int on);                   /* ask for a 1 ms timer interrupt (counted) */
/* fn(ctx) runs in the worker thread; code is the driver's routine it calls (ke_uses) */
void ke_queue_work(void (*fn)(PVOID), PVOID ctx, PVOID code);

const char *ke_uses(ULONG base, ULONG size);    /* what may still call into that memory, NULL: nothing */

/* ------------------------------------------------------------ ob.c */

/* Objects with a header in front: devices, drivers, files, events made by
 * name, threads, keys. A handle is an index into one table. */
#define OBT_NONE 0
#define OBT_DEVICE 1
#define OBT_DRIVER 2
#define OBT_FILE 3
#define OBT_EVENT 4
#define OBT_THREAD 5
#define OBT_KEY 6
#define OBT_SEMAPHORE 7
#define OBT_TIMER 8
#define OBT_PROCESS 9
#define OBT_MUTANT 10
#define OBT_SYMLINK 11
#define OBT_CALLBACK 12

void *ob_create(int type, ULONG size, void (*release)(void *));
int ob_type(void *obj);
HANDLE ob_handle(void *obj, int type);  /* a new handle with a reference */
void *ob_from_handle(HANDLE h, int type);   /* referenced, NULL if not that type */
void ob_set_name(void *obj, const UNICODE_STRING *name);
const UNICODE_STRING *ob_name(void *obj);
void *ob_find(const UNICODE_STRING *name, int type);    /* referenced */

/* ------------------------------------------------------------ io.c */

/* what we keep of a device object beyond DEVOBJ_EXTENSION */
struct ntk_devext {
    DEVOBJ_EXTENSION base;              /* Type, Size, DeviceObject */
    DEVICE_OBJECT *AttachedTo;          /* the device below it in its stack */
    const struct ntk_dev *pnp;          /* a PDO of ours: its PCI function */
    ULONG power;                        /* PoSetPowerState: DEVICE_POWER_STATE */
};
#define DEVEXT(d) ((struct ntk_devext *)(d)->DeviceObjectExtension)

int io_start_devices(const struct ntk_devs *devs);
void io_vcall(struct ntk_vcall *c);
NTSTATUS io_load_driver(const char *file, const char *svckey, DRIVER_OBJECT **out);
NTSTATUS io_sync_irp(DEVICE_OBJECT *dev, IRP *irp);     /* call and wait for it */
ULONG io_pci_config(ULONG bus, ULONG dev, ULONG fn, PVOID buf, ULONG off, ULONG len, int write);  /* bytes done */

/* ------------------------------------------------------------ reg.c */

/* the kernel's registry (common/reg.h) */
struct k_rval { struct k_rval *next; char *name; uint32_t type, len; uint8_t *data; };
struct k_rkey { struct k_rkey *next, *child, *parent; struct k_rval *vals; char *name; };
#define HKLM 0x80000002u
#define HKU 0x80000003u

void *reg_from_path(const UNICODE_STRING *path, int create);    /* NT path -> struct rkey * */
void *reg_open_hklm(const char *path, int create);
NTSTATUS reg_give(void *rkey, PHANDLE h);       /* a handle of a key, or "not found" for NULL */
int reg_is_text(ULONG type);                    /* REG_SZ and its kin: UTF-16 to a driver */
void reg_name_a(const UNICODE_STRING *u, char *out, ULONG cap);

/* ------------------------------------------------------------ mm.c */

void *pool_alloc(SIZE_T n);
void pool_free(void *p);
ULONG mm_phys(const void *va);          /* physical address of a kernel or user address */

/* ------------------------------------------------------------ rtl.c */

int __cdecl _snprintf(char *buf, size_t count, const char *fmt, ...);
PSLIST_ENTRY FASTCALL InterlockedPopEntrySListW98(PSLIST_HEADER h);
PSLIST_ENTRY FASTCALL InterlockedPushEntrySListW98(PSLIST_HEADER h, PSLIST_ENTRY e);

/* ------------------------------------------------------------ strings */

/* a UNICODE_STRING of pool memory, ended by a NUL: the text w1, the ASCII text
 * a and len2 bytes of w2, each may be NULL */
NTSTATUS ntk_us_make(UNICODE_STRING *u, const WCHAR *w1, const char *a, const WCHAR *w2, ULONG len2);
void ntk_us_free(UNICODE_STRING *u);
void ntk_guid_text(char d[39], const GUID *g);                  /* {XXXXXXXX-...}, upper case */
#endif
