/* SPDX-License-Identifier: GPL-2.0-or-later
 * The C part of SVCTEST.VXD (vxd.asm): calls the services and writes
 * what they answered to port 0E9h, addresses only as "there or not", so
 * that the lines of win98rw and of Windows 98 SE can be compared.
 * On win98rw the checks marked OK()/BAD count; the last line of the V86
 * part is "SVCTEST: PASS" or FAIL. */
#define LINE_FILE "svctest.c"
#include "svc.h"

#define R(n) void n(struct regs *);
R(Install_IO_Handler) R(Remove_IO_Handler) R(Install_Mult_IO_Handlers) R(Remove_Mult_IO_Handlers)
R(Get_Fault_Hook_Addrs) R(Hook_V86_Fault) R(Hook_PM_Fault) R(Hook_VMM_Fault)
R(Unhook_V86_Fault) R(Unhook_PM_Fault) R(Unhook_VMM_Fault)
R(Get_NMI_Handler_Addr) R(Set_NMI_Handler_Addr) R(Hook_NMI_Event) R(Unhook_NMI_Event)
R(Hook_Invalid_Page_Fault) R(Unhook_Invalid_Page_Fault)
R(Get_Time_Slice_Priority) R(Set_Time_Slice_Priority) R(Get_Time_Slice_Info) R(Adjust_Execution_Time)
R(Release_Time_Slice) R(Wake_Up_VM) R(Call_When_Idle) R(Cancel_Call_When_Idle)
R(Hook_V86_Page) R(Unhook_V86_Page) R(Get_Cur_VM_Handle) R(Get_Sys_VM_Handle) R(Get_Cur_Thread_Handle)
R(Set_Async_Time_Out) R(Set_VM_Time_Out) R(Schedule_Global_Event) R(VTD_Get_Real_Time)
R(Suspend_VM) R(Resume_VM) R(Set_Global_Time_Out) R(OpenFile) R(Build_Int_Stack_Frame)
R(Begin_Nest_V86_Exec) R(Resume_Exec) R(End_Nest_Exec)
void _EnterMustComplete(void);
void _LeaveMustComplete(void);
u32 _GetThreadTerminationStatus(u32 thread);
u32 _MapIntoV86(u32 h, u32 vm, u32 page, u32 n, u32 off, u32 flags);
u32 _ModifyPageBits(u32 vm, u32 page, u32 n, u32 and, u32 or, u32 type, u32 flags);
u32 _PageDiscardPages(u32 page, u32 vm, u32 n, u32 flags);
u32 _GetNulPageHandle(void);
u32 _Assign_Device_V86_Pages(u32 page, u32 n, u32 vm, u32 flags);
u32 _DeAssign_Device_V86_Pages(u32 page, u32 n, u32 vm, u32 flags);
u32 _Get_Device_V86_Pages_Array(u32 vm, void *buf, u32 flags);
u32 _PageAllocate(u32 n, u32 type, u32 vm, u32 align, u32 minp, u32 maxp, u32 *phys, u32 flags);
u32 _PageFree(u32 h, u32 flags);
u32 _PageReserve(u32 page, u32 n, u32 flags);
u32 _PageCommit(u32 page, u32 n, u32 hpd, u32 data, u32 flags);
u32 _CopyPageTable(u32 page, u32 n, u32 *buf, u32 flags);

extern char io_a[], io_b[], ipf_one[], ipf_two[], nmi_event[], idle_one[], idle_two[], page_hook[],
    resume_later[], sti_async[], sti_global[], sti_vm[], sti_event[],
    ud_one[], ud_two[], v86_ud[], v86_gp[], pm_ud[], plain[], nmi_handler[], ud_addr[];
extern u32 ud_one_prev, ud_two_prev, v86_ud_prev, v86_gp_prev, nmi_old;
u32 try_ud(void);
void raise_nmi(void);
void close_file(u32 handle);
u32 debug_flags(u32 flags, u32 *eax);
u32 _MapPhysToLinear(u32 phys, u32 bytes, u32 flags);

#define PR_SYSTEM 0x80080000u
#define PC_WRITEABLE 0x00020000u
#define PC_USER 0x00040000u
#define PC_FIXED 0x8u
#define PD_ZEROINIT 1u
#define PD_FIXEDZERO 3u
#define PAGEDISCARD 0x10000u
#define PAGEZEROINIT 1u
#define PG_HOOKED 7u

static u32 cur_vm(void) { struct regs r = {0}; Get_Cur_VM_Handle(&r); return r.ebx; }
static u32 sys_vm(void) { struct regs r = {0}; Get_Sys_VM_Handle(&r); return r.ebx; }
static u32 cur_thread(void) { struct regs r = {0}; Get_Cur_Thread_Handle(&r); return r.edi; }

