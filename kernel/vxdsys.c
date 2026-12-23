/* SPDX-License-Identifier: GPL-2.0-or-later
 * The services of Windows 98 system devices that display drivers' VxDs
 * (mini-VDDs, AGP and memory helpers) link to: SHELL (17h), VWIN32 (2Ah),
 * VTD (05h), VKD (0Dh), VMD (0Ch) and DirectDraw (4Ah). Only what those
 * drivers and sound VxDs call is here; the rest of each table logs "not implemented" and
 * returns carry set.
 * Specification: docs/cleanroom/vxd-services.md, sections 15, 17, 18
 * and 25.
 *
 * What SHELL does at application time and the messages it posts are in
 * appy.c. System broadcasts do not reach ring 0. */
#include "vmmint.h"
#include "kfs.h"


/* ---------------------------------------------------------------- SHELL */

#define IDOK 1
#define IDCANCEL 2
#define IDIGNORE 5
#define IDYES 6

static void kstr(const char *what, u32 p)
{
    if (p && p < 0xF0000000u && mm_lin_to_phys(p) != ~0u)
        kprintf("%s%s", what, (const char *)p);
}

static void sh_version(struct sregs *f) { f->eax = 0x0400; f->eflags &= ~EFL_CF; }

/* the current owner keeps the device */
static void sh_contention(struct sregs *f) { f->ebx = f->eax; f->eflags &= ~EFL_CF; }

/* no box on the screen from ring 0: the text goes to the log, and the
 * answer is the one that lets the caller go on. OK/Cancel is Cancel: the
 * volume tracker asks for a disc that way until it is in the drive or the
 * user gives up. */
static u32 sh_answer(u32 flags)
{
    u32 type = flags & 0xF;
    return type == 2 ? IDIGNORE : (type == 3 || type == 4) ? IDYES : type == 5 || type == 1 ? IDCANCEL : IDOK;
}

static void sh_log(u32 text, u32 caption)
{
    kstr("shell: ", caption);
    kstr(caption ? ": " : "shell: ", text);
    kprintf("\n");
}

static void sh_sysmodal(struct sregs *f)
{
    sh_log(f->ecx, f->edi);
    f->eax = sh_answer(f->eax);
}

/* SHELL_Message (EBX VM, EAX MB_ flags, ECX text, EDI caption, ESI
 * callback or 0, EDX reference data): the message is logged like a
 * system-modal one and "closed" at once with the same answer; the
 * callback runs later, from a global event, with EAX = the answer and
 * EDX = the reference data, as after a box the user closed. CF clear and
 * EAX = the message's handle; CF set when no slot is free. */
#define SH_MSGS 16
static struct sh_msg { u32 cb, ref, answer, vm; } sh_msgs[SH_MSGS];
static u32 sh_msg_done_proc;

static void sh_msg_done(struct sregs *f)
{
    struct sh_msg *m = (struct sh_msg *)f->edx;
    if (m < sh_msgs || m >= sh_msgs + SH_MSGS || !m->cb)
        return;
    struct cregs r = { m->answer, m->vm, 0, m->ref, 0, 0, 0 };
    u32 cb = m->cb;
    m->cb = 0;
    vmm_call(cb, &r);
}

static void sh_message(struct sregs *f)
{
    struct sh_msg *m = NULL;
    sh_log(f->ecx, f->edi);
    for (u32 i = 0; i < SH_MSGS && !m; i++)
        if (!sh_msgs[i].cb)
            m = &sh_msgs[i];
    if (!f->esi) {                      /* nobody to tell: nothing kept */
        f->eax = (u32)&sh_msgs[0];
        f->eflags &= ~EFL_CF;
        return;
    }
    if (!m) {
        f->eflags |= EFL_CF;
        return;
    }
    m->cb = f->esi;
    m->ref = f->edx;
    m->vm = f->ebx;
    m->answer = sh_answer(f->eax);
    if (!vmmev_global_event(sh_msg_done_proc, (u32)m)) {
        m->cb = 0;
        f->eflags |= EFL_CF;
        return;
    }
    f->eax = (u32)m;
    f->eflags &= ~EFL_CF;
}

