/* SPDX-License-Identifier: GPL-2.0-or-later
 * The C part of DEVTEST.VXD (dev.asm): services of the devices next to
 * the VMM. The lines go to port 0E9h so that win98rw and Windows 98 SE can
 * be compared; DEVTEST.COM ends them with "DEVTEST: PASS" or FAIL. */
#define LINE_FILE "devtest.c"
#include "svc.h"

#define R(n) void n(struct regs *);
R(Get_Sys_VM_Handle) R(Get_Cur_VM_Handle) R(Get_Cur_Thread_Handle)
R(VDMAD_Lock_DMA_Region) R(VDMAD_Scatter_Lock) R(VDMAD_Scatter_Unlock)
R(VDMAD_Get_EISA_Adr_Mode) R(VDMAD_Set_EISA_Adr_Mode)
R(VTD_Get_Interrupt_Period) R(VTD_Begin_Min_Int_Period) R(VTD_End_Min_Int_Period) R(VTD_Get_Real_Time)
R(Set_Global_Time_Out)
R(VTD_Disable_Trapping) R(VTD_Enable_Trapping) R(VTD_Get_Date_And_Time)
R(V86MMGR_Set_Mapping_Info) R(PageSwap_Test_IO_Valid)
R(VMCPD_Get_Version) R(VMCPD_Get_Virt_State) R(VMCPD_Set_Virt_State) R(VMCPD_Get_CR0_State)
R(VMCPD_Set_CR0_State) R(VMCPD_Get_Thread_State) R(VMCPD_Set_Thread_State)
R(VPOWERD_Get_Version_r) R(PERF_Get_Version)
R(VDD_Get_VM_Info) R(VDD_Takeover_VGA_Port)

u32 _PageAllocate(u32 n, u32 type, u32 vm, u32 align, u32 minp, u32 maxp, u32 *phys, u32 flags);
u32 _PageFree(u32 h, u32 flags);
u32 _PageReserve(u32 page, u32 n, u32 flags);
u32 _PageCommit(u32 page, u32 n, u32 hpd, u32 data, u32 flags);
u32 _CopyPageTable(u32 page, u32 n, u32 *buf, u32 flags);
u32 _RegOpenKey(u32 key, const char *sub, u32 *out);
u32 _RegCloseKey(u32 key);
u32 _RegCreateKey(u32 key, const char *sub, u32 *out);
u32 _RegDeleteKey(u32 key, const char *sub);
u32 _RegSetValueEx(u32 key, const char *name, u32 res, u32 type, const void *buf, u32 len);
u32 _RegQueryValueEx(u32 key, const char *name, u32 *res, u32 *type, void *buf, u32 *len);

u32 _VPOWERD_Get_APM_BIOS_Version(void);
u32 _VPOWERD_Get_Power_Management_Level(void);
u32 _VPOWERD_Get_Power_Status(u32 id, void *status);
u32 _VPOWERD_Register_Power_Handler(void *fn, u32 prio);
u32 _VPOWERD_Deregister_Power_Handler(void *fn);
u32 _VPOWERD_W32_Get_System_Power_Status(void *status);

u32 CM_Locate_DevNode(u32 *dn, const char *id, u32 fl);
u32 CM_Get_Child(u32 *out, u32 dn, u32 fl);
u32 CM_Get_Sibling(u32 *out, u32 dn, u32 fl);
u32 CM_Create_DevNode(u32 *dn, const char *id, u32 parent, u32 fl);
u32 CM_Query_Remove_SubTree(u32 dn, u32 fl);
u32 CM_Remove_SubTree(u32 dn, u32 fl);
u32 CM_Register_Device_Driver(u32 dn, void *fn, u32 ref, u32 fl);
u32 CM_Query_Arbitrator_Free_Size(u32 *size, u32 dn, u32 res, u32 fl);
u32 CM_Query_Arbitrator_Free_Data(void *data, u32 len, u32 dn, u32 res, u32 fl);
u32 CM_Add_Empty_Log_Conf(u32 *lc, u32 dn, u32 prio, u32 fl);
u32 CM_Free_Log_Conf(u32 lc, u32 fl);
u32 CM_Get_First_Log_Conf(u32 *lc, u32 dn, u32 fl);
u32 CM_Add_Res_Des(u32 *rd, u32 lc, u32 res, const void *data, u32 len, u32 fl);
u32 CM_Modify_Res_Des(u32 *rd, u32 old, u32 res, const void *data, u32 len, u32 fl);
u32 CM_Free_Res_Des(u32 *rd, u32 old, u32 fl);
u32 CM_Get_Next_Res_Des(u32 *rd, u32 old, u32 res, u32 *got, u32 fl);
u32 CM_Get_Res_Des_Data_Size(u32 *len, u32 rd, u32 fl);
u32 CM_Get_Res_Des_Data(u32 rd, void *buf, u32 len, u32 fl);
u32 CM_Create_Range_List(u32 *rl, u32 fl);
u32 CM_Add_Range(u32 a, u32 b, u32 rl, u32 fl);
u32 CM_Delete_Range(u32 a, u32 b, u32 rl, u32 fl);
u32 CM_Test_Range_Available(u32 a, u32 b, u32 rl, u32 fl);
u32 CM_Dup_Range_List(u32 from, u32 to, u32 fl);
u32 CM_Free_Range_List(u32 rl, u32 fl);
u32 CM_Invert_Range_List(u32 from, u32 to, u32 max, u32 fl);
u32 CM_Intersect_Range_List(u32 a, u32 b, u32 to, u32 fl);
u32 CM_First_Range(u32 rl, u32 *a, u32 *b, u32 *el, u32 fl);
u32 CM_Next_Range(u32 *el, u32 *a, u32 *b, u32 fl);
u32 CM_Register_DevLoader(const void *ddb, u32 fl);
u32 CM_Get_DevNode_Status(u32 *st, u32 *prob, u32 dn, u32 fl);
u32 CM_Disable_DevNode(u32 dn, u32 fl);
u32 CM_Enable_DevNode(u32 dn, u32 fl);
u32 CM_Set_Bus_Info(u32 dn, u32 type, u32 len, const void *info, u32 fl);
u32 CM_Get_Bus_Info(u32 dn, u32 *type, u32 *len, void *info, u32 fl);
u32 CM_Get_HW_Prof_Flags(const char *id, u32 cfg, u32 *v, u32 fl);
u32 CM_Set_HW_Prof_Flags(const char *id, u32 cfg, u32 v, u32 fl);
u32 CM_Read_Registry_Log_Confs(u32 dn, u32 fl);
u32 CM_Add_ID(u32 dn, const char *id, u32 fl);
u32 CM_Find_Range(u32 *start, u32 from, u32 len, u32 align, u32 end, u32 rl, u32 fl);
u32 CM_Merge_Range_List(u32 a, u32 b, u32 to, u32 fl);
u32 CM_Substract_Range_List(u32 from, u32 with, u32 to, u32 fl);
u32 CM_Set_DevNode_PowerState(u32 dn, u32 st, u32 fl);
u32 CM_Get_DevNode_PowerState(u32 dn, u32 *st, u32 fl);
u32 CM_Set_DevNode_PowerCapabilities(u32 dn, u32 caps, u32 fl);
u32 CM_Get_DevNode_PowerCapabilities(u32 dn, u32 *caps, u32 fl);