/* ------------------------------------------------------------- faults */

static void fault_masks(const char *s)
{
    u32 v = 0, p = 0, k = 0;
    for (u32 i = 0; i < 32; i++) {
        struct regs r = { .eax = i };
        if (i == 2)
            continue;
        Get_Fault_Hook_Addrs(&r);
        if (CF(r))
            continue;
        v |= (r.edx != 0) << i;
        p |= (r.esi != 0) << i;
        k |= (r.edi != 0) << i;
    }
    line(s, 3, v, p, k);
}

static u32 cf_of_get(u32 n) { struct regs r = { .eax = n }; Get_Fault_Hook_Addrs(&r); return CF(r); }

static u32 ud_order, ud_eip_at, ud_ebx, ud_chain;
static u32 frame[12];

/* EBP is the VMM's own fault frame, not client registers: find our EIP */
static u32 ud_skip(struct regs *r)
{
    u32 *f = (u32 *)r->ebp;
    ud_ebx = r->ebx;
    for (int i = -4; i < 24; i++)
        if (f[i] == (u32)ud_addr) {
            ud_eip_at = (u32)i;
            for (int k = 0; k < 12; k++)
                frame[k] = f[k];
            f[i] += 2;
            return 0;
        }
    ud_eip_at = 99;
    line("frame without our EIP", 14, r->ebp, ud_addr, f[0], f[1], f[2], f[3], f[4], f[5], f[6], f[7], f[8], f[9], f[10], f[11]);
    return 1;
}
u32 c_ud_one(struct regs *r) { ud_order = ud_order << 4 | 1; return ud_skip(r); }
u32 c_ud_two(struct regs *r) { ud_order = ud_order << 4 | 2; return ud_chain ? 1 : ud_skip(r); }

static struct regs hook(void (*svc)(struct regs *), u32 n, const char *proc)
{
    struct regs r = { .eax = n, .esi = (u32)proc };
    svc(&r);
    return r;
}

static void vmm_fault_tests(void)
{
    struct regs a = { .eax = 6 }, r;
    Get_Fault_Hook_Addrs(&a);
    r = hook(Hook_VMM_Fault, 2, ud_one);
    line("Hook_VMM_Fault 2, 50h: CF", 2, CF(r), CF(hook(Hook_VMM_Fault, 0x50, ud_one)));
    WANT(CF(r));
    r = hook(Hook_VMM_Fault, 6, ud_one);
    line("Hook_VMM_Fault 6: CF, ESI there, variable there, ESI = Get's", 4, CF(r), r.esi != 0, ud_one_prev != 0, r.esi == a.edi);
    WANT(!CF(r) && ud_one_prev);
    r = hook(Hook_VMM_Fault, 6, ud_two);
    line("second: CF, ESI = first, variable = first", 3, CF(r), r.esi == (u32)ud_one, ud_two_prev == (u32)ud_one);
    WANT(!CF(r) && r.esi == (u32)ud_one && ud_two_prev == (u32)ud_one);
    ud_chain = 1;
    ud_order = 0;
    try_ud();
    line("ring 0 fault 6: order, EIP at dword, EBX = VM", 3, ud_order, ud_eip_at, ud_ebx == cur_vm());
    WANT(ud_order == 0x21);
    r = hook(Unhook_VMM_Fault, 6, plain);
    line("Unhook_VMM_Fault not a hook procedure: CF", 1, CF(r));
    WANT(CF(r));
    r = hook(Unhook_VMM_Fault, 0x50, ud_one);
    line("Unhook_VMM_Fault 50h: CF", 1, CF(r));
    r = hook(Unhook_VMM_Fault, 6, ud_one);  /* the older of the two */
    line("Unhook_VMM_Fault first: CF, second's variable = Get's before", 2, CF(r), ud_two_prev == a.edi);
    r = hook(Unhook_VMM_Fault, 6, ud_one);
    line("again: CF", 1, CF(r));
    WANT(CF(r));
    ud_chain = 0;
    ud_order = 0;
    try_ud();
    line("ring 0 fault 6: order", 1, ud_order);
    WANT(ud_order == 2);
    r = hook(Unhook_VMM_Fault, 6, ud_two);
    struct regs b = { .eax = 6 };
    Get_Fault_Hook_Addrs(&b);
    line("Unhook_VMM_Fault second: CF, Get as before", 2, CF(r), a.edi == b.edi);
    WANT(!CF(r));
}

/* ------------------------------------------------ invalid page faults */