static void sh_vminfo(struct sregs *f) { f->eax = 0; f->ecx = 0; f->eflags &= ~EFL_CF; }
static void sh_ok(struct sregs *f) { f->eflags &= ~EFL_CF; }

static u32 sh_zero(void) { return 0; }
static void sh_void(void) {}

/* hooks are kept as handles; no broadcast reaches ring 0 */
static u32 sh_hooks;
static u32 sh_hook(u32 fn, u32 ref, u32 order)
{
    (void)ref; (void)order;
    return fn ? ++sh_hooks : 0;
}

struct ddb shell_ddb = { .req_device = 0x17, .name = "SHELL   " };
static u32 shell_tab[28];

/* ---------------------------------------------------------------- VWIN32 */

/* A ring-0 event handle is what KERNEL32's OpenVxDHandle gives: the flat
 * address of the event object, which starts with three bytes: type (6,
 * an event), manual reset, signalled. Waiters in KERNEL32 look at the
 * signalled byte when they run: setting it from ring 0 wakes every
 * waiting Win32 thread so that they look. */
#define EV_TYPE 6

static u8 *event_of(u32 h)
{
    if (!h || h >= 0xC0000000u || mm_lin_to_phys(h) == ~0u || mm_lin_to_phys(h + 2) == ~0u)
        return NULL;
    u8 *e = (u8 *)h;
    return e[0] == EV_TYPE ? e : NULL;
}

/* for NTOSKRNL: an overlapped request's event, set when the request ends */
int vwin32_event_set(u32 h)
{
    u8 *e = event_of(h);
    if (!e)
        return 0;
    e[2] = 1;
    dpmi_wake_all();
    return 1;
}

static void w32_version(struct sregs *f) { f->eax = 0x0400; f->eflags &= ~EFL_CF; }

static void w32_set_event(struct sregs *f)
{
    u8 *e = event_of(f->eax);
    if (e) {
        e[2] = 1;
        dpmi_wake_all();            /* KERNEL32's blocked waits look again */
    }
    f->eax = e != NULL;
}

static void w32_reset_event(struct sregs *f)
{
    u8 *e = event_of(f->eax);
    if (e)
        e[2] = 0;
    f->eax = e != NULL;
}

/* the event of an OVERLAPPED's Internal field (EBX) */
static void w32_dioc_done(struct sregs *f)
{
    u8 *e = event_of(f->ebx);
    if (e) {
        e[2] = 1;
        dpmi_wake_all();
    }
}

/* the handle belongs to the Win32 handle it came from; nothing to free */
static void w32_close(struct sregs *f) { f->eax = event_of(f->eax) != NULL; }

/* one identity per VM (our choice: processes are KERNEL32's, ring 3) */
static void w32_process(struct sregs *f) { f->eax = vmm_handle(vm_cur); }

/* _VWIN32_WaitSingleObject and WaitMultipleObjects on ring-0 event
 * handles. In a callback at application time the other threads run
 * meanwhile. Elsewhere the caller keeps the processor, as in
 * Wait_Semaphore: an interrupt or an event of the VMM's signals the
 * object, and a wait without end that nothing ends gives up after 30 s
 * (our choice). There are no ring-3 APCs, so an alertable wait is one
 * like any other. */
#define WAIT_TIMEOUT 0x102u
#define WAIT_FAILED 0xFFFFFFFFu
#define WAIT_GIVE_UP_MS 30000u
#define WAIT_MAX 64u