u32 PERF_Server_Register(const void *srv);
void PERF_Server_Deregister(u32 h);
u32 PERF_Server_Add_Stat(u32 h, const void *stat);
void PERF_Server_Remove_Stat(u32 h);

extern char DEVTEST_DDB[];

void crit_init(void);
void init_complete(void);
void api(u32 *client, u32 vm);
u32 new_node(u32 dn, u32 type);

static u32 sys_vm(void) { struct regs r = {0}; Get_Sys_VM_Handle(&r); return r.ebx; }
static u32 cur_vm(void) { struct regs r = {0}; Get_Cur_VM_Handle(&r); return r.ebx; }
static u32 cur_thread(void) { struct regs r = {0}; Get_Cur_Thread_Handle(&r); return r.edi; }

/* --------------------------------------------------------------- VDMAD */

struct edds { u32 size, linear; u16 seg, res, avail, used; struct { u32 phys, size; } e[8]; };

static struct edds *lock(const char *s, u32 lin, u32 size, u32 al, u32 avail)
{
    static struct edds d;
    for (u32 i = 0; i < sizeof d / 4; i++)
        ((u32 *)&d)[i] = 0;
    d.size = size;
    d.linear = lin;
    d.avail = (u16)avail;
    struct regs r = { .eax = al, .ebx = sys_vm(), .edi = (u32)&d, .edx = 0x1234, .esi = 0x5678 };
    VDMAD_Scatter_Lock(&r);
    line(s, 6, CF(r), r.fl >> 6 & 1, r.edx, al & 1 ? r.esi : 0, d.size, d.used);
    WANT(!CF(r));
    return &d;
}

static u32 unlock(struct edds *d, u32 al, u32 size)
{
    struct regs r = { .eax = al, .ebx = sys_vm(), .edi = (u32)d };
    if (size)
        d->size = size;
    VDMAD_Scatter_Unlock(&r);
    return CF(r);
}

static void vdmad_tests(void)
{
    u32 phys, pte[3];
    u32 p = _PageAllocate(3, 1, 0, 0, 0, 0xFFF, &phys, 0xF);     /* locked, contiguous */
    WANT(p);
    struct edds *d = lock("Scatter_Lock contiguous, AL 0: CF, ZF, EDX, -, size, used", p + 0x123, 0x2000, 0, 8);
    line("... entry: physical as allocated, size", 2, d->e[0].phys - phys, d->e[0].size);
    WANT(d->e[0].phys == phys + 0x123);
    line("Scatter_Unlock: CF", 1, unlock(d, 0, 0));
    d = lock("Scatter_Lock contiguous, AL 1: CF, ZF, EDX, ESI, size, used", p + 0x123, 0x2000, 1, 8);
    _CopyPageTable(p >> 12, 3, pte, 0);
    line("... entries = page table's", 3, ((u32 *)d->e)[0] >> 12 == pte[0] >> 12, ((u32 *)d->e)[1] >> 12 == pte[1] >> 12,
         ((u32 *)d->e)[2] >> 12 == pte[2] >> 12);
    WANT(((u32 *)d->e)[2] >> 12 == pte[2] >> 12);
    line("Scatter_Unlock: CF", 1, unlock(d, 1, 0));
    d = lock("Scatter_Lock two entries for three pages, AL 1", p + 0x123, 0x2000, 1, 2);
    unlock(d, 1, 0);
    _PageFree(p, 0);

    u32 lin = _PageReserve(0x80080000u, 4, 0);              /* four pages, the order turned round */
    WANT(_PageCommit((lin >> 12) + 2, 1, 1, 0, 0x20000));
    WANT(_PageCommit(lin >> 12, 1, 1, 0, 0x20000));
    WANT(_PageCommit((lin >> 12) + 1, 1, 1, 0, 0x20000));
    d = lock("Scatter_Lock three pages one by one, AL 0", lin + 0x800, 0x2000, 0, 8);
    u32 sum = 0;
    for (u32 i = 0; i < d->used && i < 8; i++)
        sum += d->e[i].size;
    line("... sizes together", 1, sum);
    WANT(sum == 0x2000);
    _CopyPageTable(lin >> 12, 3, pte, 0);
    WANT(d->e[0].phys == (pte[0] & ~0xFFFu) + 0x800);
    line("Scatter_Unlock: CF", 1, unlock(d, 0, 0));
    d = lock("Scatter_Lock with a page not committed, AL 3", lin + 0x2800, 0x1000, 3, 8);
    line("... entries", 2, ((u32 *)d->e)[0] != 0, ((u32 *)d->e)[1]);
    line("Scatter_Unlock: CF", 1, unlock(d, 3, 0));
    _PageFree(lin, 0);

    for (u32 i = 0; i < 8; i++) {
        if (i == 4)
            continue;
        struct regs r = { .eax = i, .ecx = 0x55 };
        VDMAD_Get_EISA_Adr_Mode(&r);
        line("Get_EISA_Adr_Mode: channel, CL", 2, i, r.ecx & 0xFF);
        WANT((r.ecx & 0xFF) == (i > 4));
    }
    struct regs r = { .eax = 5, .ecx = 3 }, q = { .eax = 5 };
    VDMAD_Set_EISA_Adr_Mode(&r);
    VDMAD_Get_EISA_Adr_Mode(&q);
    line("Set_EISA_Adr_Mode 3 on channel 5: CF, CL after", 2, CF(r), q.ecx & 0xFF);
    r.eax = 5;
    r.ecx = 1;
    VDMAD_Set_EISA_Adr_Mode(&r);
}

