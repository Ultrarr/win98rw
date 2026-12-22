# SPDX-License-Identifier: GPL-2.0-or-later
"""Generate only the private KERNEL32 sources for the VxD queue lab."""
from pathlib import Path


ROOT = Path(__file__).resolve().parents[3]
SOURCE = ROOT / "w32/kernel32"
OUT = ROOT / "build/vxdstack/queue/src"


def replace(text, old, new):
    if text.count(old) != 1:
        raise SystemExit("KERNEL32 source changed near " + repr(old))
    return text.replace(old, new)


def generate():
    names = ("k32.h", "thread.c", "device.c", "proc.c", "api.c", "exc.c", "start.c", "file.c")
    header, thread, device, proc, api, exc, start, file = (SOURCE.joinpath(name).read_text(encoding="utf-8")
                                              for name in names)
    anchor = "    u32 as, pid, exit_code, refs;"
    header = replace(header, anchor, """    u8 vq_kill;                 /* 1 requested by parent, 2 finishing in child */
""" + anchor)
    anchor = "    u32 exc_sp[5];"
    header = replace(header, anchor, """    u8 vq_terminating;          /* 1 pending in a VxD, 2 completing */
    u8 vq_exit_thread;          /* last thread called ExitThread explicitly */
    u8 vq_polls;                /* failed direct zero-timeout polls */
""" + anchor)
    anchor = "extern struct dyntab thread_tab;"
    header = replace(header, anchor, """/* Other KERNEL32 objects still use the original struct layout. */
_Static_assert(__builtin_offsetof(struct proc, vq_kill) == 2 &&
               __builtin_offsetof(struct proc, as) == 4, "VQ process padding");
_Static_assert(__builtin_offsetof(struct thread, vq_terminating) ==
               __builtin_offsetof(struct thread, exc_depth) + 1 &&
               __builtin_offsetof(struct thread, exc_sp) ==
               __builtin_offsetof(struct thread, exc_depth) + 4, "VQ thread padding");
void vq_terminate_self(struct thread *me) __attribute__((noreturn));
void vq_terminate_wait(struct thread *t) __attribute__((noreturn));
void vq_stop_thread(struct thread *t, u32 code);
void vq_finish_pending(struct proc *p, u32 code);
""" + anchor)

    # A retained handle keeps a dead thread slot alive, even when the
    # process slot is reused. Only live threads determine the first TID.
    thread = replace(thread, "threads[i].state != T_FREE && threads[i].proc == p",
                     "threads[i].state == T_RUN && threads[i].proc == p")
    # An asynchronous child has a real primary thread. Its handle and
    # exit code can outlive the process handle. Preserve the synthetic
    # signalled pair only for synchronous DOS execution.
    start = replace(start, """        pi->hThread = h_new(H_PROC, ref);
        if (pi->hThread != INVALID_HANDLE_VALUE) {
            handles[(u32)pi->hThread / 4].code = code;
            if (child)
                child->refs++;
        }""", """        if (child) {
            struct thread *t = thread_by_tid(child->pid + 1);
            pi->hThread = t && t->proc == child
                ? h_new(H_THREAD, (u16)(t - threads + 1)) : INVALID_HANDLE_VALUE;
            if (pi->hThread != INVALID_HANDLE_VALUE)
                t->refs++;
        } else {
            pi->hThread = h_new(H_PROC, ref);
            if (pi->hThread != INVALID_HANDLE_VALUE)
                handles[(u32)pi->hThread / 4].code = code;
        }""")

    # SE preserves the explicit ExitThread code. Ending the process
    # instead gives the primary thread a separate result of -1.
    thread = replace(thread, """    if (!others)
        ExitProcess(code);              /* the last one: the process ends */""",
                     """    if (!others) {
        me->vq_exit_thread = 1;
        ExitProcess(code);
    }""")
    proc = replace(proc, "    t->exit_code = code;", """    t->exit_code = t->tid == me->pid + 1 && !t->vq_exit_thread ? (u32)-1 : code;""")

    # The primary handle probe polls an event from its EXE. Timer ticks
    # often land inside KERNEL32, where a switch is deliberately excluded.
    # Yield only after wait_objs has released its references. Avoid a
    # vendor call on every poll and leave calls from shared DLLs alone.
    thread = replace(thread, "EXPORT DWORD WINAPI WaitForSingleObject(HANDLE h, DWORD ms) { return wait_objs(1, &h, FALSE, ms, FALSE); }",
                     """EXPORT DWORD WINAPI WaitForSingleObject(HANDLE h, DWORD ms)
{
    DWORD result = wait_objs(1, &h, FALSE, ms, FALSE);
    if (!ms && result == WAIT_TIMEOUT && K32_WAITS() && !++k32_self()->vq_polls)
        k32_pass();
    return result;
}""")

    # Query before killing any thread. A blocked VxD must return in the
    # child's address space, before the caller frees its slots or buffers.
    anchor = "    dbg_process_killed(p, code);"
    proc = replace(proc, anchor, """    if (p->vq_kill)
        return;                         /* preserve the first request */
    /* A host without this extension must reject EBX as a thread index. */
    u32 as = 0x80000000u | p->as, op = 2, requested = code;
    if (k32_vcall(W98RW_THREAD_TERMINATE, &as, &op, &requested, NULL, NULL) == ERROR_IO_PENDING) {
        /* The lab host woke the child's controller without switching to
         * it. Keep P_RUN until proc_end signals real completion. */
        p->exit_code = code;
        p->vq_kill = 1;
        return;
    }
""" + anchor)
    # SE exposes the requested code immediately but the process handle
    # stays unsignalled through the final VxD callback and cleanup.
    api = replace(api, "*c = !q ? o->code : q->state == P_RUN ? STILL_ACTIVE : q->exit_code;",
                  "*c = !q ? o->code : q->state == P_RUN && !q->vq_kill ? STILL_ACTIVE : q->exit_code;")
    # Finish in the target address space. A missing post must leave the
    # child pending while the parent and other processes can still run.
    proc += """
void vq_finish_pending(struct proc *p, u32 code)
{
    /* No other thread runs application code again. One inside a driver
     * keeps its slot, stack and buffers until the call returns. */
    for (u32 i = 0; i < threads_top; i++) {
        struct thread *t = &threads[i];
        if (t->state == T_RUN && t->proc == p && t != k32_self())
            vq_stop_thread(t, code);
    }
    for (;;) {
        u32 tag = 0x80000000u, op = 3;
        if (k32_vcall(W98RW_THREAD_TERMINATE, &tag, &op, NULL, NULL, NULL) != ERROR_IO_PENDING)
            return;
        u32 ms = 0xffffffffu, flags = 0;
        while (k32_vcall(W98RW_WAIT, &ms, &flags, NULL, NULL, NULL) == 1) {
            idle();
            ms = 0xffffffffu;
            flags = 2;
        }
    }
}
"""
    # The process ends itself with a driver call still out. Wait for it
    # here, where other processes run, before anything is torn down.
    anchor = "    dbg_process_exit(code);             /* its debugger, while its threads are still there */"
    proc = replace(proc, anchor, """    u32 tag = 0x80000000u, op = 4;
    if (!me->vq_kill && k32_vcall(W98RW_THREAD_TERMINATE, &tag, &op, NULL, NULL, NULL) == ERROR_IO_PENDING) {
        me->exit_code = code;
        me->vq_kill = 2;
        vq_finish_pending(me, code);
    }
""" + anchor)
    # A controller that was waiting for the disk comes back through its
    # file call. The count and the position are final by then.
    anchor = """    return read_file(h, buf, n, got, K32_WAITS(), 0);
}"""
    file = replace(file, anchor, """    u32 wait = K32_WAITS();
    BOOL ok = read_file(h, buf, n, got, wait, 0);
    if (wait && cur->vq_kill == 1)
        vq_terminate_wait(k32_self());
    return ok;
}""")
    # The controller may be entering its wait after SetEvent, or already
    # suspended in 318h. Check both before executing any wait hooks.
    anchor = "    t->waiting = 1;\n    nwaiting++;\n    u32 b = ms, c = input ? 1 : 0, e;"
    proc = replace(proc, anchor, """    if (t->proc->vq_kill == 1)
        vq_terminate_wait(t);
""" + anchor)
    anchor = "    while ((e = k32_vcall(W98RW_WAIT, &b, &c, NULL, NULL, NULL)) == 1) {"
    proc = replace(proc, anchor, anchor + """
        if (t->proc->vq_kill == 1)
            break;""")
    anchor = "    nwaiting--;\n    proc_reap();"
    proc = replace(proc, anchor, """    nwaiting--;
    if (t->proc->vq_kill == 1)
        vq_terminate_wait(t);
    proc_reap();""")
    anchor = "/* something was signalled: the threads blocked on objects look again */"
    thread = replace(thread, anchor, """/* The caller has unwound k32_wait. Balance the surrounding object
 * wait too, then complete the ordinary child-side 314h/311h teardown.
 * The forced exit never returns to the EXE or calls ExitProcess. */
void vq_terminate_wait(struct thread *t)
{
    struct proc *p = t->proc;
    p->vq_kill = 2;
    vq_finish_pending(p, p->exit_code);
    if (t->obj_wait) {
        t->obj_wait = 0;
        obj_waiters--;
    }
    dbg_process_killed(p, p->exit_code);
    proc_exit(p->exit_code);
}

""" + anchor)

    # Child-side teardown still uses 314h with ECX=0. TerminateThread
    # requests a deferred result with ECX=1.
    anchor = """    if (t == k32_self())
        ExitThread(code);
    if (t->state != T_RUN)
        return TRUE;"""
    thread = replace(thread, anchor, """    if (t->state != T_RUN || t->vq_terminating)
        return TRUE;
    if (t == k32_self())
        ExitThread(code);""")
    cleanup = """    user_thread_end(t->tid);
    dbg_thread_killed(t, code);
    dbg_thread_gone(t);
    t->exit_code = code;
    t->state = T_DONE;
    k32_reap_due = 1;
    obj_wake();"""
    thread = replace(thread, "    kill_kernel_thread(t);\n" + cleanup, """    u32 k = t->kid, defer = 1;
    u32 e = k32_vcall(W98RW_THREAD_TERMINATE, &k, &defer, NULL, NULL, NULL);
    if (e == ERROR_IO_PENDING) {
        t->exit_code = code;
        t->vq_terminating = 1;
        return TRUE;
    }
    if (e) {
        SETERR(e);
        return FALSE;
    }
    vq_finish_thread(t, code);""")
    anchor = "EXPORT BOOL WINAPI TerminateThread(HANDLE h, DWORD code)"
    thread = replace(thread, anchor, """static void vq_finish_thread(struct thread *t, DWORD code)
{
""" + cleanup + """
}

/* The process is ending. A thread waiting for the disk goes at once. */
void vq_stop_thread(struct thread *t, u32 code)
{
    u32 k = t->kid, defer = 1;
    if (k32_vcall(W98RW_THREAD_TERMINATE, &k, &defer, NULL, NULL, NULL) != ERROR_IO_PENDING)
        vq_finish_thread(t, code);
}

/* The driver has returned. Complete the forced exit without running
 * DLL_THREAD_DETACH or returning to the interrupted application's code. */
void vq_terminate_self(struct thread *me)
{
    u32 code = me->exit_code;
    me->vq_terminating = 2;      /* cleanup can itself enter KERNEL32 */
    vq_finish_thread(me, code);
    k32_vcall(W98RW_THREAD_EXIT, &code, NULL, NULL, NULL, NULL);
    ExitProcess(code);           /* unexpected refusal, as in ExitThread */
}

""" + anchor)
    thread = replace(thread, "*code = t->state == T_RUN ? STILL_ACTIVE : t->exit_code;",
                     "*code = t->state == T_RUN && !t->vq_terminating ? STILL_ACTIVE : t->exit_code;")
    anchor = "    u32 e = k32_vcall(W98RW_VXD_IOCTL, &b, &c, NULL, &si, NULL);"
    device = replace(device, anchor, anchor + """
    struct thread *me = k32_self();
    if (me->vq_terminating == 1)
        vq_terminate_self(me);""")
    # An EXE loop never re-enters k32_wait. Use the registered 316h
    # dispatcher on the controller's own stack, before user handlers.
    anchor = "static void __attribute__((noreturn, used, cdecl)) exc_entry(struct exc_block *b)\n{"
    exc = replace(exc, anchor, anchor + """
    if (b->vec == 0x400 && cur->vq_kill == 1)
        vq_terminate_wait(k32_self());""")
    return dict(zip(names, (header, thread, device, proc, api, exc, start, file)))


def main():
    copies = generate()
    OUT.mkdir(parents=True, exist_ok=True)
    for name, body in copies.items():
        path = OUT / name
        if path.exists() and path.read_text(encoding="utf-8") != body:
            raise SystemExit(f"stale copy: {path}")
    for name, body in copies.items():
        path = OUT / name
        if not path.exists():
            with path.open("x", encoding="utf-8", newline="\n") as f:
                f.write(body)


if __name__ == "__main__":
    main()