static u32 wait_events(const u32 *h, u32 n, int all, u32 ms)
{
    u32 start = vtd_ms();
    if (!n || n > WAIT_MAX)
        return WAIT_FAILED;
    for (u32 i = 0; i < n; i++)
        if (!event_of(h[i]))
            return WAIT_FAILED;
    for (;;) {
        u32 set = 0, first = n;
        for (u32 i = 0; i < n; i++)
            if (event_of(h[i]) && event_of(h[i])[2]) {
                set++;
                if (first == n)
                    first = i;
            }
        if (all ? set == n : set != 0) {
            for (u32 i = 0; i < n; i++) {
                u8 *e = event_of(h[i]);
                if (e && !e[1] && (all || i == first))
                    e[2] = 0;           /* one waiter takes an automatic event */
            }
            return all ? 0 : first;
        }
        u32 gone = vtd_ms() - start;
        if (gone >= ms && ms != ~0u)
            return WAIT_TIMEOUT;
        if (appy_sleep(ms - gone < 10 ? ms - gone : 10))
            continue;
        if (gone > WAIT_GIVE_UP_MS) {
            kprintf("vwin32: a wait for event %x that nothing signals\n", h[0]);
            return WAIT_FAILED;
        }
        u32 fl;
        vm_tick_waits();
        __asm__ volatile("pushfl; popl %0; sti; hlt; cli" : "=r"(fl) :: "memory");
        vmmev_run_blocked();            /* what signals it may be an event */
        if (fl & EFL_IF)
            __asm__ volatile("sti");
    }
}

/* EBX = handle, EDX = ms */
static void w32_wait(struct sregs *f) { f->eax = wait_events(&f->ebx, 1, 0, f->edx); }

/* ECX = how many, ESI = the handles, EDX = ms, AH nonzero: all of them */
static void w32_wait_multiple(struct sregs *f)
{
    f->eax = wait_events((const u32 *)f->esi, f->ecx, (f->eax >> 8 & 0xFF) != 0, f->edx);
}

/* VWIN32_SysErrorBox: EBX -> VSEB. In a callback at application time the
 * box waits for the user. Elsewhere nothing of ring 3 can run before the
 * VxD returns: the box comes up later, and the answer is its default
 * button at once (our choice). */
struct vseb { u32 resp; u16 b[3]; const char *caption, *text; } __attribute__((packed));

static void w32_error_box(struct sregs *f)
{
    struct vseb *s = (struct vseb *)f->ebx;
    u16 b[3] = { s->b[0], s->b[1], s->b[2] };
    sh_log((u32)s->text, (u32)s->caption);
    int r = appy_error_box(b, s->caption, s->text);
    if (r < 0)
        r = b[1] & 0x8000 ? 2 : b[0] & 0x8000 ? 3 : 1;
    f->eax = s->resp = (u32)r;
}

struct ddb vwin32_ddb = { .req_device = 0x2A, .name = "VWIN32  " };
static u32 vwin32_tab[29];

/* ------------------------------------------------------------------ VTD */

#define PIT_HZ 1193182u

static void vtd_version(struct sregs *f)
{
    f->eax = 0x0400;
    f->ebx = 1;                         /* fastest period, ms */
    f->ecx = 54;                        /* slowest */
    f->eflags &= ~EFL_CF;
}

static void vtd_period(struct sregs *f)
{
    f->eax = (vtd_period_counts() * 1000u + PIT_HZ / 2) / PIT_HZ;
    if (!f->eax)
        f->eax = 1;
    f->eflags &= ~EFL_CF;
}

/* VTD_Begin_Min_Int_Period / VTD_End_Min_Int_Period: EAX = ms. Between
 * the two the VMM's time-outs are at least that exact. They are exact to
 * 5 ms anyway (vtd_arm), so only less makes the PIT faster (vtd_recalc). */
#define MIN_INT_MS 54                   /* what SE takes */
#define TIMEOUT_MS 5
u32 vxd_period;                         /* the shortest asked for, in PIT counts */
static u16 min_int[MIN_INT_MS + 1];     /* how many ask for each */