/* ------------------------------------------- VTD, PageSwap, PERF, power */

static void small_tests(void)
{
    struct regs r = {0}, q = {0};
    VTD_Get_Date_And_Time(&r);
    VTD_Get_Date_And_Time(&q);
    /* the PC's clock is set to 23 December 2026 by the runs that compare */
    line("VTD_Get_Date_And_Time: days, hours, second call close", 3, r.edx, r.eax / 3600000, q.eax - r.eax < 1000);
    WANT(r.edx > 6000 && r.eax < 86400000 && q.eax - r.eax < 1000);
    r.ebx = sys_vm();
    VTD_Disable_Trapping(&r);
    VTD_Disable_Trapping(&r);
    VTD_Enable_Trapping(&r);
    VTD_Enable_Trapping(&r);
    VTD_Enable_Trapping(&r);        /* one too many */
    line("VTD_Disable/Enable_Trapping: back", 0);
    PageSwap_Test_IO_Valid(&r);
    line("PageSwap_Test_IO_Valid: CF", 1, CF(r));
    WANT(!CF(r));
    VPOWERD_Get_Version_r(&r);
    line("VPOWERD version, CF; APM version; level", 4, r.eax, CF(r), _VPOWERD_Get_APM_BIOS_Version(),
         _VPOWERD_Get_Power_Management_Level());
    static u8 ps[16];
    for (int i = 0; i < 16; i++)
        ps[i] = 0xAA;
    u32 e = _VPOWERD_Get_Power_Status(1, ps);
    line("_Get_Power_Status: result, AC, status, flag, percent, time, next byte", 7, e, ps[0], ps[1], ps[2], ps[3],
         ps[4] | ps[5] << 8, ps[6]);
    for (int i = 0; i < 16; i++)
        ps[i] = 0xAA;
    e = _VPOWERD_W32_Get_System_Power_Status(ps);
    line("_W32_Get_System_Power_Status: result, AC, flag, percent, reserved, time, full", 7, e, ps[0], ps[1], ps[2],
         ps[3], *(u32 *)(ps + 4), *(u32 *)(ps + 8));
    e = _VPOWERD_Register_Power_Handler(sys_vm, 0x80000000u);
    u32 f = _VPOWERD_Register_Power_Handler(sys_vm, 0x80000000u);
    u32 g = _VPOWERD_Deregister_Power_Handler(sys_vm);
    line("_Register_Power_Handler, again, _Deregister, again", 4, e, f, g, _VPOWERD_Deregister_Power_Handler(sys_vm));
    WANT(!e && f && !g);
}

struct perf_server { u32 level, flags; const char *name, *node; void *control; };
struct perf_stat { u32 level, flags; const char *name, *node, *res, *desc; void *func; u32 scale; };

static void reg_line(const char *key, u32 skip, const char *val)
{
    static char buf[80];
    u32 k = 0, type = 99, len = sizeof buf;
    u32 e = _RegOpenKey(0x80000002u, key, &k);
    if (!e) {
        e = _RegQueryValueEx(k, val, 0, &type, buf, &len);
        _RegCloseKey(k);
    }
    str("SVC   ");
    str(key + skip);
    str(" ");
    str(val);
    if (e) {
        str(": error");
        hex(e);
    } else {
        str(": type");
        hex(type);
        str(" \"");
        str(buf);
        str("\"");
    }
    str("\r\n");
}

static u32 counter = 7;
static void perf_tests(void)
{
    struct regs r = {0};
    PERF_Get_Version(&r);
    line("PERF version, CF", 2, r.eax, CF(r));
    static const struct perf_server srv = { 0, 2, "Test server", "SVCDEV", 0 };
    static const struct perf_stat st = { 0, 2, "Test stat", "TSTAT", 0, "What it is", &counter, 0 };
    static const struct perf_stat two = { 0, 0, "Second stat", "TSTAT2", 0, 0, &counter, 0 };
    static const struct perf_server bad_srv = { 1, 0, "Bad", "SVCBAD", 0 };
    u32 h = PERF_Server_Register(&srv);
    u32 a = PERF_Server_Add_Stat(h, &st), b = PERF_Server_Add_Stat(h, &two);
    line("PERF_Server_Register, Add_Stat twice, bad level, bad server: there", 5, h != 0, a != 0, b != 0,
         PERF_Server_Register(&bad_srv) != 0, PERF_Server_Add_Stat(0, &st) != 0);
    WANT(h && a && b);
#define PK "System\\CurrentControlSet\\Control\\PerfStats\\Enum\\SVCDEV"
#define PKL 43                      /* ...PerfStats\ */
    reg_line(PK, PKL, "Name");
    reg_line(PK, PKL, "VxDName");
    reg_line(PK "\\TSTAT", PKL, "Name");
    reg_line(PK "\\TSTAT", PKL, "Description");
    reg_line(PK "\\TSTAT", PKL, "Differentiate");
    reg_line(PK "\\TSTAT", PKL, "Complex");
    reg_line(PK "\\TSTAT2", PKL, "Name");
    reg_line(PK "\\TSTAT2", PKL, "Description");
    reg_line(PK "\\TSTAT2", PKL, "Differentiate");
    PERF_Server_Remove_Stat(a);
    str("SVC after Remove_Stat\r\n");
    reg_line(PK "\\TSTAT", PKL, "Name");
    reg_line(PK "\\TSTAT2", PKL, "Name");
    PERF_Server_Deregister(h);
    str("SVC after Deregister\r\n");
    reg_line(PK, PKL, "Name");
    reg_line(PK "\\TSTAT2", PKL, "Name");
}

/* ------------------------------------------------------------ CONFIGMG */

static void ranges(const char *s, u32 rl)
{
    u32 a = 0, b = 0, el = 0, e = CM_First_Range(rl, &a, &b, &el, 0);
    str("SVC ");
    str(s);
    str(":");
    for (int i = 0; !e && i < 12; i++) {
        hex(a);
        ch('-');
        hex(b);
        ch(',');
        e = CM_Next_Range(&el, &a, &b, 0);
    }
    str(" end");
    hex(e);
    str("\r\n");
}

