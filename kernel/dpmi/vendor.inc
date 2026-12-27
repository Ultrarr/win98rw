/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of dpmi.c. */

/* Vendor API functions 300h and up (EAX), from KERNEL32:
 *   300h  new address space: EAX = 0 and EBX = its id, or EAX = 8
 *   301h  switch to address space EBX
 *   302h  free address space EBX (not the current one)
 *   303h  EBX = the current address space
 *   304h  shared memory of EBX bytes: EBX = address, ESI = DPMI handle
 *         (free it with INT 31h AX=0502h); ECX bit 0 = not committed
 *   305h  commit (EDX = 1) or decommit (EDX = 0) the pages of ECX bytes
 *         at EBX, inside one memory block: EAX = 0, or 8 when there is
 *         no memory to commit them. A block of INT 31h AX=0504h with EDX
 *         bit 0 clear, or of 304h with ECX bit 0 set, starts uncommitted:
 *         its pages still read as zero when touched, but only committed
 *         ones are sure to get memory; a touch that finds none is a page
 *         fault of the program. Decommitted pages give their memory back.
 *   306h-308h  pages read from a file when first touched (kernel/fmap.c)
 *   322h  VirtualQuery within a block: EBX = page address, ECX = page
 *         count. Return the length of the first run in ECX and whether
 *         it is committed in EDX. No page is faulted in.
 *   324h  ReadProcessMemory / WriteProcessMemory: ECX bytes between
 *         address space EBX and the caller's; EDX = 0: from ESI in EBX
 *         to EDI in the caller's, EDX = 1: from ESI in the caller's to
 *         EDI in EBX. Program memory below the kernel only, as ring 3
 *         reaches it (a write needs a writable page). EAX = 0 and ECX =
 *         the bytes copied, which stop at the first page that is not
 *         there; EAX = 87 for a bad address space
 *   325h  the ECX bytes at EBX in the shared arena are code that may be
 *         preempted like a program's own (ct_open). Replaces what an
 *         earlier call named; ECX = 0: no such code
 *   326h  the ECX pages (at most 16) at EBX in the shared arena that
 *         come from a file and are not in memory are read now
 *         (kernel/fmap.c). The caller may wait for the disk (KIO_MAYWAIT).
 *         Other pages stay as they are. EAX = 0, or 87
 *   327h  a call of the program's into a system DLL is over: if the
 *         thread's quantum is (or a thread of a higher priority is due),
 *         others run now, as on a timer tick in the program's own code.
 *         Worth calling when the hint page's turn is not 0. EAX = 0
 *   32Dh  the pages noted for the message key EBX are read now if they are
 *         not in memory (kernel/cold.c). The caller may wait for the disk
 *         (KIO_MAYWAIT). EAX = 0
 *   328h  the ECX bytes at EBX (whole pages, in one block of the caller's
 *         own) are closed to programs (EDX = 0: an access is a page fault)
 *         or open again (1). KERNEL32 guards the end of a stack with it
 * and threads (r is the caller's frame just after the vendor stub's INT):
 *   310h  new thread in address space EDX (-1: the current one), running:
 *         CS:EIP = the caller's CS:EBX, ESP = ECX, FS = ESI, EAX = EDI,
 *         the other selectors as the caller's; EBX = its id (EAX = 0), or EAX = 8
 *   311h  the current thread ends (does not return)
 *   312h  yield to the next thread that runs (any address space); EAX = 1
 *         when the round has passed thread 0 or no other runs (the caller
 *         may rest the CPU then), else 0
 *   313h  EBX = the current thread
 *   314h  end thread EBX (not the current one)
 *   315h  thread EBX runs (ECX bit 0) or is suspended (ECX = 0); bit 1: as
 *         soon as a signalled one (319h)
 *   316h  exception dispatcher: EBX = its offset in the caller's CS, 0 = off;
 *         the caller's DS is its data and the caller's FS the calling
 *         thread's; ECX = the top of a spare stack, or 0 (see exc_deliver)
 *   317h  continue at the context in the struct exc_block at DS:EBX:
 *         general registers, EIP, ESP and the arithmetic flags; the
 *         selectors are the dispatcher's (does not return)
 *   318h  wait for messages until woken, a time or an interrupt (see there)
 *   319h  wake waiting thread EBX (-1: all). ECX bit 0: something it waits for
 *         was signalled, it need not wait for the end of the caller's quantum
 *   31Ah  wake thread EBX, switch to it and wait (EDX = ms) as 318h
 *   31Bh  wake waiting thread EBX and switch to it; the caller stays ready
 *   31Ch  EBX = the address of the scheduler's hint page (struct
 *         sched_hint, read only), shared by all address spaces.
 *         The page behind it is the input queue's ring (input.c,
 *         common/vendor/input.h), read only too.
 *         ECX and EDX = CPUID.1 signature and feature bits from the
 *         loader (both zero without CPUID). When
 *         312h finds no other thread that can run, it leaves the caller's
 *         id + 1 in alone and the first wake time of the waiting threads
 *         in due. Until something else happens (another vendor call that
 *         changes threads, a hardware interrupt but the timer) the
 *         caller's next 312h would find the same as long as due is more
 *         than slack ms after ms: KERNEL32 does not make it then.
 *   31Dh  thread EBX gets priority ECX (1-31, 8 normal: Win32's levels),
 *         which decides who runs when a quantum ends (see MAX_CT)
 *   32Eh  the active window is thread EBX's: its process gets more of the
 *         CPU than others of its priority (ct_front_ready)
 *   309h  the registers of thread EBX (not the caller) to (ECX = 0) or
 *         from (ECX = 1) the struct exc_block at DS:EDX (KERNEL32's
 *         GetThreadContext / SetThreadContext of a suspended thread).
 *         Writing sets the general registers, EIP, ESP and the flags of
 *         EXC_FLAGS; the segment registers stay
 *   31Eh  INT 21h from 16-bit code segments of the current address space
 *         goes to CX:EDX (CX = 0: as everyone's), before the vectors of
 *         0205h: W16HOST translates the DOS calls of Win16 DLLs there, as
 *         KRNL386 does on Windows (our choice: per address space) */

