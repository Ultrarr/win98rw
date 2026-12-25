/* SPDX-License-Identifier: GPL-2.0-or-later
 * Calls of file system drivers that do not stop the machine
 * (docs/cleanroom/ifsmgr.md, section 11).
 *
 * A file system driver written for Windows 98 (VFAT.VXD) waits inside its
 * calls: it sends requests to IOS and blocks until they are done. The
 * kernel has one stack, so such a wait held every thread and every VM. A
 * read, write or commit, or a call that reads directories (open, search,
 * rename: struct fsd_job), that a caller makes where it may wait (kio.c)
 * therefore runs on a ring-0 stack of its own. Where the driver waits, that
 * stack is left as it is (the call is parked), the caller is given up as
 * for any wait for the disk, and others run. The caller makes its call
 * again when what it waits for has happened, and goes on with the parked
 * one; when that returns, the caller takes its result.
 *
 * One call is parked at a time, and the driver never sees another call
 * before it has returned: a caller that may wait does so for its turn, the
 * highest priority first and equal ones in the order they came. A caller
 * that may not (a call inside a system DLL, an event, the end of a program)
 * has the parked call go on to its end first, with everybody waiting, as
 * all calls did before.
 *
 * What a program gave or gets is copied: a parked call may go on while
 * another program's memory is mapped, or after its caller has ended. The
 * timer takes such a call to its end. Without memory for the copy or the
 * stack the call is made the old way. */
#include "kernel.h"
#include "vmmint.h"
#include "kfs.h"
#include "ios.h"
#include "ifs.h"
#include "dpmi.h"

#define STACK_SIZE 8192u
#define STACK_MARK 0x53445346u          /* "FSDS" at the stack's end */
#define FILL 0xA5A5A5A5u                /* what no call has reached yet */
#define BUF_MAX 65536u                  /* a DOS program's write; KERNEL32 asks for 32 KiB at a time */
#define TURN_MS 10                      /* our choice: requests go on for so long before the others' turn */
#define PART_MS 20                      /* our choice: the same inside one request */
#define KEEP_MS 500                     /* our choice: the stack's memory stays so long after a call */
#define LEFT_MS 200                     /* our choice: a call nobody goes on with is the timer's then */
#define MAX_TURN 32

#define OWNER_THREAD 0x10000u
#define OWNER_VM 0x20000u

struct req {
    struct req *next;                   /* of the finished ones, not yet taken */
    u32 owner;                          /* 0: it ended, nobody takes the result */
    u8 op, done, ran;                   /* ran: others did while it was parked */
    u32 h, open, pos, n, got;
    u32 flush;                          /* FSD_JOB: drives (bits) it changed, written out before it ends */
    int k;
    u32 buf[];
};
static struct req *cur, *finished;

static struct {
    u32 *stack, esp, kesp;
    void *guard;                        /* its call into the mini-VDD (vmm_guard_swap) */
    struct vm *vm;                      /* the caller's: what the driver is told is the current one */
    u32 pid[2];                         /* and its range_dos and range_win32 */
    u8 on;                              /* its stack is the one we run on */
    u8 why;                             /* FSD_*: what it was parked for */
    u8 crowded;                         /* others wanted their last turn */
    u32 gen;                            /* kio_gen then */
    u32 at, turn;                       /* vtd_ms when it was left, when the others last had their turn */
    u32 events, nest;                   /* those at work on the stack we came from */
    u32 took;                           /* ms of its last step */
    u32 held, holder;                   /* ms of the steps for this caller since it last let others in */
    u32 deepest;
} s;

/* those who wait for their turn, in the order they came */
static struct { u32 owner, prio, seen; } turn[MAX_TURN];
static u32 nturn;

static u32 to_flush;                    /* drives (bits) whose volume a call changed */
static u8 later;                        /* the running call has them flushed after it, or the timer has */
static u32 changer;                     /* the caller of that call; 0: it may not wait */