static void range_tests(void)
{
    u32 l = 0, m = 0, n = 0, v = 0, e, f, g;
    e = CM_Create_Range_List(&l, 0);
    CM_Create_Range_List(&m, 0);
    CM_Create_Range_List(&n, 0);
    line("Create_Range_List: result, there; bad list", 3, e, l != 0, CM_Free_Range_List(0x1234, 0));
    WANT(!e && l && m && n);
    ranges("an empty list", l);
    e = CM_Add_Range(0x300, 0x30F, l, 0);
    f = CM_Add_Range(0x200, 0x20F, l, 0);
    g = CM_Add_Range(0x100, 0x1FF, l, 0);
    line("Add_Range", 3, e, f, g);
    ranges("300-30F, 200-20F, 100-1FF", l);
    e = CM_Add_Range(0x308, 0x31F, l, 0);
    ranges("and 308-31F", l);
    f = CM_Add_Range(0x310, 0x32F, l, 1);
    line("Add_Range over another, and with DONOTADDIFCONFLICT; end before start", 3, e, f, CM_Add_Range(5, 4, l, 0));
    ranges("then", l);
    e = CM_Test_Range_Available(0x320, 0x330, l, 0);
    f = CM_Test_Range_Available(0x31F, 0x330, l, 0);
    line("Test_Range_Available free, taken", 2, e, f);
    WANT(!e && f);
    e = CM_Delete_Range(0x208, 0x20B, l, 0);
    ranges("Delete_Range 208-20B", l);
    f = CM_Delete_Range(0x400, 0x40F, l, 0);
    line("Delete_Range inside one, of nothing", 2, e, f);
    CM_Add_Range(0x0, 0x17F, m, 0);
    CM_Add_Range(0x20A, 0x304, m, 0);
    CM_Add_Range(0x1000, 0x1FFF, n, 0);
    e = CM_Intersect_Range_List(l, m, n, 0);
    ranges("Intersect with 0-17F, 20A-304", n);
    f = CM_Merge_Range_List(l, m, n, 0);
    ranges("Merge", n);
    g = CM_Substract_Range_List(l, m, n, 0);
    ranges("Substract", n);
    line("results", 3, e, f, g);
    e = CM_Invert_Range_List(l, n, 0xFFFF, 0);
    ranges("Invert to FFFF", n);
    f = CM_Dup_Range_List(m, n, 0);
    ranges("Dup", n);
    line("results", 2, e, f);
    e = CM_Find_Range(&v, 0x100, 0x10, 0xFFFFFFF0u, 0x3FF, l, 0);
    line("Find_Range 10h from 100h, mask FFFFFFF0: result, start", 2, e, v);
    v = 0;
    e = CM_Find_Range(&v, 0x305, 0x20, 0xFFFFFFE0u, 0xFFFF, l, 0);
    line("Find_Range 20h from 305h, mask FFFFFFE0: result, start", 2, e, v);
    v = 0;
    e = CM_Find_Range(&v, 0x100, 0x100, 0xFFFFFF00u, 0x3FF, l, 0);
    line("Find_Range 100h up to 3FFh: result, start", 2, e, v);
    line("Free_Range_List", 3, CM_Free_Range_List(l, 0), CM_Free_Range_List(m, 0), CM_Free_Range_List(n, 0));
    line("... again", 1, CM_Free_Range_List(l, 0));
}

static u32 cfg_calls, cfg_first, cfg_veto;
static u32 config(u32 fn, u32 sub, u32 dn, u32 ref, u32 fl)
{
    (void)dn; (void)fl;
    line("  config handler: function, sub, reference data", 3, fn, sub, ref);
    if (!cfg_calls++)
        cfg_first = fn;
    if (cfg_veto && (fn == 3 || (fn == 8 && sub < 3)))
        return 0x13;
    return !(fn == 1 || fn == 2 || fn == 4 || fn == 8);      /* CR_DEFAULT for the rest */
}

static void status(const char *s, u32 dn)
{
    u32 st = 0, prob = 0, e = CM_Get_DevNode_Status(&st, &prob, dn, 0);
    line(s, 3, e, st, prob);
}

/* The first node of the tree on a PCI bus */
static u32 pci_node(u32 dn, u32 depth)
{
    static u32 buf[4];
    for (; dn; ) {
        u32 type = 0, len = sizeof buf, next = 0;
        if (!CM_Get_Bus_Info(dn, &type, &len, buf, 0) && type == 4 && len) {
            line("a PCI device: size of its bus information, bus", 2, len, buf[0] & 0xFF);
            WANT(len == 4);
            return 1;
        }
        if (depth < 8 && !CM_Get_Child(&next, dn, 0) && pci_node(next, depth + 1))
            return 1;
        next = 0;
        if (CM_Get_Sibling(&next, dn, 0))
            break;
        dn = next;
    }
    return 0;
}

