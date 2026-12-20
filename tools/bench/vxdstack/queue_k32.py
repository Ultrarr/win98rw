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
    header, thread, device = (SOURCE.joinpath(name).read_text(encoding="utf-8")
                              for name in ("k32.h", "thread.c", "device.c"))
    anchor = "    u32 exc_sp[5];"
    header = replace(header, anchor, """    u8 vq_terminating;          /* 1 pending in a VxD, 2 completing */
""" + anchor)
    anchor = "extern struct dyntab thread_tab;"
    header = replace(header, anchor, """/* Other KERNEL32 objects still use the original struct layout. */
_Static_assert(__builtin_offsetof(struct thread, vq_terminating) ==
               __builtin_offsetof(struct thread, exc_depth) + 1 &&
               __builtin_offsetof(struct thread, exc_sp) ==
               __builtin_offsetof(struct thread, exc_depth) + 4, "VQ thread padding");
void vq_terminate_self(struct thread *me) __attribute__((noreturn));
""" + anchor)

    # Keep process teardown on the original 314h call with ECX=0.
    # Only TerminateThread requests a deferred result. The first code
    # wins and the handle stays unsignalled while the driver is blocked.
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
    return {"k32.h": header, "thread.c": thread, "device.c": device}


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