struct vm *fsd_vm(void) { return s.on ? s.vm : NULL; }
u32 fsd_pid(int win32) { return s.on ? s.pid[win32] : win32 ? range_win32() : range_dos(); }
int fsd_parked(void) { return cur && !s.on; }
int fsd_busy(void) { return cur != NULL; }

/* the running caller, if it may wait here; else 0 */
static u32 caller(u32 *prio)
{
    *prio = 0;
    if (kio_off())
        return 0;
    if (kio_ctx.kind == KIO_THREAD)
        return OWNER_THREAD + dpmi_ct_cur(prio);
    return kio_ctx.kind == KIO_VMK ? OWNER_VM + vm_cur->id : 0;
}

/* ------------------------------------------------------------ the stack */

static void flush_now(u32 drives)
{
    for (u32 d = 0; d < 26; d++)
        if (drives >> d & 1)
            ifs_vol_flush(d);
}

/* is what the search found an entry for a DOS program's pattern? */
static int wanted(const struct fsd_job *j)
{
    return !j->match || (fat_match(j->pat, j->f.name83, 11) && fat_attr_ok(j->f.attr, j->want));
}

static void job(struct fsd_job *j)
{
    int lfn = j->who != IFS_DOS;
    switch (j->op) {
    case JOB_OPEN:
        j->k = ifs_open(j->a, j->arg[0], j->arg[1], j->arg[2], (int)j->who, &j->h, &j->out[0]);
        /* MSCDEX opens a CD's file for writing too, and writes fail (DOS
         * installers open their CD files read/write) */
        if (!lfn && j->k == E_ACC && (j->arg[0] & 3) && j->arg[1] == 0x01 && ios_drive_cd((u32)(j->a[0] - 'A')))
            j->k = ifs_open(j->a, j->arg[0] & ~3u, j->arg[1], j->arg[2], (int)j->who, &j->h, &j->out[0]);
        break;
    case JOB_GETATTR: j->k = ifs_getattr(j->a, &j->f.attr, &j->f.size, &j->f.datetime); break;
    case JOB_SETATTR: j->k = ifs_setattr(j->a, j->arg[0]); break;
    case JOB_DELETE: j->k = ifs_delete(j->a, lfn); break;
    case JOB_DIR: j->k = ifs_dir(j->a, (int)j->arg[0], lfn); break;
    case JOB_RENAME: j->k = ifs_rename(j->a, j->b, lfn); break;
    case JOB_FIRST:
        if ((j->k = ifs_find_first(j->a, j->arg[0], &j->h, &j->f)) != 0)
            break;
        ifs_owner(j->h, (int)j->who);
        while (!j->k && !wanted(j))
            j->k = ifs_find_next(j->h, &j->f);
        if (j->k)
            ifs_close(j->h);
        break;
    case JOB_NEXT:
        do
            j->k = ifs_find_next(j->h, &j->f);
        while (!j->k && !wanted(j));
        break;
    case JOB_SPACE: j->k = ifs_space(j->arg[0], &j->out[0], &j->out[1], &j->out[2], &j->out[3]); break;
    case JOB_VOLUME:
        if (!(j->k = ifs_label(j->arg[0], j->f.name83, &j->out[0])))
            ifs_volinfo(j->arg[0], &j->out[1], &j->out[2]);
        break;
    case JOB_FLUSH: flush_now(j->arg[0]); break;
    }
}

/* the handle that the call made for its caller, 0: none */
static u32 job_handle(const struct req *q)
{
    const struct fsd_job *j = (const struct fsd_job *)q->buf;
    return q->op == FSD_JOB && !j->k && (j->op == JOB_OPEN || j->op == JOB_FIRST) ? j->h : 0;
}

/* What the call left: requests that the driver did not wait for, a
 * removable disk's changes and the handle of a caller that has ended. Its
 * end comes in the same turn as the last look. */