static void node_tests(void)
{
    u32 root = 0, dn = 0, v = 0, w = 0, e, f, g, lc = 0, rd = 0;
    static u8 buf[256];
    e = CM_Locate_DevNode(&root, "HTREE\\ROOT\\0", 0);
    WANT(!e);
    e = CM_Create_DevNode(&dn, "DEVTEST\\NODE\\0000", root, 0);
    line("Create_DevNode: result, there", 2, e, dn != 0);
    WANT(!e && dn);
    status("its status: result, status, problem", dn);
    e = CM_Add_ID(dn, "*DEVT001", 0);
    f = CM_Add_ID(dn, "*DEVT002", 1);
    line("Add_ID hardware, compatible, bad flag, bad node", 4, e, f, CM_Add_ID(dn, "*DEVT001", 2), CM_Add_ID(1, "*DEVT001", 0));

    reg_line("Enum\\DEVTEST\\NODE\\0000", 0, "HardwareID");
    reg_line("Enum\\DEVTEST\\NODE\\0000", 0, "CompatibleIDs");
    v = 9;
    w = 0;
    e = CM_Get_Bus_Info(dn, &v, &w, buf, 0);
    line("Get_Bus_Info of the new node: result, type, size", 3, e, v, w);
    static const u32 info[2] = { 0x11223344, 0x55667788 };
    e = CM_Set_Bus_Info(dn, 4, sizeof info, info, 0);
    v = 9;
    w = sizeof buf;
    f = CM_Get_Bus_Info(dn, &v, &w, buf, 0);
    line("Set_Bus_Info PCI, 8 bytes; Get: result, type, size, first dword", 5, e, f, v, w, *(u32 *)buf);
    WANT(!e && !f && v == 4 && w == 8 && *(u32 *)buf == 0x11223344);

    v = 9;
    w = 0;
    *(u32 *)buf = 0;
    f = CM_Get_Bus_Info(dn, &v, &w, buf, 0);
    line("... Get with a size of 0: result, type, size, first dword", 4, f, v, w, *(u32 *)buf);
    pci_node(root, 0);
    v = 0x99;
    e = CM_Get_DevNode_PowerState(dn, &v, 0);
    w = 0x99;
    f = CM_Get_DevNode_PowerCapabilities(dn, &w, 0);
    line("Get_DevNode_PowerState, _PowerCapabilities at first", 4, e, v, f, w);
    e = CM_Set_DevNode_PowerCapabilities(dn, 9, 0);
    f = CM_Get_DevNode_PowerCapabilities(dn, &w, 0);
    line("Set_DevNode_PowerCapabilities D0 D3: result, Get", 3, e, f, w);
    e = CM_Set_DevNode_PowerState(dn, 8, 0);
    f = CM_Get_DevNode_PowerState(dn, &v, 0);
    line("Set_DevNode_PowerState D3 with D0 D3: result, Get", 3, e, f, v);
    CM_Set_DevNode_PowerState(dn, 1, 0);
    e = CM_Set_DevNode_PowerCapabilities(dn, 2, 0);
    f = CM_Get_DevNode_PowerCapabilities(dn, &w, 0);
    line("... and D1 (merge)", 3, e, f, w);
    e = CM_Set_DevNode_PowerState(dn, 8, 0);
    f = CM_Get_DevNode_PowerState(dn, &v, 0);
    line("Set_DevNode_PowerState D3: result, Get", 3, e, f, v);
    e = CM_Set_DevNode_PowerState(dn, 1, 0);
    f = CM_Get_DevNode_PowerState(dn, &v, 0);
    line("Set_DevNode_PowerState D0: result, Get", 3, e, f, v);
    line("Set_DevNode_PowerState 3, 10h", 2, CM_Set_DevNode_PowerState(dn, 3, 0), CM_Set_DevNode_PowerState(dn, 0x10, 0));

    v = 0x99;
    e = CM_Get_HW_Prof_Flags("DEVTEST\\NODE\\0000", 0, &v, 0);
    f = CM_Set_HW_Prof_Flags("DEVTEST\\NODE\\0000", 0, 4, 0);
    g = CM_Get_HW_Prof_Flags("DEVTEST\\NODE\\0000", 0, &w, 0);
    line("Get_HW_Prof_Flags, Set 4, Get", 5, e, v, f, g, w);
    v = 0x99;
    e = CM_Get_HW_Prof_Flags("DEVTEST\\NODE\\0000", 1, &v, 0);
    f = CM_Get_HW_Prof_Flags("DEVTEST\\NODE\\0000", 9, &w, 0);
    line("... of profile 1, of profile 9", 4, e, v, f, w);
    CM_Set_HW_Prof_Flags("DEVTEST\\NODE\\0000", 0, 0, 0);

    static const u8 irq5[] = { 0, 0, 5, 0, 0x20, 0, 0, 0 }, irq9[] = { 1, 0, 9, 0, 0, 2, 0, 0 };
    static const u8 dma[] = { 0, 1, 2, 0 };
    CM_Add_Empty_Log_Conf(&lc, dn, 0, 0);
    CM_Add_Res_Des(&rd, lc, 4, irq5, sizeof irq5, 0);
    v = 0;
    e = CM_Modify_Res_Des(&v, rd, 4, irq9, sizeof irq9, 0);
    CM_Get_Res_Des_Data(v, buf, sizeof buf, 0);
    line("Modify_Res_Des same size: result, handle there, IRQ", 3, e, v != 0, buf[2]);
    WANT(!e && v && buf[2] == 9);
    rd = v;
    e = CM_Modify_Res_Des(&v, rd, 3, dma, sizeof dma, 0);
    g = CM_Get_Res_Des_Data_Size(&w, v, 0);
    line("... to a DMA channel: result, handle there, size", 4, e, v != 0, g, w);
    f = CM_Get_Next_Res_Des(&rd, lc, 0, &w, 0);
    line("... the only one: result, same handle, type, next", 4, f, rd == v, w, CM_Get_Next_Res_Des(&g, rd, 0, &w, 0));
    line("Modify_Res_Des of a bad handle", 1, CM_Modify_Res_Des(&v, 0x1234, 3, dma, sizeof dma, 0));
    CM_Free_Log_Conf(lc, 0);

    for (u32 i = 1; i < 5; i++) {
        v = 0;
        e = CM_Query_Arbitrator_Free_Size(&v, dn, i, 0);
        for (u32 k = 0; k < sizeof buf; k++)
            buf[k] = 0;
        f = CM_Query_Arbitrator_Free_Data(buf, v, dn, i, 0);
        line("Query_Arbitrator_Free_Size, _Data: resource, size", 4, i, e, v, f);
        if (!f && i <= 2) {
            u32 a, b, el;
            g = CM_First_Range(*(u32 *)buf, &a, &b, &el, 0);
            line("  first range", 3, g, a, b);
        } else if (!f)
            line("  free, shareable", 2, *(u16 *)buf, i == 4 ? *(u16 *)(buf + 2) : 0);
    }
    line("... of a node that is not", 1, CM_Query_Arbitrator_Free_Size(&v, 1, 4, 0));

    e = CM_Read_Registry_Log_Confs(dn, 0);
    f = CM_Get_First_Log_Conf(&lc, dn, 0);
    line("Read_Registry_Log_Confs without any: result, first basic", 2, e, f);

    e = CM_Register_Device_Driver(dn, config, 0x77, 2);     /* removable */
    line("Register_Device_Driver", 1, e);
    status("status", dn);
    e = CM_Query_Remove_SubTree(dn, 1);
    line("Query_Remove_SubTree: result, calls, first function", 3, e, cfg_calls, cfg_first);
    cfg_calls = 0;
    e = CM_Disable_DevNode(dn, 0);
    line("Disable_DevNode: result, calls", 2, e, cfg_calls);
    status("status", dn);
    cfg_calls = 0;
    e = CM_Enable_DevNode(dn, 0);
    line("Enable_DevNode: result, calls", 2, e, cfg_calls);
    status("status", dn);
    e = CM_Enable_DevNode(dn, 0);
    line("... again, of a node that is not", 2, e, CM_Enable_DevNode(1, 0));
    e = CM_Register_DevLoader(DEVTEST_DDB, 0);
    line("Register_DevLoader", 1, e);
    e = CM_Remove_SubTree(dn, 1);
    line("Remove_SubTree: result; status after", 2, e, CM_Get_DevNode_Status(&v, &w, dn, 0));
}