static u32 ipf_order, ipf_page, ipf_at[5], ipf_vm, ipf_if;
static u32 ipf_note(struct regs *r, u32 n)
{
    u32 fl;
    __asm__ volatile("pushfl; popl %0" : "=r"(fl));
    ipf_order = ipf_order << 4 | n;
    ipf_if = fl >> 9 & 1;
    ipf_vm = r->ebx;
    for (int i = 0; i < 5; i++)
        ipf_at[i] = ((u32 *)r->edi)[i];
    return ipf_at[0] >> 12 == ipf_page;
}
u32 c_ipf_one(struct regs *r)
{
    if (!ipf_note(r, 1))
        return 1;
    return !_PageCommit(ipf_page, 1, PD_ZEROINIT, 0, PC_WRITEABLE);
}
u32 c_ipf_two(struct regs *r) { ipf_note(r, 2); return 1; }

static void ipf_tests(void)
{
    struct regs r = { .esi = (u32)ipf_one }, s = { .esi = (u32)ipf_two };
    u32 lin = _PageReserve(PR_SYSTEM, 2, 0);
    ipf_page = lin >> 12;
    Hook_Invalid_Page_Fault(&r);
    Hook_Invalid_Page_Fault(&s);
    line("Hook_Invalid_Page_Fault twice: CF", 2, CF(r), CF(s));
    WANT(!CF(r) && !CF(s));
    volatile u32 *p = (volatile u32 *)(lin + 0x24);
    u32 v = *p;
    line("page fault: order, value", 2, ipf_order, v);
    line("IPF_Data: address, page, PTE, faulting VM = current, flags; EBX = VM, IF", 7, ipf_at[0] == lin + 0x24,
         ipf_at[1] == lin >> 12, ipf_at[2], ipf_at[3] == cur_vm(), ipf_at[4], ipf_vm == cur_vm(), ipf_if);
    WANT((ipf_order == 0x21 || ipf_order == 1) && !v && ipf_at[0] == lin + 0x24);
    r.esi = (u32)ipf_one;
    s.esi = (u32)ipf_two;
    Unhook_Invalid_Page_Fault(&r);
    Unhook_Invalid_Page_Fault(&s);
    line("Unhook_Invalid_Page_Fault: CF", 2, CF(r), CF(s));
    WANT(!CF(r) && !CF(s));
    r.esi = (u32)ipf_one;
    Unhook_Invalid_Page_Fault(&r);
    line("again: CF", 1, CF(r));
    WANT(CF(r));
    _PageFree(lin, 0);
}

/* ----------------------------------------------------- discarded pages */

static void discard_one(const char *s, u32 pd, u32 cflags, u32 flags, u32 commit)
{
    u32 lin = _PageReserve(PR_SYSTEM, 1, 0), ret, v = 0;
    volatile u32 *p = (volatile u32 *)lin;
    if (commit) {
        WANT(_PageCommit(lin >> 12, 1, pd, 0, PC_WRITEABLE | cflags));
        *p = 0x12345678;
    }
    ret = _PageDiscardPages(lin >> 12, 0, 1, flags);
    if (commit)
        v = *p;
    line(s, 2, ret != 0, v);
    if (!commit)
        WANT(!ret);
    else if (cflags || !(flags & PAGEZEROINIT))
        WANT(ret && (cflags ? v == 0x12345678 : 1));
    else
        WANT(ret && !v);
    _PageFree(lin, 0);
}

static void discard_tests(void)
{
    discard_one("_PageDiscardPages discard + zero: result, value", PD_ZEROINIT, 0, PAGEDISCARD | PAGEZEROINIT, 1);
    discard_one("_PageDiscardPages not accessed only", PD_ZEROINIT, 0, 0, 1);
    discard_one("_PageDiscardPages fixed page", PD_FIXEDZERO, PC_FIXED, PAGEDISCARD | PAGEZEROINIT, 1);
    discard_one("_PageDiscardPages not committed", 0, 0, PAGEDISCARD, 0);
}

/* ------------------------------------------------------ I/O handlers */

#pragma pack(push, 1)
struct io_table { u16 n; struct { u16 port; const char *proc; } e[3]; };
#pragma pack(pop)
static const struct io_table io_good = { 3, { { 0x2C0, io_a }, { 0x2C1, io_b }, { 0x2C3, io_a } } };
static const struct io_table io_clash = { 3, { { 0x2C5, io_a }, { 0x2C1, io_a }, { 0x2C6, io_a } } };
static u32 io_calls;
u32 c_io_a(struct regs *r)
{
    io_calls += 1;
    if (!(r->ecx & 4))
        r->eax = (r->eax & ~0xFFu) | (0x50 + (r->edx & 15));
    return 0;
}
u32 c_io_b(struct regs *r)
{
    io_calls += 0x100;
    if (!(r->ecx & 4))
        r->eax = (r->eax & ~0xFFu) | 0xB1;
    return 0;
}