static void rest_of(struct req *q)
{
    u32 h = job_handle(q);
    for (;;) {
        while (ios_later())
            ;
        if (q->flush) {
            u32 drives = q->flush;
            q->flush = 0;
            flush_now(drives);
        } else if (h && !q->owner) {
            ifs_close(h);
            h = 0;
        } else
            return;
    }
}

static void body(void)
{
    struct req *q = cur;
    q->got = 0;
    if (q->op == FSD_COMMIT)
        q->k = ifs_commit(q->h);
    else if (q->op == FSD_FLUSH)
        flush_now(q->h);
    else if (q->op == FSD_JOB)
        job((struct fsd_job *)q->buf);
    else if (q->op != FSD_REST)
        q->k = ifs_rw(q->h, q->pos, q->buf, q->n, q->op == FSD_WRITE, &q->got);
    rest_of(q);
    q->done = 1;
    k_stack_switch(&s.esp, s.kesp);
    panic("ifs: a finished call went on");
}

static void unlink_req(struct req *q)
{
    for (struct req **p = &finished; *p; p = &(*p)->next)
        if (*p == q) {
            *p = q->next;
            return;
        }
}

/* the parked call goes on until it is parked again or returns */
static void step(void)
{
    struct kio_ctx c = kio_ctx;
    struct regs *armed = client_disarm(NULL);
    void *g = vmm_guard_swap(s.guard);
    u32 t0 = vtd_ms();
    kio_ctx.kind = KIO_NONE;
    s.events = vxd_events;
    s.nest = (u32)vmm_nesting();
    s.on = 1;
    k_stack_switch(&s.kesp, s.esp);
    s.on = 0;
    kio_ctx = c;
    s.guard = vmm_guard_swap(g);
    client_disarm(armed);
    s.at = vtd_ms();
    s.took = s.at - t0;
    s.held += s.took;
    if (s.stack[0] != STACK_MARK)
        panic("ifs: a file system driver's call ran out of stack");
    if (!cur->done)
        return;
    struct req *q = cur;
    cur = NULL;
    if (q->owner) {
        q->next = finished;
        finished = q;
    } else
        heap_free(q);
    removable_hint();
    kio_wake();                         /* the next one's turn */
}

static int begin(struct req *q)
{
    if (!s.stack) {
        if (!(s.stack = heap_alloc(STACK_SIZE, 0)))
            return 0;
        for (u32 i = 1; i < STACK_SIZE / 4; i++)
            s.stack[i] = FILL;
        s.stack[0] = STACK_MARK;
    }
    u32 *sp = s.stack + STACK_SIZE / 4;
    *--sp = 0;                          /* no return address */
    *--sp = (u32)body;
    for (int i = 0; i < 4; i++)
        *--sp = 0;                      /* EBP, EBX, ESI, EDI */
    s.esp = (u32)sp;
    s.guard = NULL;
    s.vm = vm_cur;
    s.pid[0] = range_dos();
    s.pid[1] = range_win32();
    s.why = FSD_TURN;
    cur = q;
    sched_hint.removable = 1;           /* a close waits for its turn too (KERNEL32's CLOSE_AHEAD) */
    return 1;
}

/* a wait with the CPU halted: nobody else can run, or may */
static void rest(void)
{
    if (kio_gen != s.gen)
        return;
    vm_tick_waits();
    if (s.why == FSD_DISK)
        ata_waiting++;
    __asm__ volatile("sti; hlt; cli" ::: "memory");
    if (s.why == FSD_DISK)
        ata_waiting--;
}

/* ------------------------------------------ from the driver's own calls */

/* May the running code be parked? Not inside an event or a time-out that
 * began on this stack: the others would have to do without them. */
int fsd_may_park(void) { return s.on && vxd_events == s.events && (u32)vmm_nesting() == s.nest; }

/* A place where a driver waits (IFSMgr_Block, a synchronous IOS request, a
 * semaphore): 1 if something else than halting the CPU was done about it.
 * The caller looks at its condition again. */