/* A node whose registry keys name this VxD as its device loader: the
 * Configuration Manager calls new_node (PNP_NEW_DEVNODE) and starts it. */
static u32 started, new_calls;
static void set_str(u32 k, const char *name, const char *v)
{
    u32 n = 1;
    while (v[n - 1])
        n++;
    _RegSetValueEx(k, name, 0, 1, v, n);
}

u32 new_node(u32 dn, u32 type)
{
    line("  PNP_NEW_DEVNODE: load type, our node", 2, type, dn == started);
    new_calls++;
    return CM_Register_Device_Driver(dn, config, 0x88, 3);  /* removable, can be disabled */
}

#define HWKEY "Enum\\DEVTEST\\STARTED\\0000"
#define SWKEY "System\\CurrentControlSet\\Services\\Class\\MEDIA\\0099"
static void create_started(void)
{
    static const u8 irq[] = { 0, 0, 0, 0, 0x20, 0x0A, 0, 0 };
    static const u32 zero;
    u32 root = 0, k = 0, e, lc = 0, rd = 0;
    _RegCreateKey(0x80000002u, HWKEY, &k);
    set_str(k, "Class", "MEDIA");
    set_str(k, "DeviceDesc", "DEVTEST node");
    set_str(k, "Driver", "MEDIA\\0099");
    set_str(k, "ClassGUID", "{4d36e96c-e325-11ce-bfc1-08002be10318}");
    _RegSetValueEx(k, "ConfigFlags", 0, 3, &zero, 4);
    _RegCloseKey(k);
    _RegCreateKey(0x80000002u, SWKEY, &k);
    set_str(k, "DevLoader", "*DEVTEST");
    set_str(k, "DriverDesc", "DEVTEST node");
    _RegCloseKey(k);
    CM_Locate_DevNode(&root, "HTREE\\ROOT\\0", 0);
    e = CM_Create_DevNode(&started, "DEVTEST\\STARTED\\0000", root, 0);
    CM_Add_Empty_Log_Conf(&lc, started, 0x2000, 0);
    CM_Add_Res_Des(&rd, lc, 4, irq, sizeof irq, 0);
    line("a node with a driver key: Create, PNP_NEW_DEVNODE so far", 2, e, new_calls);
    status("status", started);
}

static void started_node(void)
{
    u32 e, dn = started, lc = 0, rd = 0;
    static u8 buf[16];
    line("later: PNP_NEW_DEVNODE, config calls, first", 3, new_calls, cfg_calls, cfg_first);
    status("status", dn);
    e = CM_Get_First_Log_Conf(&lc, dn, 2);
    if (!e)
        e = CM_Get_Next_Res_Des(&rd, lc, 4, 0, 0);
    if (!e)
        e = CM_Get_Res_Des_Data(rd, buf, 8, 0);
    line("its allocated IRQ: result, one of 5, 9, 11", 2, e, buf[2] == 5 || buf[2] == 9 || buf[2] == 11);
    cfg_calls = 0;
    e = CM_Query_Remove_SubTree(dn, 1);
    line("Query_Remove_SubTree: result, calls", 2, e, cfg_calls);
    cfg_calls = 0;
    e = CM_Disable_DevNode(dn, 0);
    line("Disable_DevNode: result, calls", 2, e, cfg_calls);
    status("status", dn);
    cfg_calls = 0;
    e = CM_Enable_DevNode(dn, 0);
    line("Enable_DevNode: result, calls", 2, e, cfg_calls);
    status("status", dn);
}

static void started_power(void)
{
    u32 e, f, v = 0, w = 0, dn = started;
    status("status", dn);
    CM_Get_DevNode_PowerCapabilities(dn, &w, 0);
    CM_Set_DevNode_PowerCapabilities(dn, 0xF, 0);
    CM_Get_DevNode_PowerCapabilities(dn, &v, 0);
    line("the driver's node: capabilities at first, after Set Fh", 2, w, v);
    e = CM_Set_DevNode_PowerState(dn, 8, 0);
    f = CM_Get_DevNode_PowerState(dn, &v, 0);
    line("Set_DevNode_PowerState D3: result, Get", 3, e, f, v);
    e = CM_Set_DevNode_PowerState(dn, 2, 0);
    f = CM_Get_DevNode_PowerState(dn, &v, 0);
    line("D1: result, Get", 3, e, f, v);
    e = CM_Set_DevNode_PowerState(dn, 1, 0);
    f = CM_Get_DevNode_PowerState(dn, &v, 0);
    line("D0: result, Get", 3, e, f, v);
    CM_Register_Device_Driver(dn, config, 0x88, 0xB);       /* it knows power states */
    e = CM_Set_DevNode_PowerState(dn, 8, 0);
    f = CM_Get_DevNode_PowerState(dn, &v, 0);
    line("an APM aware driver, D3: result, Get", 3, e, f, v);
    e = CM_Set_DevNode_PowerState(dn, 1, 0);
    f = CM_Get_DevNode_PowerState(dn, &v, 0);
    line("D0: result, Get", 3, e, f, v);
    CM_Register_Device_Driver(dn, config, 0x88, 3);
    cfg_veto = 1;
    line("the driver vetoes: Query_Remove_SubTree", 1, CM_Query_Remove_SubTree(dn, 1));
    line("Disable_DevNode", 1, CM_Disable_DevNode(dn, 0));
    line("Set_DevNode_PowerState D3", 1, CM_Set_DevNode_PowerState(dn, 8, 0));
    cfg_veto = 0;
    CM_Register_Device_Driver(dn, config, 0x99, 0);
    line("a driver neither removable nor to be disabled: Query_Remove", 1, CM_Query_Remove_SubTree(dn, 1));
    line("Disable_DevNode", 1, CM_Disable_DevNode(dn, 0));
    status("status", dn);
}

static void started_end(void)
{
    u32 e, dn = started, k = 0;
    cfg_calls = 0;
    e = CM_Remove_SubTree(dn, 1);
    line("Remove_SubTree: result, calls", 2, e, cfg_calls);
    status("status", dn);
    if (!_RegOpenKey(0x80000002u, "Enum", &k)) {
        _RegDeleteKey(k, "DEVTEST");
        _RegCloseKey(k);
    }
    _RegDeleteKey(0x80000002u, SWKEY);
}