/* vendor calls that change no thread: the hint stays */
#define HINT_KEEPS(fn) ((fn) == W98RW_YIELD || (fn) == W98RW_THREAD_CURRENT || (fn) == W98RW_SCHED_HINT)

static void as_vendor_call(struct regs *r)
{
    u32 a = r->ebx;
    H->vcalls++;                    /* the watchdog: the thread is not stuck */
    if (!HINT_KEEPS(r->eax))
        sched_hint.alone = 0;
    switch (r->eax) {
    case W98RW_THREAD_CREATE: {
        u32 as = r->edx == 0xFFFFFFFFu ? H->cur_as : r->edx;
        u32 n = 1;
        while (n < H->ct_cap && H->cts[n].state != CT_FREE)
            n++;
        if (!GROW(H->cts, H->ct_cap, n + 1, MAX_CT) || as >= H->as_cap || !H->as_tab[as].used) { r->eax = 8; return; }
        struct ct *t = &H->cts[n];
        memset(t, 0, sizeof *t);
        t->regs = *r;
        t->regs.cs = *(u32 *)sel_ptr((u16)r->ss, r->esp + 4) & 0xFFFF;   /* the caller's, under the stub */
        t->regs.eip = r->ebx;
        t->regs.esp = r->ecx;
        t->regs.fs = r->esi;
        t->fs = (u16)r->esi;
        t->regs.gs = 0;
        t->regs.eax = r->edi;
        t->regs.ebx = t->regs.ecx = t->regs.edx = t->regs.esi = t->regs.edi = t->regs.ebp = 0;
        t->regs.eflags = (r->eflags & ~(EFL_TF | EFL_CF)) | EFL_IF;
        t->as = as;
        t->state = CT_RUN;
        t->prio = H->cts[H->ct_cur].prio;     /* KERNEL32 sets it (31Dh) */
        t->ran_ms = vtd_ms_seen();
        t->fresh = t->ask = 1;          /* it begins as one whose time has come (ct_early) */
        ct_tick_soon();
        if (n >= H->ct_top)
            H->ct_top = n + 1;
        r->ebx = n;
        r->eax = 0;
        return;
    }
    case W98RW_THREAD_EXIT: {
        int n = ct_next_any(0, NULL, 1);
        if (n < 0) break;               /* the last one ends with the client */
        if (H->exc_spare_ct == (int)H->ct_cur)
            H->exc_spare_ct = -1;
        appy_thread_gone(H->ct_cur);
        fsd_thread_gone(H->ct_cur);
        H->cts[H->ct_cur].state = CT_FREE;
        ct_switch(r, (u32)n);
        return;
    }
    case W98RW_YIELD: {
        int w = 1, n = ct_next(0, &w);
        r->eax = (u32)w;
        if (n >= 0) {
            ct_switch(r, (u32)n);
            return;
        }
        sched_hint.due = ct_first_due();
        sched_hint.alone = H->ct_cur + 1;
        return;
    }
    case W98RW_SCHED_HINT: {
        int b = block_new();
        u32 lin = b < 0 ? 0 : shared_take(2);
        if (!lin || !mm_map_user(lin, V2P(&sched_hint), 0) || !mm_map_user(lin + 4096, V2P(input_ring()), 0)) {
            r->eax = 8;
            return;
        }
        H->blocks[b] = (struct blk){ .lin = lin, .size = 8192, .npages = 2, .used = 1, .phys_map = 1, .as = AS_SHARED };
        r->ebx = lin;
        r->ecx = boot.has_cpuid ? boot.cpu_sig : 0;
        r->edx = boot.has_cpuid ? boot.cpu_features : 0;
        r->eax = 0;
        return;
    }
    case W98RW_WAIT: {
        /* wait for messages: EBX = ms to wake after (NO_DUE: none),
         * ECX bit 0 = wake on a hardware interrupt, bit 1 = the same wait
         * goes on (keeps its time and what it has seen), bit 2 = wake
         * when Ctrl+Alt+Del's count (hint page) is no longer EDX (the
         * Close Program thread; arms the kernel's Ctrl+Alt+Del, 415h), bit
         * 3 = when the APM events' count (hint page) is no longer EDX
         * (USER32's power thread, apm.c), bit 4 = when the count of
         * requests for the message server (hint page) is no longer EDX
         * (appy.c). Bit 2 also wakes when that server is wanted and does
         * not run: the Close Program thread starts it. Bit 5: the time
         * may be a PIT period late, it only makes the caller look again
         * (KERNEL32's waits for objects): the PIT is not read. Bit 6: the
         * caller looks at the input queue (411h) when it runs, EDX = the
         * event it wants next; bit 7: it has the active window. One such
         * thread runs at once when input comes (dpmi_input). Bit 8: every
         * event of that queue wakes it, EDX as with bit 6, and no other
         * interrupt does (DINPUT's event notification). EAX = 0 when
         * another thread woke it, 2 when its time or an interrupt did, 1
         * when no thread can run now (the caller rests the CPU and calls
         * again) */
        struct ct *t = &H->cts[H->ct_cur];
        u32 now = NO_DUE;
        if (H->ct_idle) {               /* the CPU rested meanwhile: that is no time it used */
            H->ct_idle = 0;
            H->ct_from = H->ct_since = t->ran_ms = vtd_ms_seen();
        }
        if ((r->ecx & 2) && t->state == CT_RUN) {   /* woken meanwhile */
            r->eax = t->woke;
            return;
        }
        if (!(r->ecx & 2) || t->state != CT_WAIT) {
            t->wake_irqs = irq_events;
            if ((r->ecx & (W98RW_WAIT_KEYS | W98RW_WAIT_INPUT)) && r->edx != input_next()) {
                r->eax = 2;         /* a key came after it looked */
                return;
            }
            /* One timestamp for setting the deadline and choosing who runs. */
            if (r->ecx & W98RW_WAIT_ABOUT) {
                t->wake_ms = vtd_ms_seen() + vtd_ms_slack() + r->ebx;
            } else {
                if (r->ebx != NO_DUE)
                    now = vtd_ms();
                t->wake_ms = r->ebx == NO_DUE ? NO_DUE : now + r->ebx;
            }
        }
        t->wake_event = (r->ecx & W98RW_WAIT_INPUT) != 0;
        t->wake_input = (r->ecx & 1) && !t->wake_event;
        t->wake_keys = !(r->ecx & W98RW_WAIT_KEYS) ? 0 : r->ecx & W98RW_WAIT_FRONT ? 2 : 1;
        t->wake_cad = (r->ecx >> 2) & 1;
        if (t->wake_cad) {
            t->cad_seen = r->edx;
            input_cad_armed = 1;    /* the kernel takes Ctrl+Alt+Del from now on */
        }
        t->wake_power = (r->ecx >> 3) & 1;
        if (t->wake_power) {
            t->power_seen = r->edx;
            apm_armed = 1;          /* the power thread answers the BIOS's requests */
        }
        t->wake_msgsrv = (r->ecx >> 4) & 1;
        if (t->wake_msgsrv)
            t->msgsrv_seen = r->edx;
        t->wake_dosstd = (r->ecx & DOSSTD_WAIT) != 0;
        if (t->wake_dosstd)
            t->dosstd_seen = r->edx;
        t->wake_rare = t->wake_cad | t->wake_power | t->wake_msgsrv | t->wake_dosstd;
        t->state = CT_WAIT;
        if (ct_ready(t, &now)) {
            r->eax = t->woke;
            return;
        }
        int n = ct_next_wait(now);
        r->eax = 1;                     /* still waiting, nothing else runs */
        if (n >= 0) {
            ct_switch(r, (u32)n);       /* back here once it is woken */
        } else {
            ct_charge(vtd_ms_seen());
            H->ct_idle = 1;
        }
        return;
    }
    case W98RW_WAKE_AND_WAIT: {
        /* send: wake thread EBX, give it the CPU at once and wait as 318h
         * does (EDX = ms, by the clock as last seen: a guard, not a
         * timer) until a thread wakes this one. With 31Bh a message sent
         * to another process and its answer cost one trip each, and the
         * receiver's other work waits its turn. */
        struct ct *t = &H->cts[H->ct_cur];
        int n = -1;
        t->wake_irqs = irq_events;
        t->wake_ms = r->edx == NO_DUE ? NO_DUE : vtd_ms_seen() + r->edx;
        t->wake_input = 0;
        t->wake_keys = t->wake_event = 0;
        t->wake_cad = 0;
        t->wake_power = 0;
        t->wake_msgsrv = 0;
        t->wake_dosstd = 0;
        t->wake_rare = 0;
        t->state = CT_WAIT;
        if (a < H->ct_cap && a != H->ct_cur) {
            if (H->cts[a].state == CT_WAIT) {
                H->cts[a].state = CT_RUN;
                H->cts[a].woke = 0;
                H->cts[a].regs.eax = 0;
            }
            if (H->cts[a].state == CT_RUN)
                n = (int)a;
        }
        if (n < 0)
            n = ct_next(0, NULL);
        r->eax = 1;                     /* as 318h: nothing else runs */
        if (n >= 0)
            ct_handoff(r, (u32)n);
        return;
    }
    case W98RW_WAKE_AND_SWITCH:
        /* reply: wake thread EBX if it waits and give it the CPU at once;
         * this one stays ready to run. A sender looks up from its wait now
         * and then: when that time has just come and it has not run yet, the
         * answer still goes to it first (or DestroyWindow's sender has not
         * freed the window when the thread that heard of it goes on). */
        r->eax = 0;
        if (a < H->ct_cap && a != H->ct_cur &&
            (H->cts[a].state == CT_WAIT || (H->cts[a].state == CT_RUN && H->cts[a].fresh))) {
            H->cts[a].state = CT_RUN;
            H->cts[a].woke = 0;
            H->cts[a].regs.eax = 0;
            ct_handoff(r, a);
            ct_tick_soon();             /* this one still wants the CPU */
        }
        return;
    case W98RW_WAKE:                     /* wake thread EBX, or every waiting one (-1) */
        if (a == 0xFFFFFFFFu)
            ct_wake_all(H);
        else if (a < H->ct_top) {
            if (r->ecx & 1)
                ct_signal(a);
            else
                ct_wake(H, a);
        }
        r->eax = 0;
        return;
    case W98RW_THREAD_CURRENT:
        r->ebx = H->ct_cur;
        r->eax = 0;
        return;
    case W98RW_SET_TIMER_PERIOD:
        /* the multimedia timers' resolution (WINMM: timeBeginPeriod, its
         * timers): EBX = ms the PIT should tick at most, 0 = none. Windows
         * 98 speeds the timer up the same way; the scheduler sees a thread
         * whose wait ended only at a tick (dpmi_preempt) */
        if (DOSHOST || r->ebx > 55)
            break;
        mm_period = r->ebx ? r->ebx * 1193u : 0;
        vtd_recalc();
        r->eax = 0;
        return;
    case W98RW_SET_WIN16_INT21:
        H->as_tab[H->cur_as].i21_sel = LO16(r->ecx) ? (u16)(LO16(r->ecx) | 3) : 0;
        H->as_tab[H->cur_as].i21_off = r->edx;
        r->eax = 0;
        return;
    case W98RW_THREAD_CONTEXT: {
        struct exc_block *b = (struct exc_block *)sel_ptr((u16)r->ds, r->edx);
        if (a >= H->ct_cap || a == H->ct_cur || H->cts[a].state == CT_FREE ||
            !prog_ok((uptr)b, sizeof *b, r->ecx == 0))
            break;
        struct regs *t = &H->cts[a].regs;
        /* A thread that waits in a vendor call is at the stub's RETF: its
         * context is where that returns to, as the program sees it (the
         * far return address on its flat stack). A new context there puts
         * a new return address below the new stack pointer. */
        int in_call = in_vendor_stub(t);
        if (r->ecx == 0) {
            b->vec = b->err = b->cr2 = 0;
            exc_save(b, t);
            if (in_call) {
                b->eip = *(u32 *)t->esp;
                b->cs = *(u32 *)(t->esp + 4) & 0xFFFF;
                b->esp = t->esp + 8;
            }
        } else {
            u32 esp = b->esp, eip = b->eip;
            if (in_call) {
                /* the code selector the context names (the program may
                 * have written over the old frame by now) */
                u32 cs = (b->cs & 3) == 3 && b->cs > 3 ? b->cs : *(u32 *)(t->esp + 4);
                if (esp < 8 || !prog_ok(esp - 8, 8, 1))
                    break;
                esp -= 8;
                *(u32 *)esp = eip;
                *(u32 *)(esp + 4) = cs;
                eip = t->eip;
            }
            exc_load(t, b);
            t->esp = esp;
            t->eip = eip;
        }
        r->eax = 0;
        return;
    }
    case W98RW_THREAD_SET_PRIORITY:
        if (a >= H->ct_cap || H->cts[a].state == CT_FREE || r->ecx < 1 || r->ecx > 31) break;
        if (H->cts[a].prio != r->ecx) {
            H->cts[a].low_due = vtd_ms_seen();  /* what it owed was for the old one */
            H->cts[a].low_rest = 0;
        }
        H->cts[a].prio = (u8)r->ecx;
        r->eax = 0;
        return;
    case W98RW_THREAD_TERMINATE:
        if (a >= H->ct_cap || a == H->ct_cur || H->cts[a].state == CT_FREE) break;
        if (H->exc_spare_ct == (int)a)
            H->exc_spare_ct = -1;
        appy_thread_gone(a);
        fsd_thread_gone(a);
        H->cts[a].state = CT_FREE;
        r->eax = 0;
        return;
    case W98RW_THREAD_SET_RUNNABLE:
        if (a >= H->ct_cap || H->cts[a].state == CT_FREE) break;
        H->cts[a].state = r->ecx ? CT_RUN : CT_SUSPENDED;
        r->eax = 0;
        if (r->ecx & 2) {                   /* ResumeThread: as a signal (319h) */
            H->cts[a].fresh = 1;
            ct_signal(a);
        }
        if (a == H->ct_cur && !r->ecx) {   /* suspends itself: on to another */
            int n = ct_next_any(0, NULL, 1);
            if (n >= 0)
                ct_switch(r, (u32)n);
            else
                H->cts[a].state = CT_RUN;
        }
        return;
    case W98RW_SET_EXCEPTION_HANDLER:
        H->exc_spare = r->ecx;
        H->exc_eip = r->ebx;
        H->exc_cs = (u16)(*(u32 *)sel_ptr((u16)r->ss, r->esp + 4) | 3);
        H->exc_ds = (u16)r->ds;
        H->cts[H->ct_cur].fs = (u16)r->fs;
        r->eax = 0;
        return;
    case W98RW_CONTINUE_EXCEPTION: {
        const struct exc_block *b = (const struct exc_block *)sel_ptr((u16)r->ds, r->ebx);
        if (!H->exc_eip || !prog_ok((uptr)b, sizeof *b, 0))
            break;
        exc_load(r, b);
        r->cs = H->exc_cs;
        r->ss = r->ds = r->es = H->exc_ds;
        return;
    }
    case W98RW_AS_CREATE:
        a = as_new();
        r->eax = a ? 0 : 8;
        r->ebx = a;
        return;
    case W98RW_AS_SWITCH:
        if (a >= H->as_cap || !H->as_tab[a].used) break;
        as_switch(a);
        r->eax = 0;
        return;
    case W98RW_DOSRUN_ARM: case W98RW_DOSRUN_INFO:
        dosrun_vendor(r);
        return;
    case W98RW_AS_FREE:
        if (!a || a >= H->as_cap || !H->as_tab[a].used || a == H->cur_as) break;
        as_drop(a);
        r->eax = 0;
        return;
    case W98RW_AS_CURRENT:
        r->ebx = H->cur_as;
        r->eax = 0;
        return;
    case W98RW_ALLOC_SHARED: {
        u32 lin, h = (u32)mem_alloc_at(a, 1, !(r->ecx & 1), &lin);
        if (!h) { r->eax = 8; return; }
        r->ebx = lin;
        r->esi = h;
        r->eax = 0;
        return;
    }
    case W98RW_QUERY_BLOCK: {
        /* VirtualQuery: the block of the running address space (ESI 0; else
         * of address space ESI - 1, VirtualQueryEx), or of the shared
         * arena, that holds address EBX: EDX 1, EBX its start, ECX
         * its bytes; none: EDX 0, EBX the page, ECX the free bytes from
         * there up to the next block (or the end of the arena) */
        u32 p = a & ~0xFFFu, next = a >= SHARED_LIN_BASE ? SHARED_LIN_END : CLIENT_LIN_END;
        u32 as = r->esi ? r->esi - 1 : H->cur_as;
        if (a < CLIENT_LIN_BASE || DOSHOST) break;
        for (int b = 0; b < H->blocks_top; b++) {
            struct blk *k = &H->blocks[b];
            if (!k->used || (k->as != AS_SHARED && k->as != as))
                continue;
            if (p >= k->lin && (p - k->lin) / 4096 < k->npages) {
                r->ebx = k->lin;
                r->ecx = k->npages * 4096;
                r->edx = 1;
                r->eax = 0;
                return;
            }
            if (k->lin > p && k->lin < next)
                next = k->lin;
        }
        r->ebx = p;
        r->ecx = next - p;
        r->edx = 0;
        r->eax = 0;
        return;
    }
    case W98RW_SET_OPEN_CODE:
        if (DOSHOST || (r->ecx && (a < SHARED_LIN_BASE || a >= SHARED_LIN_END || r->ecx > SHARED_LIN_END - a)))
            break;
        H->open_lin = a;
        H->open_len = r->ecx;
        r->eax = 0;
        return;
    case W98RW_TAKE_TURN:
        r->eax = 0;
        ct_take_turn(r);
        return;
    case W98RW_FMAP_TOUCH:
        if (DOSHOST || (a & 0xFFF) || a < SHARED_LIN_BASE || a >= SHARED_LIN_END || r->ecx > 16 ||
            r->ecx * 4096 > SHARED_LIN_END - a)
            break;
        fmap_touch(r, a, r->ecx);
        return;
    case W98RW_SET_FRONT:                /* the active window is thread EBX's (-1: there is none) */
        if (DOSHOST || (a != 0xFFFFFFFFu && (a >= H->ct_top || H->cts[a].state == CT_FREE)))
            break;
        H->front = a == 0xFFFFFFFFu ? 0 : H->cts[a].as + 1;
        r->eax = 0;
        return;
    case W98RW_COLD_AHEAD:
        if (DOSHOST)
            break;
        cold_ahead(r, a, H->cts[H->ct_cur].as);
        return;
    case W98RW_FMAP_DISC:
        if (DOSHOST)
            break;
        fmap_disc(r, a);
        return;
    case W98RW_COPY_PROCESS_MEMORY:
        if (DOSHOST || a >= H->as_cap || !H->as_tab[a].used)
            break;
        r->ecx = as_copy(a, r->esi, r->edi, r->ecx, r->edx & 1);
        r->eax = 0;
        return;
    case W98RW_QUERY_COMMIT: {
        u32 n = r->ecx, on = 0;
        if ((a & 0xFFF) || !n || DOSHOST || !block_holds(a, n)) break;
        n = mm_commit_run(a, n, &on);
        if (!n) break;
        r->ecx = n;
        r->edx = on;
        r->eax = 0;
        return;
    }
    case W98RW_FMAP_MAP: case W98RW_FMAP_DIRTY: {
        u32 n = r->ecx;
        if ((a & 0xFFF) || !n || n > CLIENT_LIN_END / 4096 || DOSHOST || !block_holds(a, n)) break;
        fmap_vendor(r, a, n);
        return;
    }
    case W98RW_FMAP_STATS:
        fmap_vendor(r, 0, 0);
        return;
    case W98RW_SET_ACCESS:
        if ((a & 0xFFF) || !r->ecx || (r->ecx & 0xFFF) || DOSHOST || a >= SHARED_LIN_BASE ||
            !block_holds(a, r->ecx / 4096))
            break;
        mm_set_access(a, r->ecx / 4096, r->edx & 1);
        r->eax = 0;
        return;
    case W98RW_WRITE_WATCH:
        /* GetWriteWatch: of ECX pages from EBX, those written to: the
         * addresses of up to ESI of them to EDI, their number in ECX; EDX
         * bit 0: they count as unwritten from now on. EDI 0: no list. */
        if ((a & 0xFFF) || !r->ecx || DOSHOST || !block_holds(a, r->ecx) ||
            (r->edi && (r->esi > 0x100000 || !mm_user_ok(r->edi, r->esi * 4, 1))))
            break;
        r->ecx = mm_written(a, r->ecx, (u32 *)r->edi, r->esi, r->edx & 1);
        r->eax = 0;
        return;
    case W98RW_MEM_ROOM: {
        /* ECX bytes are to be committed. If the disk cache has lent itself
         * the memory, a part of it comes back; if there is not enough even
         * then, a part of the swap file is made, or it grows by one. ECX 1:
         * call again for more, after others have run. With KIO_MAYWAIT others run while
         * the disk takes what is in that memory; EBX (0 at first) counts
         * the rounds: others may fill the cache as fast. */
        u32 need = r->ecx / 4096 + KERNEL_SPARE, t0 = vtd_ms();
        while (kio_ctx.kind == KIO_THREAD && r->ebx < MEM_ROOM_TRIES && need > mm_commit_frames() &&
               bc_room(need - mm_commit_frames())) {
            r->ebx++;
            int w = kio_wait_write(r, vtd_ms() - t0 < 4);
            if (w == KIO_SWITCHED)
                return;
            if (w == KIO_GO)
                break;
        }
        int more = 0;
        if (need > mm_commit_frames() && (!bc_borrowed() || bc_reclaim(1)) &&   /* else not now */
            need > mm_commit_frames() && !(more = bc_borrowed() != 0) && (more = swap_prepare_part(r, need)) < 0)
            return;                 /* r is someone else now */
        r->eax = 0;
        r->ecx = (u32)more;
        return;
    }
    case W98RW_MEM_STATUS: {
        /* GlobalMemoryStatus. EBX: the pages the swap file may grow to,
         * ECX: the pages that can still be committed if it does, EDX: the
         * pages of the running address space below 2 GiB that no block
         * holds. ESI 1 on entry: the drive's free room may be counted for
         * that, a part at a time; on return 1 if there is more to count. */
        if (DOSHOST) break;
        int more;
        u32 limit = swap_limit_pages(r->esi & 1, &more);
        u32 room = (0x80000000u - CLIENT_LIN_BASE) / 4096;
        for (int b = 0; b < H->blocks_top; b++) {
            struct blk *k = &H->blocks[b];
            if (k->used && k->as == H->cur_as && k->lin < 0x80000000u) {
                u32 n = (0x80000000u - k->lin) / 4096;
                room -= k->npages < n ? k->npages : n;
            }
        }
        r->ebx = limit;
        r->ecx = mm_commit_frames() + bc_borrowed() + limit - swap_made_pages();
        r->edx = room;
        r->esi = (u32)more;
        r->eax = 0;
        return;
    }
    case W98RW_SET_COMMIT: {
        u32 lin = a & ~0xFFFu, n = PAGES((a & 0xFFF) + r->ecx);
        if (!r->ecx || (a & 0xFFF) + r->ecx < r->ecx || !block_holds(lin, n)) break;
        if (!(r->edx & 1)) {
            if (lin >= SHARED_DYN_BASE && dpmi_video_client())
                dpmi_video_forget(lin, n);
            mm_decommit(lin, n);
        } else if (!mm_commit(lin, n, KERNEL_SPARE) &&
                 (!swap_prepare_for(n + KERNEL_SPARE) || !mm_commit(lin, n, KERNEL_SPARE))) {
            r->eax = 8;
            return;
        } else
            swap_timer();           /* the next request may be the one that needs more */
        r->eax = 0;
        return;
    }
    }
    r->eax = 87;
}