int fsd_wait(void)
{
    if (fsd_may_park()) {
        if (!ios_later())
            fsd_park(FSD_WAIT, kio_gen);
        return 1;
    }
    if (s.on)
        return ios_later();
    if (!cur)
        return ios_later();
    /* an event waits for what the parked call has */
    step();
    if (cur && s.why != FSD_TURN)
        rest();
    return 1;
}

/* in such a call, and others want the CPU: time for their turn, though a
 * request to a disk has begun? */
int fsd_crowded(void) { return s.crowded && vtd_ms() - s.turn >= PART_MS && fsd_may_park(); }

/* why: FSD_TURN (it can go on at once), FSD_WAIT (something happens: see
 * fsd_happened) or FSD_DISK (a request of kio.c's), after gen */
void fsd_park(u32 why, u32 gen)
{
    if (why == FSD_TURN && vtd_ms() - s.turn < TURN_MS)
        return;
    s.why = (u8)why;
    s.gen = gen;
    k_stack_switch(&s.esp, s.kesp);
}

/* a wakeup, the end of a request: the parked call may go on */
void fsd_happened(void)
{
    if (cur && !s.on)
        kio_wake();
}

/* --------------------------------------------------------- the callers */

/* The parked call to its end, everybody waiting: before a call that may
 * not wait for its turn */
void fsd_settle(void)
{
    while (cur && !s.on) {
        step();
        if (cur && s.why != FSD_TURN)
            rest();
    }
}

static void turn_out(u32 i)
{
    for (nturn--; i < nturn; i++)
        turn[i] = turn[i + 1];
    if (nturn)
        kio_wake();                     /* the next in turn may sleep since before this one's */
}

static u32 turn_of(u32 owner)
{
    u32 i = 0;
    while (i < nturn && turn[i].owner != owner)
        i++;
    return i;
}

/* is somebody in front of owner? One who does not come though nothing is
 * under way any more (it was suspended) loses its place. */
static int behind(u32 owner, u32 prio)
{
    u32 now = vtd_ms_seen(), me = turn_of(owner);
    for (u32 i = 0; i < nturn; i++) {
        if (i == me || turn[i].prio < prio || (turn[i].prio == prio && i > me))
            continue;
        if (now - turn[i].seen <= LEFT_MS || now - s.at <= LEFT_MS)
            return 1;
        turn_out(i--);
        me = turn_of(owner);
    }
    return 0;
}

/* a call nobody waits for: a flush, or the requests that a driver sent
 * while no call was under way (VFAT writes behind) */
static int begin_own(u32 op, u32 drives)
{
    struct req *q = heap_alloc(sizeof *q, 1);
    if (!q)
        return 0;
    q->op = (u8)op;
    q->h = drives;
    if (begin(q))
        return 1;
    heap_free(q);
    return 0;
}

/* A file system driver's call is about to be made for the caller of r: is
 * it its turn? 1: no, and r is someone else now. */
int fsd_gate(struct regs *r)
{
    u32 prio, me = caller(&prio), i;
    if (!me)
        return 0;                       /* call() settles */
    while (cur ? cur->owner != me : behind(me, prio)) {
        if ((i = turn_of(me)) == nturn && nturn < MAX_TURN)
            turn[nturn++].owner = me;
        if (i < MAX_TURN) {
            turn[i].prio = prio;
            turn[i].seen = vtd_ms_seen();
        }
        if (cur && !cur->owner) {       /* what nobody waits for: its end is this caller's */
            s.turn = vtd_ms();
            step();
            if (!cur)
                continue;
            s.crowded = kio_wait(r, s.gen, s.why) == KIO_SWITCHED;
            if (s.crowded)
                return 1;
            continue;
        }
        if (kio_give(r, kio_gen))
            return 1;
        if (!cur)
            break;                      /* nobody else can run */
        step();
        if (cur && s.why != FSD_TURN)
            rest();
    }
    if ((i = turn_of(me)) < nturn)
        turn_out(i);
    return 0;
}