/* --------------------------------------------------------------- VMCPD */

static u8 fpu[128];

static void fpu_line(const char *s)
{
    line(s, 5, *(u16 *)fpu, *(u16 *)(fpu + 4), *(u16 *)(fpu + 8), *(u16 *)(fpu + 28 + 8), *(u32 *)(fpu + 28 + 4));
}

static void vmcpd_vm(u32 vm)
{
    struct regs r = { .ecx = 9 };
    VMCPD_Get_Version(&r);
    line("VMCPD version, coprocessor", 2, r.eax & 0xFFFF, r.ecx);
    WANT(r.ecx == 3);
    r.ebx = vm;
    VMCPD_Get_Virt_State(&r);
    line("Get_Virt_State", 1, r.eax & 0xFF);
    u32 was = r.eax;
    r.eax = 1;
    VMCPD_Set_Virt_State(&r);
    VMCPD_Get_Virt_State(&r);
    line("... after Set 1", 1, r.eax & 0xFF);
    WANT((r.eax & 0xFF) == 1);
    r.eax = was;
    VMCPD_Set_Virt_State(&r);
    r.edi = cur_thread();
    VMCPD_Get_CR0_State(&r);
    line("Get_CR0_State", 1, r.eax);
    r.edi = cur_thread();
    VMCPD_Set_CR0_State(&r);
    r.edi = cur_thread();
    r.esi = (u32)fpu;
    VMCPD_Get_Thread_State(&r);
    fpu_line("Get_Thread_State: control, status, tag words; ST(0) exponent, high dword");
    WANT(*(u16 *)(fpu + 28 + 8) == 0x4000 && *(u32 *)(fpu + 28 + 4) == 0xC90FDAA2u);
    *(u32 *)(fpu + 28) = 0;                                 /* pi becomes 2.0 */
    *(u32 *)(fpu + 28 + 4) = 0x80000000u;
    r.edi = cur_thread();
    r.esi = (u32)fpu;
    VMCPD_Set_Thread_State(&r);
    /* The state is in memory now and CR0.TS is set, as after another VM used
     * the FPU. A VxD's own FPU instruction must find it (the Voodoo 3's
     * mini-VDD has some in the driver's mode set, docs/cleanroom/3dfx.md). */
    *(u32 *)(fpu + 28 + 4) = 0;
    __asm__ volatile("fnsave %0\n\tfrstor %0" : "+m"(fpu));
    fpu_line("The VxD's own FNSAVE");
    WANT(*(u16 *)(fpu + 28 + 8) == 0x4000 && *(u32 *)(fpu + 28 + 4) == 0x80000000u);
}

/* How exact time-outs are, VTD_Begin_Min_Int_Period: 20 time-outs of 10 ms, one after another,
 * first as the machine is, then with a timer interrupt every 5 ms */
void timeout_cb(void);
static struct { u32 n, t0, ms, period; } chain[2];
static u32 phase, begin_cf, end_cf, end_again_cf;

static u32 pit_now(void) { struct regs r = {0}; VTD_Get_Real_Time(&r); return r.eax; }
static u32 int_period(void) { struct regs r = {0}; VTD_Get_Interrupt_Period(&r); return r.eax; }

static void next_timeout(void)
{
    struct regs r = { .eax = 10, .esi = (u32)timeout_cb };
    Set_Global_Time_Out(&r);
}

static void chain_start(void)
{
    chain[phase].period = int_period();
    chain[phase].t0 = pit_now();
    next_timeout();
}

u32 timeout(struct regs *f)
{
    (void)f;
    if (++chain[phase].n < 20) {
        next_timeout();
        return 0;
    }
    chain[phase].ms = (pit_now() - chain[phase].t0) / 1193;
    struct regs r = { .eax = 5 };
    if (!phase) {
        VTD_Begin_Min_Int_Period(&r);
        begin_cf = CF(r);
        phase = 1;
        chain_start();
    } else {
        VTD_End_Min_Int_Period(&r);
        end_cf = CF(r);
        r.eax = 5;
        VTD_End_Min_Int_Period(&r);
        end_again_cf = CF(r);
    }
    return 0;
}

static void vtd_result(void)
{
    struct regs r = { .eax = 0 };
    line("Get_Interrupt_Period, ms for 20 time-outs of 10 ms", 3, chain[0].n, chain[0].period, chain[0].ms);
    line("... after Begin_Min_Int_Period 5: carry", 4, begin_cf, chain[1].n, chain[1].period, chain[1].ms);
    line("End_Min_Int_Period: carry, again, period", 3, end_cf, end_again_cf, int_period());
    /* each at the first 5 ms step after its 10 ms, without a request too */
    WANT(chain[0].n == 20 && chain[0].period <= 5 && chain[0].ms >= 190 && chain[0].ms <= 400);
    WANT(chain[1].n == 20 && !begin_cf && !end_cf);
    WANT(chain[1].period <= 5 && chain[1].ms >= 190 && chain[1].ms <= 350);
    VTD_Begin_Min_Int_Period(&r);
    u32 none = CF(r);
    r.eax = 55;
    VTD_Begin_Min_Int_Period(&r);
    line("Begin_Min_Int_Period 0, 55: carry", 2, none, CF(r));
    WANT(none && CF(r));
    struct regs z = { .eax = 0, .esi = (u32)timeout_cb };
    Set_Global_Time_Out(&z);
    line("Set_Global_Time_Out 0 ms: handle", 1, z.esi);
    WANT(!z.esi);
}

void crit_init(void)
{
    struct regs r = { .eax = 0x0101, .ebx = 0x0101, .ecx = 0 };
    V86MMGR_Set_Mapping_Info(&r);
    line("V86MMGR_Set_Mapping_Info: back", 0);
}

u32 _PCI_Read_Config(u32 bus, u32 devfn, u32 offset);
u32 _PCI_Write_Config(u32 bus, u32 devfn, u32 offset, u32 value);