static u32 port_free(u32 port)
{
    struct regs r = { .edx = port, .esi = (u32)io_a };
    Install_IO_Handler(&r);
    if (CF(r))
        return 0;
    r.edx = port;
    Remove_IO_Handler(&r);
    return 1;
}

static void io_tests(void)
{
    struct regs r = { .edi = (u32)&io_good, .edx = 0x1234 };
    Install_Mult_IO_Handlers(&r);
    line("Install_Mult_IO_Handlers: CF, EDX, EDI kept", 3, CF(r), r.edx, r.edi == (u32)&io_good);
    WANT(!CF(r) && r.edi == (u32)&io_good);
    r.edi = (u32)&io_clash;
    r.edx = 0x1234;
    Install_Mult_IO_Handlers(&r);
    line("clash on 2C1h: CF, EDX", 2, CF(r), r.edx);
    WANT(CF(r) && r.edx == 0x2C1);
    u32 a = port_free(0x2C5), b = port_free(0x2C6);
    line("then 2C5h, 2C6h free", 2, a, b);
    WANT(b);
    r.edx = 0x2C5;
    Remove_IO_Handler(&r);
}

/* --------------------------------------------------------- time slices */

static u32 idle1, idle2, idle_first, idle_vm;
u32 c_idle_one(struct regs *r) { idle1++; idle_first |= !idle2; idle_vm = r->ebx == sys_vm(); return 0; }
u32 c_idle_two(struct regs *r) { (void)r; idle2++; return idle2 % 4 != 0; }

static struct regs slice(const char *s, u32 vm)
{
    struct regs r = { .ebx = vm };
    Get_Time_Slice_Priority(&r);
    line(s, 5, r.eax, r.ecx, r.edx, r.esi, *(u32 *)vm);
    return r;
}

static void slice_info(const char *s)
{
    struct regs r = {0};
    Get_Time_Slice_Info(&r);
    line(s, 3, r.eax, r.ebx == cur_vm(), r.ecx);
    WANT(r.eax && r.ebx == cur_vm() && r.ecx <= r.eax);
}

static void set_slice(const char *s, u32 vm, u32 fl)
{
    struct regs r = { .ebx = vm, .eax = fl, .ecx = 100, .edx = 50 }, q = { .ebx = vm };
    Set_Time_Slice_Priority(&r);
    Get_Time_Slice_Priority(&q);
    line(s, 3, CF(r), q.eax, *(u32 *)vm & 0x203);
    if (fl != 3)
        WANT(!CF(r) && q.eax == (fl & ~1u));
}

/* ---------------------------------------------------------- V86 pages */

static u32 arr[9], free_page;

static void pages_array(const char *s, u32 vm)
{
    for (int i = 0; i < 9; i++)
        arr[i] = 0;
    u32 ok = _Get_Device_V86_Pages_Array(vm, arr, 0);
    line(s, 10, ok != 0, arr[0], arr[1], arr[2], arr[3], arr[4], arr[5], arr[6], arr[7], arr[8]);
    WANT(ok);
}
static int in_arr(u32 p) { return arr[p / 32] >> (p % 32) & 1; }

static u32 hook_cf(u32 page)
{
    struct regs r = { .eax = page, .esi = (u32)page_hook };
    Hook_V86_Page(&r);
    return CF(r);
}


static u32 page_h, page_calls, page_seen, page_vm;
u32 c_page_hook(struct regs *r)
{
    page_calls++;
    page_seen = r->eax;
    page_vm = r->ebx;
    if (!_MapIntoV86(page_h, r->ebx, r->eax, 1, 1, 0))
        line("_MapIntoV86 in the page hook failed", 0);
    return 0;
}

static void page_assign(void)
{
    u32 a = _Assign_Device_V86_Pages(free_page, 1, 0, 0), b = _Assign_Device_V86_Pages(free_page, 1, 0, 0);
    line("_Assign_Device_V86_Pages: first, again", 2, a != 0, b != 0);
    WANT(a && !b);
    line("... beyond 10Fh: result", 1, _Assign_Device_V86_Pages(0x10F, 2, 0, 0) != 0);
    u32 h = hook_cf(free_page), g = hook_cf(free_page);
    line("Hook_V86_Page: CF, again", 2, h, g);
    WANT(!h && g);
}