static void min_int_changed(void)
{
    u32 ms = 1;
    while (ms < TIMEOUT_MS && !min_int[ms])
        ms++;
    vxd_period = ms < TIMEOUT_MS ? ms * PIT_HZ / 1000 : 0;
    vtd_recalc();
}

static void vtd_begin_min(struct sregs *f)
{
    u32 ms = f->eax;
    int ok = ms >= 1 && ms <= MIN_INT_MS && min_int[ms] != 0xFFFF;
    if (ok) {
        min_int[ms]++;
        min_int_changed();
    }
    SETF(f, 1u, !ok);
}

static void vtd_end_min(struct sregs *f)
{
    u32 ms = f->eax;
    int ok = ms >= 1 && ms <= MIN_INT_MS;
    if (ok && min_int[ms]) {            /* one too many is no error (SE) */
        min_int[ms]--;
        min_int_changed();
    }
    SETF(f, 1u, !ok);
}

static void vtd_real_time(struct sregs *f)
{
    u64 c = vtd_counts();               /* PIT counts: 0.838 us */
    f->eax = (u32)c;
    f->edx = (u32)(c >> 32);
}

/* VTD_Delay: ECX = microseconds; waits that long on the PIT count and
 * returns ECX as it was. A wait over 100 ms is cut to 100 ms (our
 * choice: one caller is seen passing its count in EAX, with ECX left
 * from elsewhere). */
static void vtd_delay(struct sregs *f)
{
    u32 us = f->ecx > 100000 ? 100000 : f->ecx;
    u64 end = vtd_counts() + us + us / 5 + 1;    /* 1.193 counts a microsecond */
    while (vtd_counts() < end)
        __asm__ volatile("pause");
}

/* VTD_Disable_Trapping and Enable_Trapping (EBX = VM): between them a VM
 * may have the timer's ports for itself. The ports stay the kernel's (our
 * choice): what the VM reads and writes there works as before, a little
 * slower. The calls are counted, and an Enable too many does no harm. */
static u16 vtd_untrapped[MAX_VMS];
static void vtd_disable_trap(struct sregs *f)
{
    struct vm *v = vmm_vm_of(f->ebx);
    if (v)
        vtd_untrapped[v->id - 1]++;
}

static void vtd_enable_trap(struct sregs *f)
{
    struct vm *v = vmm_vm_of(f->ebx);
    if (v && vtd_untrapped[v->id - 1])
        vtd_untrapped[v->id - 1]--;
}

/* VTD_Get_Date_And_Time: EDX = days since 1980, EAX = ms since midnight */
static void vtd_date(struct sregs *f)
{
    u32 ms, s = kfs_clock_ms(&ms);
    f->edx = s / 86400;
    f->eax = s % 86400 * 1000 + ms;
}

struct ddb vtd_ddb = { .req_device = 0x05, .name = "VTD     " };
static u32 vtd_tab[11];

/* ------------------------------------------------------------------ VKD */

/* hot keys are accepted and never pressed: the desktop's keyboard is
 * ring 3's (kernel/input.c queues it for USER32) */
static u32 vkd_keys;
static void vkd_version(struct sregs *f) { f->eax = 0x0400; f->eflags &= ~EFL_CF; }
static void vkd_define(struct sregs *f) { f->eax = ++vkd_keys; f->eflags &= ~EFL_CF; }
static void vkd_remove(struct sregs *f) { f->eflags &= ~EFL_CF; }

/* VKD_Local_Enable_Hot_Key / VKD_Local_Disable_Hot_Key (EAX key, EBX
 * VM): no return value. A key of ours never fires in any VM, so there
 * is no per-VM state to change; an unknown handle is logged. */
static void vkd_local(struct sregs *f)
{
    if (!f->eax || f->eax > vkd_keys)
        kprintf("vkd: hot key %x is not one of ours\n", f->eax);
}

struct ddb vkd_ddb = { .req_device = 0x0D, .name = "VKD     " };
static u32 vkd_tab[21];

/* ------------------------------------------------------------------ VMD */