/* the first display card of bus 0 */
static void pci_tests(void)
{
    u32 d = 0;
    while (d < 0x100 && (_PCI_Read_Config(0, d, 0) == ~0u || _PCI_Read_Config(0, d, 0x0B) != 0xFFFFFF03u))
        d++;
    line("a PCI display card: found", 1, d < 0x100);
    if (d == 0x100)                     /* an ISA machine */
        return;
    u32 id = _PCI_Read_Config(0, d, 0), irq = _PCI_Read_Config(0, d, 0x3C);
    u32 odd = _PCI_Read_Config(0, d, 1), high = _PCI_Read_Config(0x100, d + 0x100, 0x102);
    line("its ID from offset 1, and from 102h of bus 100h", 2, odd == (id >> 8 | 0xFF000000u), high == (id >> 16 | 0xFFFF0000u));
    WANT(odd == (id >> 8 | 0xFF000000u) && high == (id >> 16 | 0xFFFF0000u));
    u32 w = _PCI_Write_Config(0, d, 0x3C, 0xFFFFFFA5u), now = _PCI_Read_Config(0, d, 0x3C);
    line("the interrupt line: write, read back", 2, w, now == ((irq & ~0xFFu) | 0xA5));
    WANT(w == 1 && now == ((irq & ~0xFFu) | 0xA5));
    _PCI_Write_Config(0, d, 0x3C, irq);
    WANT(_PCI_Read_Config(0, d, 0x3C) == irq);
}

/* ------------------------------------------------- VGA ports taken over */

extern char vga_own[], vga_chain[];
u32 vga_old;                            /* the VDD's handler of 3C9h */
static u32 own_old[4];                  /* and of 3D0h-3D3h */
static u32 seen[64], nseen;             /* port << 16 | type << 8 | value */
static u32 dac;                         /* writes of 3C9h from the test's VM */
static u32 test_vm;

u32 vga_seen(struct regs *r)
{
    if (r->ebx != test_vm)              /* the desktop */
        return 0;
    if (r->edx == 0x3C9) {
        dac += r->ecx == 4;
        return 0;
    }
    if (nseen < 64)
        seen[nseen++] = r->edx << 16 | r->ecx << 8 | (r->ecx == 4 ? r->eax & 0xFF : 0);
    if (r->ecx == 0)
        r->eax = 0xA5B6C700 | (r->edx & 15) << 4 | 0xE;
    return 0;
}

static struct regs take(u32 port, const void *fn)
{
    struct regs r = { .edx = port, .ecx = (u32)fn };
    VDD_Takeover_VGA_Port(&r);
    return r;
}

static void vga_take(void)
{
    struct regs a = take(0x2C0, vga_own), b = take(0x3BF, vga_own), c = take(0x3E0, vga_own);
    line("Takeover_VGA_Port of 2C0h, 3BFh, 3E0h: carry", 3, CF(a), CF(b), CF(c));
    WANT(CF(a) && CF(b) && CF(c) && a.ecx == (u32)vga_own);
    for (u32 i = 0; i < 4; i++) {
        a = take(0x3D0 + i, vga_own);
        own_old[i] = a.ecx;
        WANT(!CF(a) && a.edx == 0x10 + i && a.ecx && a.ecx != (u32)vga_own);
    }
    a = take(0x3D0, vga_own);
    line("3D0h again: carry, gives the first taker back", 2, CF(a), a.ecx == (u32)vga_own);
    WANT(!CF(a) && a.ecx == (u32)vga_own);
    a = take(0x3C9, vga_chain);
    vga_old = a.ecx;
    WANT(!CF(a) && a.ecx);
}

static void vga_release(void)
{
    for (u32 i = 0; i < 4; i++)
        take(0x3D0 + i, (void *)own_old[i]);
    struct regs r = take(0x3C9, (void *)vga_old);
    line("3C9h given back: carry, ours returned", 2, CF(r), r.ecx == (u32)vga_chain);
    WANT(!CF(r) && r.ecx == (u32)vga_chain);
}

static int windowed(u32 vm)
{
    struct regs r = {0};
    VDD_Get_VM_Info(&r);
    return r.edi != vm;
}

/* what the program's port instructions gave: DX = the step, EAX = the
 * value; in a window every byte comes to the taker, full screen none */
static void vga_step(u32 step, u32 value, u32 vm)
{
    static const struct { u32 n, value; u32 ev[8]; } plan[] = {
        { 7, 0, { 0x3D00444, 0x3D10433, 0x3D20422, 0x3D30411, 0x3D00444, 0x3D10433, 0x3D00477 } },
        { 1, 0x9988770E, { 0x3D00000 } },
        { 2, 0x99881E0E, { 0x3D00000, 0x3D10000 } },
        { 4, 0x3E2E1E0E, { 0x3D00000, 0x3D10000, 0x3D20000, 0x3D30000 } },
        { 8, 0x1E0E1E0E, { 0x3D00401, 0x3D10402, 0x3D00403, 0x3D10404, 0x3D00000, 0x3D10000, 0x3D00000, 0x3D10000 } },
    };
    int w = windowed(vm);
    line("a DOS program's ports: step, in a window, value, bytes seen", 4, step, w, value, nseen);
    if (step < 5 && w) {
        WANT(nseen == plan[step].n && (!step || value == plan[step].value));
        for (u32 i = 0; i < nseen && i < plan[step].n; i++)
            WANT(seen[i] == plan[step].ev[i]);
    } else if (step < 5) {
        WANT(!nseen);
    } else {                            /* 5: colour 40h through the ports, 6: a mode set */
        line("writes of 3C9h", 1, dac);
        WANT(step == 5 ? dac == (w ? 3 : 0) : dac >= 0x40 * 3);
    }
    nseen = dac = 0;
}

void init_complete(void)
{
    pci_tests();
    vdmad_tests();
    small_tests();
    perf_tests();
    range_tests();
    node_tests();
    cfg_calls = 0;
    create_started();
}

void api(u32 *c, u32 vm)
{
    switch (c[7] & 0xFFFF) {
    case 2:
        test_vm = vm;
        vga_take();
        nseen = dac = 0;
        return;
    case 3:
        vga_step(c[5] & 0xFFFF, c[4], vm);
        return;
    case 4:
        vga_release();
        return;
    }
    if (!(c[7] & 0xFFFF)) {
        vmcpd_vm(cur_vm());
        started_node();
        chain_start();
        return;
    }
    vtd_result();
    line("the program's ST(0) after Set_Thread_State: high word", 1, c[4] & 0xFFFF);
    WANT((c[4] & 0xFFFF) == 0x4000);
    line("after Enable: calls", 1, cfg_calls);
    started_power();
    started_end();
    str(bad ? "DEVTEST: FAIL\r\n" : "DEVTEST: PASS\r\n");
}