/* At Sys_Critical_Init, before Windows' V86MMGR takes what is left */
static void find_page(void)
{
    pages_array("global V86 pages at Sys_Critical_Init: result, bits", 0);
    for (u32 p = 0xD8; p < 0xF0 && !free_page; p++)
        if (!in_arr(p))
            free_page = p;
    for (u32 p = 0xCC; p < 0xD8 && !free_page; p++)
        if (!in_arr(p))
            free_page = p;
    line("a free page from D8h (or CCh) on", 1, free_page);
    WANT(free_page);
    if (free_page)
        page_assign();
}

/* ------------------------------------------------------ interrupts on */

/* A VxD that works with interrupts on: what of the VMM's may come in
 * between, and what its services make of the flag */
enum { S_ASYNC, S_GLOBAL, S_VM, S_EVENT };
static volatile u32 sti_ran[4];
u32 c_sti_async(struct regs *r) { (void)r; sti_ran[S_ASYNC]++; return 0; }
u32 c_sti_global(struct regs *r) { (void)r; sti_ran[S_GLOBAL]++; return 0; }
u32 c_sti_vm(struct regs *r) { (void)r; sti_ran[S_VM]++; return 0; }
u32 c_sti_event(struct regs *r) { (void)r; sti_ran[S_EVENT]++; return 0; }

static u32 int_flag(void)
{
    u32 fl;
    __asm__ volatile("pushfl; popl %0" : "=r"(fl));
    return fl >> 9 & 1;
}

static u32 counts(void) { struct regs r = {0}; VTD_Get_Real_Time(&r); return r.eax; }

static void sti_tests(void)
{
    struct regs a = { .eax = 20, .esi = (u32)sti_async }, g = { .eax = 20, .esi = (u32)sti_global };
    struct regs v = { .eax = 20, .ebx = sys_vm(), .esi = (u32)sti_vm }, e = { .esi = (u32)sti_event };
    u32 fl, pte = 0, on_c = 1, on_r = 1, t0;
    __asm__ volatile("pushfl; popl %0; cli" : "=r"(fl));
    Set_Async_Time_Out(&a);
    Set_Global_Time_Out(&g);
    Set_VM_Time_Out(&v);
    Schedule_Global_Event(&e);
    __asm__ volatile("sti");
    for (t0 = counts(); counts() - t0 < 1193182 / 5;) {     /* 200 ms */
        on_r &= int_flag();
        _CopyPageTable((u32)sti_tests >> 12, 1, &pte, 0);
        on_c &= int_flag();
    }
    __asm__ volatile("cli");
    line("200 ms with interrupts on: asynchronous, global, VM time-outs, event", 4, sti_ran[S_ASYNC],
         sti_ran[S_GLOBAL], sti_ran[S_VM], sti_ran[S_EVENT]);
    line("IF after a register service, a C one; its result", 3, on_r, on_c, pte & 1);
    WANT(sti_ran[S_ASYNC] == 1 && !sti_ran[S_GLOBAL] && !sti_ran[S_VM] && !sti_ran[S_EVENT]);
    WANT(on_r && on_c && (pte & 1));
    if (fl & 0x200)
        __asm__ volatile("sti");
}

/* -------------------------------------------------------------- others */

static u32 nmi_events, nmi_order;
u32 nmi_seen;
u32 c_nmi_event(struct regs *r) { nmi_order = nmi_seen; nmi_events++; WANT(r->ebx != 0); return 0; }

static void open_test(const char *s, const char *name)
{
    static char buf[260];
    for (int i = 0; i < 260; i++)
        buf[i] = 0;
    struct regs r = { .edx = (u32)name, .edi = (u32)buf };
    OpenFile(&r);
    if (!CF(r))
        close_file(r.eax);
    str("SVC OpenFile ");
    str(s);
    str(CF(r) ? ": CF 1 " : ": CF 0 ");
    str(CF(r) ? "" : buf);
    str("\r\n");
}

void crit_init(void);
void device_init(void);
void init_complete(void);
void api(u32 *client, u32 vm);

void crit_init(void)
{
    fault_masks("fault handlers at Sys_Critical_Init: V86, PM, VMM");
    line("Get_Fault_Hook_Addrs 2, 4Fh, 50h: CF", 3, cf_of_get(2), cf_of_get(0x4F), cf_of_get(0x50));
    find_page();
}