/* The virtual mouse device (0Ch). Display VxDs ask who has the mouse and
 * how it is connected. The mouse is the kernel's PS/2 driver (input.c):
 * the VM with the focus gets it, on IRQ 12. */
#define VMD_TYPE_PS2 4

static void vmd_version(struct sregs *f) { f->eax = 0x0400; f->eflags &= ~EFL_CF; }

/* VMD_Get_Mouse_Owner: EBX = the VM that gets mouse input */
static void vmd_owner(struct sregs *f) { f->ebx = vmm_handle(vm_focus); }

/* VMD_Get_Mouse_Data: AL = IRQ, AH = mouse type, ECX = 0 (not a
 * BallPoint), DH = buttons, DL = serial port (0). All 0 without a mouse
 * (our choice). */
static void vmd_data(struct sregs *f)
{
    int on = input_mouse_on();
    f->eax = (f->eax & 0xFFFF0000u) | (on ? (VMD_TYPE_PS2 << 8) | 12 : 0);
    f->ecx = 0;
    f->edx = (f->edx & 0xFFFF0000u) | (on ? 3 << 8 : 0);
}

struct ddb vmd_ddb = { .req_device = 0x0C, .name = "VMOUSE  " };
static u32 vmd_tab[12];

/* ---------------------------------------------------------------- DDRAW */

/* Display VxDs and AGP miniports ask the DirectDraw device for write
 * combining on their frame buffer: service 0 tells them it is there,
 * service 1 (C: PHYSICAL_ADDRESS low, high, length, MEMORY_CACHING_TYPE)
 * sets the caching of a physical range and returns an NTSTATUS. Write
 * combining (MmWriteCombined 2, MmUSWCCached 5) takes a free variable
 * MTRR; the other types keep what the range has (device memory is
 * uncached, RAM write-back), as NTKERN's service 10 does. */
#define STATUS_SUCCESS 0u
#define STATUS_UNSUCCESSFUL 0xC0000001u
#define STATUS_NOT_SUPPORTED 0xC00000BBu
#define STATUS_INVALID_PARAMETER 0xC000000Du

static int dd_wc_enabled(void)
{
    const char *s = vmm_getenv("W98RW_DDRAW_WC");
    return !(s && s[0] == '0' && !s[1]);
}

/* Service 0 is the mini-VDD's probe for physical write combining.
 * Keep the entry points linkable on older CPUs. Some callers check
 * carry, others check AX, before deciding whether to call service 1. */
static void dd_version(struct sregs *f)
{
    if (dd_wc_enabled() && kdrv_has_wc_ranges()) {
        f->eax = 0x0101;            /* Windows 98 SE's DDRAW.VXD on a Pentium II */
        f->eflags &= ~EFL_CF;
    } else {
        f->eax = 0;
        f->eflags |= EFL_CF;
    }
    if (vmm_trace)
        kprintf("ddraw: physical write combining %s\n", f->eax ? "supported" : "unavailable");
}

/* The service pops its 16 bytes of arguments (Windows 98 SE, DIOCTEST
 * code 5): ATIR3.VXD relies on it, the C callers that pop as well
 * restore ESP from their frame. */
static u32 __attribute__((stdcall)) dd_cache_type(u32 lo, u32 hi, u32 len, u32 type)
{
    if (hi)
        return STATUS_NOT_SUPPORTED;    /* above 4 GB, as SE */
    if (!len || len - 1 > ~lo || type > 5)
        return STATUS_INVALID_PARAMETER;
    if (type == 2 || type == 5)
        return dd_wc_enabled() && kdrv_cache_range(lo, len, 1) ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL;
    return STATUS_SUCCESS;
}

struct ddb ddraw_ddb = { .req_device = 0x4A, .name = "DDRAW   " };
static u32 ddraw_tab[4];