static struct req *mine(u32 owner)
{
    if (cur && cur->owner == owner)
        return cur;
    struct req *q = finished;
    while (q && q->owner != owner)
        q = q->next;
    return q;
}

int fsd_has(u32 op, u32 h)
{
    u32 prio, me = caller(&prio);
    struct req *q = me ? mine(me) : NULL;
    return q && q->op == op && q->h == h;
}

static void forget(struct req *q)
{
    if (q == cur)
        q->owner = 0;                   /* it goes on to its end all the same */
    else {
        u32 h = job_handle(q);
        unlink_req(q);
        heap_free(q);
        if (h)
            ifs_close(h);
    }
}

/* The caller's own call to its end; 1: r is someone else now, and the caller
 * comes again */
static int go_on(struct regs *r, struct req *q)
{
    if (s.holder != q->owner) {
        s.holder = q->owner;
        s.held = 0;
    }
    while (!q->done) {
        if (s.why == FSD_TURN)
            s.turn = vtd_ms();
        step();
        if (q->done) {
            /* a program that makes many short calls is due a turn of the others too */
            if (s.held < TURN_MS || kio_wait(r, kio_gen, FSD_TURN) != KIO_SWITCHED)
                break;
            s.held = 0;
            q->ran = 1;
            return 1;
        }
        s.crowded = kio_wait(r, s.gen, s.why) == KIO_SWITCHED;
        if (s.crowded) {
            s.held = 0;
            q->ran = 1;
            return 1;
        }
    }
    unlink_req(q);
    return 0;
}

/* op on n bytes at pos of the file h of a driver, for the caller of r. 1: r
 * is someone else now and the call is made again. Else *k and *got are the
 * result; ran (may be NULL): others ran meanwhile. */
int fsd_call(struct regs *r, u32 op, u32 h, u32 pos, void *buf, u32 n, u32 *got, int *k, int *ran)
{
    u32 prio, me = caller(&prio), open = ifs_opened(h);
    struct req *q = me ? mine(me) : NULL;
    if (ran)
        *ran = 0;
    if (q && (q->op != op || q->h != h || q->n != n)) {
        forget(q);                      /* the caller was made to do something else */
        q = NULL;
    }
    if (!q) {
        if (fsd_gate(r))
            return 1;
        if (!me || !open || n > BUF_MAX || !(q = heap_alloc(sizeof *q + n, 0)))
            goto old_way;
        memset(q, 0, sizeof *q);
        q->owner = me;
        q->op = (u8)op;
        q->h = h;
        q->open = open;
        q->pos = pos;
        q->n = n;
        if (op == FSD_WRITE)
            memcpy(q->buf, buf, n);
        if (!begin(q)) {
            heap_free(q);
            goto old_way;
        }
    }
    if (go_on(r, q))
        return 1;
    *k = q->k;
    *got = q->got;
    if (op == FSD_READ)
        memcpy(buf, q->buf, q->got);
    if (ran)
        *ran = q->ran;
    u32 *at = q->open == open && op != FSD_COMMIT ? ifs_pos(h) : NULL;     /* Win32's */
    if (at)
        *at = q->pos + q->got;
    heap_free(q);
    return 0;
old_way:
    *got = 0;
    if (op == FSD_COMMIT)
        *k = ifs_commit(h);
    else {
        *k = ifs_rw(h, pos, buf, n, op == FSD_WRITE, got);
        u32 *at = ifs_pos(h);
        if (at)
            *at = pos + *got;
    }
    return 0;
}

/* ---------------------------------------------- calls with directories */

void fsd_job_init(struct fsd_job *j, u32 op, u32 who)
{
    memset(j, 0, __builtin_offsetof(struct fsd_job, a));
    j->a[0] = j->b[0] = j->f.lname[0] = 0;
    j->op = op;
    j->who = who;
}