void device_init(void)
{
    struct regs r = {0};
    fault_masks("fault handlers at Device_Init: V86, PM, VMM");
    WANT(cf_of_get(2) && !cf_of_get(0x4F));
    vmm_fault_tests();
    ipf_tests();
    io_tests();
    slice("system VM's time slice: flags, foreground, background, CPU, CB_VM_Status", sys_vm());
    slice_info("Get_Time_Slice_Info: scheduled, current, idle");
    pages_array("global V86 pages at Device_Init: result, bits", 0);
    pages_array("system VM's V86 pages: result, bits", sys_vm());
    line("Hook_V86_Page 110h, A0h, B8h: CF", 3, hook_cf(0x110), hook_cf(0xA0), hook_cf(0xB8));
    r.esi = (u32)nmi_event;
    Hook_NMI_Event(&r);
    Get_NMI_Handler_Addr(&r);
    nmi_old = r.esi;
    line("Get_NMI_Handler_Addr: there", 1, r.esi != 0);
    WANT(r.esi);
    open_test("SYSTEM.INI", "SYSTEM.INI");
    open_test("NOSUCH.FIL", "NOSUCH.FIL");
    static const u32 dfs[] = { 0, 2, 0x10, 0x20, 0x40, 0x80 };
    for (u32 i = 0; i < sizeof dfs / sizeof dfs[0]; i++) {
        u32 eax = 0, off = debug_flags(dfs[i], &eax);
        line("_Debug_Flags_Service: flags, bytes taken off + CF, EAX", 3, dfs[i], off, eax);
        WANT(off == 0x104 && eax == 0x12345678);
    }
    /* the last page below 4 GiB - 1 MiB: no memory there on any test machine */
    u32 dev = _MapPhysToLinear(0xFFEFF000, 0x1000, 0), dpte = 0;
    _CopyPageTable(dev >> 12, 1, &dpte, 0);
    line("_MapPhysToLinear: system arena, its page's present, write, user bits", 2, dev >= 0xC0000000, dpte & 7);
    WANT(dev >= 0xC0000000 && (dpte & 7) == 7);
    sti_tests();
    _EnterMustComplete();
    u32 st = _GetThreadTerminationStatus(cur_thread());
    _LeaveMustComplete();
    line("must complete: status inside, after", 2, st, _GetThreadTerminationStatus(cur_thread()));
}

void init_complete(void)
{
    fault_masks("fault handlers at Init_Complete: V86, PM, VMM");
    pages_array("global V86 pages at Init_Complete: result, bits", 0);
}

/* ------------------------------------------------ V86 part (dos.asm) */

enum { C_EAX = 7, C_EBX = 4, C_ECX = 6, C_EDX = 5, C_EIP = 9, C_CS = 10, C_FL = 11 };
static u32 ud_v86, gp_v86, gp_ins[4], to_resume, resumed;
u32 c_v86_ud(struct regs *r)
{
    u32 *c = (u32 *)r->ebp;
    const u8 *p = (const u8 *)(((c[C_CS] & 0xFFFF) << 4) + (c[C_EIP] & 0xFFFF));
    if (p[0] != 0x0F || p[1] != 0x0B)
        return 1;                   /* not UD2: someone else's */
    ud_v86++;
    c[C_EIP] += 2;
    return 0;
}
static u32 ud_pm;
u32 c_pm_ud(struct regs *r)
{
    u32 *c = (u32 *)r->ebp;
    if ((c[C_EAX] & 0xFFFF) != 0x5544)
        return 1;
    ud_pm++;
    c[C_EIP] += 2;
    return 0;
}
u32 c_v86_gp(struct regs *r)
{
    u32 *c = (u32 *)r->ebp;
    const u8 *p = (const u8 *)(((c[C_CS] & 0xFFFF) << 4) + (c[C_EIP] & 0xFFFF));
    gp_v86++;
    if (p[0] == 0xCD && p[1] == 0x21) gp_ins[0]++;
    if (p[0] == 0xCD && p[1] == 0x66) gp_ins[1]++;
    if (p[0] == 0xF4) gp_ins[2]++;
    return 1;
}
u32 c_resume_later(struct regs *r)
{
    struct regs q = { .ebx = to_resume };
    (void)r;
    resumed++;
    Resume_VM(&q);
    line("Resume_VM from a time-out: CF", 1, CF(q));
    return 0;
}

