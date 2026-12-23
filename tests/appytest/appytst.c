/* APPYTST.VXD, the C part (appytst.asm): application time of the SHELL
 * device, posted messages, and VMM's Set_Thread_Time_Out,
 * Get/Set_Time_Slice_Granularity and VMM_GetDDBList.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "appytest.h"
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef unsigned long long u64;

#define CAAFL_RING0 1
#define CAAFL_TIMEOUT 2
#define LPTR 0x40
#define LMEM_STRING 0x10000
#define DLL "APPYDRV.DRV"

struct rr { u32 eax, ebx, ecx, edx, esi, edi, cf; };
u32 shell_post_message(u32 hwnd, u32 msg, u32 wp, u32 lp, void (*cb)(u32 rc, u32 ref), u32 ref);
u32 shell_call_at_appy_time(void (*cb)(u32 ref, u32 flags), u32 ref, u32 flags, u32 ms);
void shell_cancel_appy_time(u32 h);
u32 shell_query_appy_time(void);
u32 shell_execute(const void *packet);
u32 cm_broadcast(u32 event, const void *data, u32 fl);
void vwin32_set_event(struct rr *r);
void vwin32_wait(struct rr *r);
void vwin32_wait_multiple(struct rr *r);
void vwin32_error_box(struct rr *r);
u64 shell_local_alloc_ex(u32 fl, u32 n, const void *buf);
void shell_local_free(u32 p);
u32 shell_load_library(const char *dll);
void shell_free_library(u32 h);
u32 shell_get_proc_address(u32 h, const char *name);
u32 shell_call_dll(const char *dll, const char *proc, u32 n, const void *args);
void get_slice(struct rr *r);
void set_slice(struct rr *r);
void set_thread_time_out(struct rr *r);
void get_cur_thread(struct rr *r);
void get_ddb_list(struct rr *r);
void thread_timeout_cb(void);
void get_cur_vm(struct rr *r);
void allocate_v86_call_back(struct rr *r);
void simulate_int(struct rr *r);
void simulate_far_call(struct rr *r);
void begin_nest_v86_exec(struct rr *r);
void resume_exec(struct rr *r);
void end_nest_exec(struct rr *r);
void save_client_state(struct rr *r);
void restore_client_state(struct rr *r);
void v86_cb(void);

static struct appy_results res;
static struct appy_start in;

static void event(struct appy_event *e, u32 a, u32 b)
{
    e->seq = ++res.seq;
    e->a = a;
    e->b = b;
}

static void cb_never(u32 ref, u32 fl) { event(&res.never, ref, fl); }
static void cb_ring0(u32 ref, u32 fl) { event(&res.ring0, ref, fl); }
static void cb_timeout(u32 ref, u32 fl) { event(&res.timeout, ref, fl); }
static void cb_late(u32 ref, u32 fl) { event(&res.late, ref, fl); }
static void cb_nested(u32 ref, u32 fl) { event(&res.nested, ref, fl); }
static void cb_post(u32 rc, u32 ref) { event(&res.post, rc, ref); }
static void cb_badpost(u32 rc, u32 ref) { event(&res.badpost, rc, ref); }
static void cb_badpost2(u32 rc, u32 ref) { event(&res.badpost2, rc, ref); }
static void cb_null(u32 rc, u32 ref) { event(&res.null, rc, ref); }

void thread_timeout(u32 ref, u32 thread) { event(&res.timer, ref, thread); }

static u32 wait1(u32 h, u32 ms)
{
    struct rr r = { .ebx = h, .edx = ms };
    vwin32_wait(&r);
    return r.eax;
}

static u32 wait2(int all, u32 ms)
{
    u32 h[2] = { in.ev, in.manual };
    struct rr r = { .eax = all ? 0xFF00 : 0, .ecx = 2, .edx = ms, .esi = (u32)h };
    vwin32_wait_multiple(&r);
    return r.eax;
}

static void set(u32 h)
{
    struct rr r = { .eax = h };
    vwin32_set_event(&r);
}

static void waits(void)
{
    res.w_unset = wait1(in.ev, 30);
    set(in.ev);
    res.w_set = wait1(in.ev, 0);
    res.w_taken = wait1(in.ev, 0);
    set(in.manual);
    res.w_second = wait2(0, 0);
    res.w_all_out = wait2(1, 30);
    set(in.ev);
    res.w_all = wait2(1, 0);
    res.w_all_after = wait2(0, 0);
}

static struct shex { u32 total, size, op, file, params, dir, env, show; char s[300]; } shex;

static u32 execute(const char *file, const char *params)
{
    u32 n = 0;
    shex.size = 32;
    shex.file = 32;
    while ((shex.s[n++] = *file++))
        ;
    shex.params = 32 + n;
    while ((shex.s[n++] = *params++))
        ;
    shex.total = 32 + n;
    shex.show = 7;                      /* SW_SHOWMINNOACTIVE */
    return shell_execute(&shex);
}