/* --------------------------------------------------- DirectSound (357Eh)
 *
 * A sound VxD with a DirectSound HAL hands its IDsDriver object to the
 * DirectSound device when its card starts and takes it back when the card
 * stops: service 1 DSOUND_RegisterDeviceDriver(pIDsDriver, dwFlags) and
 * service 2 DSOUND_DeregisterDeviceDriver(pIDsDriver, dwFlags), C calls
 * that return an HRESULT (docs/cleanroom/vxd-services.md §20). The device
 * keeps the objects for DirectSound; it calls none of their methods here.
 * Service 0, Get_Version, is not linked by any pack VxD but is answered as
 * every device's is. */
#define DS_OK 0u
#define DSERR_ALLOCATED 0x8878000Au
#define DSERR_INVALIDPARAM 0x80070057u
#define DSERR_OUTOFMEMORY 0x8007000Eu
#define DS_DRIVERS 8

static struct { u32 drv, flags; } ds_drivers[DS_DRIVERS];

static void ds_version(struct sregs *f)
{
    f->eax = 0x0400;
    f->eflags &= ~EFL_CF;
}

static u32 ds_register(u32 drv, u32 flags)
{
    u32 r = DSERR_INVALIDPARAM;
    if (drv) {
        int i, free = -1;
        for (i = 0; i < DS_DRIVERS && ds_drivers[i].drv != drv; i++)
            if (free < 0 && !ds_drivers[i].drv)
                free = i;
        if (i == DS_DRIVERS && free >= 0) {
            ds_drivers[free].drv = drv;
            ds_drivers[free].flags = flags;
            r = DS_OK;
        } else if (i == DS_DRIVERS) {
            r = DSERR_OUTOFMEMORY;
        }
    }
    kprintf("dsound: register driver %x flags %x: %x\n", drv, flags, r);
    return r;
}

static u32 ds_deregister(u32 drv, u32 flags)
{
    u32 r = DSERR_INVALIDPARAM;
    for (int i = 0; drv && i < DS_DRIVERS; i++)
        if (ds_drivers[i].drv == drv) {
            if (dsound_in_use(drv))
                return DSERR_ALLOCATED;  /* the primary is still mapped */
            ds_drivers[i].drv = 0;
            r = DS_OK;
        }
    kprintf("dsound: deregister driver %x flags %x: %x\n", drv, flags, r);
    return r;
}

/* The n-th registered IDsDriver (ring-0 address), 0 past the end. */
u32 dsound_vxd_driver(int n, u32 *flags)
{
    for (int i = 0; i < DS_DRIVERS; i++)
        if (ds_drivers[i].drv && n-- == 0) {
            if (flags)
                *flags = ds_drivers[i].flags;
            return ds_drivers[i].drv;
        }
    return 0;
}

struct ddb dsound_ddb = { .req_device = 0x357E, .name = "DSOUND  " };
static u32 dsound_tab[4];

/* ------------------------------------------------------------- tables */