void api(u32 *c, u32 vm)
{
    struct regs r = {0};
    u32 p, q;
    c[C_FL] &= ~1u;
    switch (c[C_EAX] & 0xFFFF) {
    case 0:                         /* hooks for what the program does next */
        line("in a VM: system VM", 1, vm == sys_vm());
        slice("this VM's time slice", vm);
        slice_info("Get_Time_Slice_Info");
        r = hook(Hook_V86_Fault, 6, v86_ud);
        line("Hook_V86_Fault 6: CF, ESI there", 2, CF(r), r.esi != 0);
        r = hook(Hook_V86_Fault, 0xD, v86_gp);
        line("Hook_V86_Fault Dh: CF, ESI there", 2, CF(r), r.esi != 0);
        r = hook(Hook_PM_Fault, 6, pm_ud);
        line("Hook_PM_Fault 6: CF, ESI there", 2, CF(r), r.esi != 0);
        r.esi = (u32)idle_one;
        Call_When_Idle(&r);
        WANT(!CF(r));
        r.esi = (u32)idle_two;
        Call_When_Idle(&r);
        line("Call_When_Idle: CF", 1, CF(r));
        page_h = _PageAllocate(2, 1, 0, 0, 0, 0, 0, 1);
        WANT(page_h);
        *(u32 *)page_h = 0x11111111;
        *(u32 *)(page_h + 4096) = 0x50474D56;
        p = _ModifyPageBits(vm, free_page, 1, ~1u, 0, PG_HOOKED, 0);
        line("_ModifyPageBits not present: result", 1, p != 0);
        WANT(p);
        c[C_EBX] = free_page << 8;
        break;
    case 1:                         /* BX = AL of the three ports, CX:DX = the page's first dword */
        line("time-outs and event later", 4, sti_ran[S_ASYNC], sti_ran[S_GLOBAL], sti_ran[S_VM], sti_ran[S_EVENT]);
        WANT(sti_ran[S_ASYNC] == 1 && sti_ran[S_GLOBAL] == 1 && sti_ran[S_VM] == 1 && sti_ran[S_EVENT] == 1);
        line("ports 2C0h, 2C1h, 2C3h: read", 3, c[C_EBX] & 0xFF, c[C_EBX] >> 8 & 0xFF, c[C_ECX] >> 8 & 0xFF);
        line("handlers' calls", 1, io_calls);
        WANT((c[C_EBX] & 0xFFFF) == 0xB150 && (c[C_ECX] >> 8 & 0xFF) == 0x53 && io_calls == 0x103);
        line("hooked page: read, calls, page, VM", 4, c[C_EDX], page_calls, page_seen == free_page, page_vm == vm);
        WANT(c[C_EDX] == 0x50474D56 && page_calls == 1 && page_seen == free_page && page_vm == vm);
        line("V86 UD2 skipped", 1, ud_v86);
        WANT(ud_v86 == 1);
        line("V86 #GP hook saw INT 21h, INT 66h, HLT", 3, gp_ins[0] != 0, gp_ins[1] != 0, gp_ins[2] != 0);
        r = hook(Unhook_V86_Fault, 6, v86_ud);
        p = CF(r);
        r = hook(Unhook_V86_Fault, 0xD, v86_gp);
        line("Unhook_V86_Fault 6, Dh: CF", 2, p, CF(r));
        WANT(!p && !CF(r));
        r = hook(Unhook_PM_Fault, 6, v86_ud);
        line("Unhook_PM_Fault never hooked: CF", 1, CF(r));
        WANT(CF(r));
        r.edi = (u32)&io_good;
        Remove_Mult_IO_Handlers(&r);
        line("Remove_Mult_IO_Handlers: 2C0h, 2C1h, 2C3h free", 3, port_free(0x2C0), port_free(0x2C1), port_free(0x2C3));
        WANT(port_free(0x2C0) && port_free(0x2C1) && port_free(0x2C3));
        p = _DeAssign_Device_V86_Pages(0x10F, 2, 0, 0) != 0;
        q = _DeAssign_Device_V86_Pages(free_page, 1, 0, 0) != 0;
        line("_DeAssign: bad range, page, again", 3, p, q, _DeAssign_Device_V86_Pages(free_page, 1, 0, 0) != 0);
        WANT(!p && q);
        r.eax = free_page;
        r.esi = (u32)plain;
        Unhook_V86_Page(&r);
        p = CF(r);
        r.eax = free_page;
        r.esi = (u32)page_hook;
        Unhook_V86_Page(&r);
        line("Unhook_V86_Page: wrong procedure, right: CF", 2, p, CF(r));
        WANT(p && !CF(r));
        p = _Assign_Device_V86_Pages(free_page, 1, vm, 0) != 0;
        q = _Assign_Device_V86_Pages(free_page, 1, vm, 0) != 0;
        line("_Assign to one VM, again", 2, p, q);
        WANT(p && !q);
        pages_array("the VM's V86 pages: result, bits", vm);
        q = _Assign_Device_V86_Pages(free_page, 1, 0, 0) != 0;
        line("... then globally", 1, q);
        if (q)
            _DeAssign_Device_V86_Pages(free_page, 1, 0, 0);
        q = _DeAssign_Device_V86_Pages(free_page, 1, vm, 0) != 0;
        line("_DeAssign in the VM", 1, q);
        WANT(q);
        q = _MapIntoV86(page_h, vm, free_page, 1, 2, 0) != 0;
        p = _MapIntoV86(page_h, vm, free_page, 1, 0, 0) != 0;
        line("_MapIntoV86 beyond the block, first page", 2, q, p);
        WANT(p);
        break;
    case 2:                         /* EDX = the page's first dword now */
        line("mapped page: read", 1, c[C_EDX]);
        WANT(c[C_EDX] == 0x11111111);
        line("_GetNulPageHandle, mapped: result", 2, _GetNulPageHandle() != 0, _MapIntoV86(_GetNulPageHandle(), vm, free_page, 1, 0, 0) != 0);
        _PageFree(page_h, 0);
        discard_tests();
        set_slice("Set_Time_Slice_Priority exclusive: CF, flags, status", vm, 3);
        set_slice("... exclusive, not background", vm, 1);
        set_slice("... none", vm, 0);
        set_slice("... background, high", vm, 0x202);
        set_slice("... background", vm, 2);
        r.eax = 5;
        r.ebx = vm;
        Adjust_Execution_Time(&r);
        r.ebx = sys_vm();
        Wake_Up_VM(&r);
        break;
    case 3:                         /* a suspension waits for the end of the section */
        if (vm == sys_vm())
            break;
        to_resume = vm;
        _EnterMustComplete();
        _EnterMustComplete();
        r.ebx = vm;
        Suspend_VM(&r);
        line("Suspend_VM in a must-complete section: CF, status, CB_VM_Status bit", 3, CF(r),
             _GetThreadTerminationStatus(cur_thread()), *(u32 *)vm >> 3 & 1);
        WANT(!CF(r) && _GetThreadTerminationStatus(cur_thread()) == 4);
        r.eax = 200;
        r.edx = 0;
        r.esi = (u32)resume_later;
        Set_Global_Time_Out(&r);
        _LeaveMustComplete();
        line("one Leave: status", 1, _GetThreadTerminationStatus(cur_thread()));
        _LeaveMustComplete();
        line("last Leave: status", 1, _GetThreadTerminationStatus(cur_thread()));
        break;
    case 4:                         /* the VM runs again: BX = the routine to interrupt with */
        if (vm != sys_vm()) {
            line("after the section: resumed", 1, resumed);
            WANT(resumed == 1);
        }
        Begin_Nest_V86_Exec(&r);
        r.ecx = c[C_ECX];
        r.edx = c[C_EDX] & 0xFFFF;
        Build_Int_Stack_Frame(&r);
        Resume_Exec(&r);
        End_Nest_Exec(&r);
        break;
    case 5:                         /* BX = what the interrupt routine counted, SI = its IF */
        line("Build_Int_Stack_Frame: calls, IF inside", 2, c[C_EBX] & 0xFFFF, c[C_ECX] >> 9 & 1);
        WANT((c[C_EBX] & 0xFFFF) == 1 && !(c[C_ECX] >> 9 & 1));
        line("idle callbacks ran: first, second; first before second, more often; EBX = system VM", 5, idle1 != 0,
             idle2 != 0, idle_first, idle1 > idle2, idle_vm);
        WANT(idle1 && idle2 && !idle_first && idle_vm);
        r.esi = (u32)idle_one;
        Cancel_Call_When_Idle(&r);
        p = CF(r);
        r.esi = (u32)idle_two;
        Cancel_Call_When_Idle(&r);
        WANT(!p && !CF(r));
        r.esi = (u32)idle_two;
        Cancel_Call_When_Idle(&r);
        line("Cancel_Call_When_Idle: CF, again", 2, p, CF(r));
        WANT(CF(r));
        r.esi = (u32)nmi_handler;
        Set_NMI_Handler_Addr(&r);
        r.esi = 0;
        Get_NMI_Handler_Addr(&r);
        line("Set_NMI_Handler_Addr: Get = ours", 1, r.esi == (u32)nmi_handler);
        WANT(r.esi == (u32)nmi_handler);
        raise_nmi();
        line("NMI in ring 0: handler, event", 2, nmi_seen, nmi_events);
        WANT(nmi_seen == 1);
        break;
    case 6:                         /* a moment later */
        line("NMI event: calls, after the handler", 2, nmi_events, nmi_order);
        WANT(nmi_events == 1 && nmi_order == 1);
        r = hook(Unhook_PM_Fault, 6, pm_ud);
        line("protected-mode UD2 skipped; Unhook_PM_Fault: CF", 2, ud_pm, CF(r));
        WANT(ud_pm == 1 && !CF(r));
        r.esi = nmi_old;
        Set_NMI_Handler_Addr(&r);
        r.esi = (u32)nmi_event;
        Unhook_NMI_Event(&r);
        str(bad ? "SVCTEST: FAIL\r\n" : "SVCTEST: PASS\r\n");
        break;
    }
}