/* Retry, Cancel (the default), Close */
static void cb_box(u32 ref, u32 fl)
{
    static struct { u32 resp; u16 b3, b2, b1; const char *caption, *text; } __attribute__((packed)) box = {
        0x55, 8, 0x8002, 5, "APPYTEST box", "Press Enter: Cancel is the default button."
    };
    struct rr r = { .ebx = (u32)&box };
    (void)ref; (void)fl;
    for (const char *s = "APPYTEST: error box up\r\n"; *s; s++)
        __asm__ volatile("outb %0, $0xE9" :: "a"(*s));
    vwin32_error_box(&r);
    res.box_resp = box.resp;
    res.box = r.eax;
    res.in_box = 2;
}

static void cb_main(u32 ref, u32 fl)
{
    /* Pascal: the last argument first. AppyAdd(WORD a, DWORD b) */
    static const struct { u32 b; u16 a; } __attribute__((packed)) add = { 0x00010002, 0x0300 };
    static const u8 text[] = "Happy";
    u16 ms = 300;
    event(&res.main, ref, fl);
    res.available_in = shell_query_appy_time();
    res.h = shell_load_library(DLL);
    res.h_missing = shell_load_library("NOTTHERE.DLL");
    res.p_name = shell_get_proc_address(res.h, "APPYADD");
    res.p_ord = shell_get_proc_address(res.h, (const char *)2);
    res.p_missing = shell_get_proc_address(res.h, "NOTTHERE");
    res.r_name = shell_call_dll(DLL, "APPYADD", sizeof add, &add);
    res.r_ord = shell_call_dll(DLL, (const char *)2, sizeof add, &add);
    res.r_raw = shell_call_dll(0, (const char *)res.p_name, sizeof add, &add);
    res.r_missing_dll = shell_call_dll("NOTTHERE.DLL", "APPYADD", sizeof add, &add);
    res.r_missing_proc = shell_call_dll(DLL, "NOTTHERE", 0, 0);
    u64 p = shell_local_alloc_ex(LPTR | LMEM_STRING, 0, text);
    res.s_ptr = (u32)p;
    res.s_lin = (u32)(p >> 32);
    if (res.s_lin)
        res.s_text = *(const u32 *)res.s_lin;
    res.s_result = shell_call_dll(DLL, "APPYSTR", 4, &res.s_ptr);
    shell_local_free(res.s_ptr);
    p = shell_local_alloc_ex(LPTR, 100, 0);
    res.z_ptr = (u32)p;
    res.z_lin = (u32)(p >> 32);
    for (u32 i = 0; res.z_lin && i < 100; i++)
        res.z_or |= ((const u8 *)res.z_lin)[i];
    shell_local_free(res.z_ptr);
    shell_call_at_appy_time(cb_nested, 0x99, 0, 0);
    shell_call_at_appy_time(cb_late, 0x88, CAAFL_TIMEOUT, 50);
    res.in_call = 1;
    res.sleep = shell_call_dll(DLL, "APPYWAIT", 2, &ms);
    res.in_call = 0;
    res.enabled = shell_call_dll(DLL, "APPYENABLED", 0, 0);
    res.refused = shell_call_dll(DLL, "APPYREFUSED", 0, 0);
    res.in_wait = 1;
    res.w_ring3 = wait1(in.ev, 5000);
    res.x_missing = execute("C:\\NOTTHERE.EXE", "");
    res.x_self = execute(in.path, "/X");
    shell_free_library(res.h);
    shell_call_at_appy_time(cb_box, 0, 0, 0);
    res.finished = ++res.seq;
}

/* V86 code run for a client in protected mode, as Sony's SXBIOS.VXD calls
 * the BIOS: an interrupt and a far call */