static int same(const void *a, const void *b, u32 n)
{
    const u8 *p = a, *q = b;
    while (n && *p == *q)
        n--, p++, q++;
    return !n;
}

/* what the callers give: up to the results, and the paths */
static int same_job(const struct fsd_job *a, const struct fsd_job *b)
{
    return (a->op != JOB_NEXT || a->h == b->h) && same(a, b, __builtin_offsetof(struct fsd_job, h)) &&
           same(a->arg, b->arg, __builtin_offsetof(struct fsd_job, k) - __builtin_offsetof(struct fsd_job, arg)) &&
           same(a->a, b->a, (u32)strlen(b->a) + 1) && same(a->b, b->b, (u32)strlen(b->b) + 1);
}

/* j for the caller of r. 1: r is someone else now, and the call is made
 * again with the same j. Else j has its results. */
int fsd_job(struct regs *r, struct fsd_job *j)
{
    u32 prio, me = caller(&prio);
    struct req *q = me ? mine(me) : NULL;
    if (q && (q->op != FSD_JOB || !same_job((struct fsd_job *)q->buf, j))) {
        forget(q);
        q = NULL;
    }
    if (!q) {
        if (fsd_gate(r))
            return 1;
        /* a new disk is mounted here, with everybody waiting */
        if (!me || !ifs_job_driver(j) || !(q = heap_alloc(sizeof *q + sizeof *j, 1))) {
            job(j);
            return 0;
        }
        q->owner = me;
        q->op = FSD_JOB;
        memcpy(q->buf, j, sizeof *j);
        if (!begin(q)) {
            heap_free(q);
            job(j);
            return 0;
        }
    }
    if (go_on(r, q))
        return 1;
    memcpy(j, q->buf, sizeof *j);
    heap_free(q);
    return 0;
}

/* ------------------------------------------- flushes of removable disks */

/* What a call changed on a removable disk (a file made, closed, deleted)
 * goes out before the caller hears of the end, and the others run: the call
 * is not made twice, its registers are kept with the flush. */
struct answer {
    struct regs in, out;                /* as the call came, and its result */
    int k;                              /* what its handler returned */
};

/* before a call that may change a disk. win32: KERNEL32's; one that may not
 * wait leaves the flush to the timer's next tick, and the program's API
 * waits for that before it returns (FLUSH_BEHIND) */
void fsd_flush_begin(int win32)
{
    u32 prio;
    changer = caller(&prio);
    later = changer || (win32 && !kio_off());
}

/* drive d's volume changed; 0: the caller has to flush it */
int fsd_flush_soon(u32 d)
{
    if (s.on && cur->op == FSD_JOB) {
        cur->flush |= 1u << d;
        return 1;
    }
    if (!later)
        return 0;
    to_flush |= 1u << d;
    sched_hint.removable = 1;           /* KERNEL32 waits for it (FLUSH_BEHIND) */
    return 1;
}

int fsd_unflushed(void) { return to_flush != 0; }

/* the registers a call may change; INT 2Fh returns from the interrupt too */
static void answer(struct regs *r, const struct regs *a)
{
    r->eax = a->eax;
    r->ebx = a->ebx;
    r->ecx = a->ecx;
    r->edx = a->edx;
    r->esi = a->esi;
    r->edi = a->edi;
    r->eip = a->eip;
    r->cs = a->cs;
    r->eflags = a->eflags;
    r->esp = a->esp;
}

/* the caller comes again while its disk is flushed: 1, r is someone else
 * now (*k is 1) or has its result and *k the handler's; 0: another call */