void vxdsys_services(void)
{
    static const struct builtin_svc shell[] = {
        { 0x00, sh_version },
        { 0x01, sh_contention },
        { 0x03, sh_sysmodal },
        { 0x04, sh_message },
        { 0x05, sh_vminfo },
        { 0x0C, sh_ok },                /* SHELL_Update_User_Activity */
    };
    sh_msg_done_proc = vmm_thunk(0x177FFE, sh_msg_done);
    vmm_builtin(&shell_ddb, shell_tab, sizeof shell_tab / 4, shell, sizeof shell / sizeof shell[0]);
    appy_init();
    TAB_FN(shell_tab, 0x06, appy_post);         /* _SHELL_PostMessage */
    TAB_FN(shell_tab, 0x07, appy_execute);      /* _SHELL_ShellExecute */
    TAB_FN(shell_tab, 0x0D, appy_available);    /* _SHELL_QueryAppyTimeAvailable */
    TAB_FN(shell_tab, 0x0E, appy_call);         /* _SHELL_CallAtAppyTime */
    TAB_FN(shell_tab, 0x0F, appy_cancel);       /* _SHELL_CancelAppyTimeEvent */
    TAB_FN(shell_tab, 0x10, sh_zero);   /* _SHELL_BroadcastSystemMessage */
    TAB_FN(shell_tab, 0x11, sh_hook);   /* _SHELL_HookSystemBroadcast */
    TAB_FN(shell_tab, 0x12, sh_void);   /* _SHELL_UnhookSystemBroadcast */
    TAB_FN(shell_tab, 0x13, appy_local_alloc);  /* _SHELL_LocalAllocEx */
    TAB_FN(shell_tab, 0x14, appy_local_free);   /* _SHELL_LocalFree */
    TAB_FN(shell_tab, 0x15, appy_load);         /* _SHELL_LoadLibrary */
    TAB_FN(shell_tab, 0x16, appy_free);         /* _SHELL_FreeLibrary */
    TAB_FN(shell_tab, 0x17, appy_proc);         /* _SHELL_GetProcAddress */
    TAB_FN(shell_tab, 0x18, appy_call_dll);     /* _SHELL_CallDll */

    static const struct builtin_svc vwin32[] = {
        { 0x00, w32_version },
        { 0x01, w32_dioc_done },
        { 0x0D, w32_process },
        { 0x0E, w32_set_event },
        { 0x10, w32_reset_event },
        { 0x11, w32_wait },
        { 0x12, w32_wait_multiple },
        { 0x14, w32_close },
        { 0x1A, w32_error_box },
    };
    vmm_builtin(&vwin32_ddb, vwin32_tab, sizeof vwin32_tab / 4, vwin32, sizeof vwin32 / sizeof vwin32[0]);
    TAB_FN(vwin32_tab, 0x02, sh_void);  /* _VWIN32_QueueUserApc: no ring-3 APCs (our choice) */

    static const struct builtin_svc vtd[] = {
        { 0x00, vtd_version },
        { 0x02, vtd_period },
        { 0x03, vtd_begin_min },
        { 0x04, vtd_end_min },
        { 0x05, vtd_disable_trap },
        { 0x06, vtd_enable_trap },
        { 0x07, vtd_real_time },
        { 0x08, vtd_date },
        { 0x0A, vtd_delay },
    };
    vmm_builtin(&vtd_ddb, vtd_tab, sizeof vtd_tab / 4, vtd, sizeof vtd / sizeof vtd[0]);

    static const struct builtin_svc vkd[] = {
        { 0x00, vkd_version },
        { 0x01, vkd_define },
        { 0x02, vkd_remove },
        { 0x03, vkd_local },            /* VKD_Local_Enable_Hot_Key */
        { 0x04, vkd_local },            /* VKD_Local_Disable_Hot_Key */
    };
    vmm_builtin(&vkd_ddb, vkd_tab, sizeof vkd_tab / 4, vkd, sizeof vkd / sizeof vkd[0]);

    static const struct builtin_svc vmd[] = {
        { 0x00, vmd_version },
        { 0x02, vmd_owner },
        { 0x07, vmd_data },
    };
    vmm_builtin(&vmd_ddb, vmd_tab, sizeof vmd_tab / 4, vmd, sizeof vmd / sizeof vmd[0]);

    static const struct builtin_svc ddraw[] = {
        { 0x00, dd_version },
    };
    vmm_builtin(&ddraw_ddb, ddraw_tab, sizeof ddraw_tab / 4, ddraw, sizeof ddraw / sizeof ddraw[0]);
    TAB_FN(ddraw_tab, 0x01, dd_cache_type);

    static const struct builtin_svc dsound[] = {
        { 0x00, ds_version },
    };
    vmm_builtin(&dsound_ddb, dsound_tab, sizeof dsound_tab / 4, dsound, sizeof dsound / sizeof dsound[0]);
    TAB_FN(dsound_tab, 0x01, ds_register);
    TAB_FN(dsound_tab, 0x02, ds_deregister);
}