static void nest(void)
{
    enum { EAX = 7, EIP = 9, CS = 10, EFLAGS = 11, ESP = 12, SS = 13 };     /* client registers */
    static u8 saved[128];
    struct rr r = {0};
    get_cur_vm(&r);
    volatile u32 *c = *(volatile u32 **)(r.ebx + 8);
    u32 eax = c[EAX], eip = c[EIP], cs = c[CS] & 0xFFFF, esp = c[ESP], ss = c[SS] & 0xFFFF;
    struct rr cb = { .esi = (u32)v86_cb, .edx = 0x5678 };
    allocate_v86_call_back(&cb);
    res.nest_before = c[EFLAGS];
    r.edi = (u32)saved;
    save_client_state(&r);
    begin_nest_v86_exec(&r);
    res.nest_in = c[EFLAGS];
    r.eax = 0x12;
    simulate_int(&r);
    resume_exec(&r);
    res.nest_kb = c[EAX] & 0xFFFF;
    r.ecx = cb.eax >> 16;
    r.edx = cb.eax & 0xFFFF;
    simulate_far_call(&r);
    resume_exec(&r);
    res.nest_far = c[EAX] & 0xFFFF;
    end_nest_exec(&r);
    r.esi = (u32)saved;
    restore_client_state(&r);
    res.nest_after = c[EFLAGS];
    res.nest_same = c[EAX] == eax && c[EIP] == eip && (c[CS] & 0xFFFF) == cs && c[ESP] == esp && (c[SS] & 0xFFFF) == ss;
}

static void start(const struct appy_start *p)
{
    struct rr r = {0};
    in = *p;
    waits();
    /* a device of no type any program knows arrives; then: the list of devices changed */
    u32 dev[5] = { sizeof dev, 0, 0, 0x41505059, 0x1234 };
    res.told = cm_broadcast(0x8000, dev, 0) << 8;
    res.told |= cm_broadcast(7, 0, 0);
    get_slice(&r);
    res.slice = r.eax;
    r.eax = 7;
    set_slice(&r);
    get_slice(&r);
    res.slice_set = r.eax;
    r.eax = res.slice;
    set_slice(&r);
    get_slice(&r);
    res.slice_back = r.eax;

    get_ddb_list(&r);
    const u32 *ddb = (const u32 *)r.eax;
    if (ddb)
        res.ddb_first = ((const u16 *)ddb)[3];
    for (; ddb && res.ddbs < 500; ddb = (const u32 *)ddb[0]) {
        res.ddbs++;
        res.ddb_self |= ((const u16 *)ddb)[3] == 0x7A5D;
    }

    nest();

    get_cur_thread(&r);
    res.thread = r.edi;
    r.eax = 30;
    r.edx = 0xAA;
    r.esi = (u32)thread_timeout_cb;
    set_thread_time_out(&r);
    res.timer_ok = r.esi != 0;

    res.available = shell_query_appy_time();
    shell_cancel_appy_time(shell_call_at_appy_time(cb_never, 0x11, 0, 0));
    shell_cancel_appy_time(0);
    shell_call_at_appy_time(cb_main, 0x1234, 0, 0);
    shell_call_at_appy_time(cb_ring0, 0x55, CAAFL_RING0, 0);
    shell_call_at_appy_time(cb_timeout, 0x66, CAAFL_TIMEOUT, 10000);
    shell_post_message(in.hwnd, APPY_MSG, 0x1111, 0x22223333, cb_post, 0x77);
    shell_post_message(in.gone, APPY_MSG, 0, 0, cb_badpost, 0x78);
    shell_post_message(0x0003, APPY_MSG, 0, 0, cb_badpost2, 0x7A);
    shell_post_message(0, 0, 0, 0, cb_null, 0x79);
}

/* DIOCParams: code at 0Ch, input at 10h, output at 18h, its size at 1Ch,
 * bytes returned at 20h */
u32 dioc(const u32 *p)
{
    switch (p[3]) {
    case 0:                             /* DIOC_OPEN */
        return 0;
    case APPY_START:
        start((const struct appy_start *)p[4]);
        return 0;
    case APPY_READ:
        for (u32 i = 0; i < sizeof res / 4 && i < p[7] / 4; i++)
            ((u32 *)p[6])[i] = ((const u32 *)&res)[i];
        if (p[8])
            *(u32 *)p[8] = sizeof res;
        return 0;
    }
    return p[3] == 0xFFFFFFFFu ? 0 : 1;
}