int fsd_flushed(struct regs *r, int *k)
{
    u32 prio, me;
    struct req *q = (cur || finished) && (me = caller(&prio)) != 0 ? mine(me) : NULL;
    if (!q || q->op != FSD_FLUSH)
        return 0;
    struct answer *a = (struct answer *)q->buf;
    const struct regs *in = &a->in;
    if (r->eax != in->eax || r->ebx != in->ebx || r->ecx != in->ecx || r->edx != in->edx || r->esi != in->esi ||
        r->edi != in->edi || r->esp != in->esp) {
        forget(q);
        return 0;
    }
    *k = 1;
    if (go_on(r, q))
        return 1;
    *k = a->k;
    answer(r, &a->out);
    heap_free(q);
    return 1;
}

/* after the call: r has its result, in is r as it was before, k what its
 * handler returned. A call that was given up changed nothing, and r is
 * someone else. The result is what the handler returns now. */
int fsd_flush_end(struct regs *r, const struct regs *in, int k)
{
    u32 prio, me = caller(&prio), drives = to_flush;
    struct req *q;
    later = 0;
    if (!me || me != changer || !drives)
        return k;
    to_flush = 0;
    fsd_settle();
    if (!(q = heap_alloc(sizeof *q + sizeof(struct answer), 1))) {
        flush_now(drives);
        return k;
    }
    q->op = FSD_FLUSH;
    q->owner = me;
    q->h = drives;
    if (!begin(q)) {
        heap_free(q);
        flush_now(drives);
        return k;
    }
    struct answer *a = (struct answer *)q->buf;
    a->in = *in;
    a->out = *r;
    a->k = k;
    answer(r, in);
    if (go_on(r, q))
        return 1;
    answer(r, &a->out);
    heap_free(q);
    return k;
}

/* ------------------------------------------------- the ends of callers */

static void owner_gone(u32 owner)
{
    struct req *q;
    u32 i;
    while ((q = mine(owner)) != NULL)
        forget(q);
    if ((i = turn_of(owner)) < nturn)
        turn_out(i);
}

void fsd_thread_gone(u32 ct) { owner_gone(OWNER_THREAD + ct); }

/* a VM ended, or KERNEL32 with all its threads (id 0): what the driver has
 * of it is finished first */
void fsd_client_gone(u32 id)
{
    fsd_settle();
    if (id) {
        owner_gone(OWNER_VM + id);
        return;
    }
    for (struct req *q = finished, *n; q; q = n) {
        n = q->next;
        if (q->owner < OWNER_VM)
            forget(q);
    }
    for (u32 i = nturn; i--;)
        if (turn[i].owner < OWNER_VM)
            turn_out(i);
}

/* Every tick. A parked call whose caller ended, or does not come (it is
 * suspended, or others of a higher priority compute), goes on from here,
 * and then nothing happens for as long as that took. */
void fsd_timer(void)
{
    u32 now = vtd_ms_seen();
    if (s.on)
        return;
    if (!cur && ios_has_later() && now - s.at > s.took && !begin_own(FSD_REST, 0))
        ios_later();
    if (!cur && to_flush) {
        u32 drives = to_flush;
        to_flush = 0;
        if (!begin_own(FSD_FLUSH, drives))
            flush_now(drives);
    }
    if (cur) {
        u32 away = now - s.at;
        if (away > (cur->owner ? LEFT_MS : s.took) && (s.why == FSD_TURN || kio_gen != s.gen || away > LEFT_MS))
            step();
        return;
    }
    if (nturn && now - s.at > LEFT_MS) {
        s.at = now;
        kio_wake();                     /* the first in turn did not come: the next one looks again */
    }
    if (s.stack && !nturn && now - s.at > KEEP_MS) {
        u32 i = 1;
        while (i < STACK_SIZE / 4 && s.stack[i] == FILL)
            i++;
        if (STACK_SIZE - 4 * i > s.deepest) {
            s.deepest = STACK_SIZE - 4 * i;
            kprintf("ifs: a file system driver's call took %u bytes of its stack\n", s.deepest);
        }
        heap_free(s.stack);
        s.stack = NULL;
    }
}
