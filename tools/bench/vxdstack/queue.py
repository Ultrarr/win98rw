# SPDX-License-Identifier: GPL-2.0-or-later
"""Prepare the private G10c copies. Keep normal dispatch and build rules intact."""
from pathlib import Path

here = Path(__file__).resolve().parent
root = here.parents[2]
out = root / "build/vxdstack/queue/src"


def read(name):
    return (root / "kernel" / name).read_text(encoding="utf-8")


def replace(text, old, new):
    if text.count(old) != 1:
        raise SystemExit("expected exactly one occurrence of " + repr(old))
    return text.replace(old, new)


dioc = replace(read("dioc.c"), "static struct dioc *slot(void)",
               '#include "queue.inc"\n\nstatic struct dioc *slot(void)')
anchor = "    u32 hwin32, tag;"
dioc = replace(dioc, anchor, "    u8 vq_kind;                     /* private probe, set on each open */\n" + anchor)
anchor = "    d->tag = tag;"
dioc = replace(dioc, anchor, anchor + "\n    d->vq_kind = vq_kind(d->ddb->name);")
anchor = "        d->hwin32 = a[5];"
dioc = replace(dioc, anchor, """        if (d->vq_kind && vq_route(d, r, a, in, out))
            return;                  /* r may already belong to a different thread */
""" + anchor)

anchor = "        send(d, DIOC_CLOSEHANDLE, 0, 0, 0, 0, &got);"
dioc = replace(dioc, anchor, """        if (vq_close(d, r))
            return;
""" + anchor)

# Close invalidates the slot immediately but a live driver call keeps
# its storage and code. Leave the last load reference intact on refusal.
anchor = "    return h && h <= MAX_DIOC && tab[h - 1].ddb ? &tab[h - 1] : NULL;"
dioc = replace(dioc, anchor, """    if (h && h <= MAX_DIOC && (&tab[h - 1] == fixture.retired ||\n        (fixture.closing && &tab[h - 1] == fixture.control)))
        return NULL;
""" + anchor)
loader = read("vxdldr.c")
anchor = "static void drop(struct dyn *d, int later)\n{"
loader = replace(loader, anchor, """extern int vq_pinned(u32);

""" + anchor + """
    if (vq_pinned((u32)d))
        panic("VQ dropping a pinned device");""")
# Distinguish the driver's veto (7) from the loader's own pin (9).
anchor = "    if (!vmm_dyn_control(ddb, SYS_DYNAMIC_DEVICE_EXIT))\n        return ERR_DEVICE_REFUSED;"
loader = replace(loader, anchor, anchor + """
    if (vq_pinned((u32)d))
        return ERR_DEVICE_UNLOADABLE;""")
anchor = "    vmm_dyn_control((struct ddb *)d->di.ddb, SYS_DYNAMIC_DEVICE_EXIT);"
loader = replace(loader, anchor, """    if (vq_pinned((u32)d))
        return;
""" + anchor)

# The queue probes opt into semaphore handoff at the service boundary.
vmm = replace(read("vmm.c"), "static void s_wait_sem(struct sregs *f)",
              "void vq_wait_body(struct sregs *f)")
anchor = "static void s_signal_sem(struct sregs *f)"
vmm = replace(vmm, anchor, '#include "wait_stack.inc"\n\n' + anchor)
# RACEVXD parks before the first halt. Test the count again and queue
# the caller with interrupts off, or a post could fall between the two.
anchor = """        while (s->tokens <= 0) {
            if (!fsd_wait())
                __asm__ volatile("sti\\n hlt\\n cli" ::: "memory");"""
vmm = replace(vmm, anchor, """        extern s32 vq_promised(u32);
        while (s->tokens <= vq_promised(f->eax)) {
            extern int vq_enter(struct sregs *, const volatile s32 *);
            if (vq_enter(f, &s->tokens))
                continue;
            if (!fsd_wait())
                __asm__ volatile("sti\\n hlt\\n cli" ::: "memory");""")
anchor = "            if (vtd_ms() - start > SEM_DEADLOCK_MS)"
vmm = replace(vmm, anchor, """            extern int vq_wait(struct sregs *, s32);
            /* A selected continuation has a post. Recheck the semaphore
             * before testing the synchronous loop's elapsed time. */
            if (vq_wait(f, s->tokens))
                continue;
""" + anchor)
anchor = "    s->tokens--;\n}"
vmm = replace(vmm, anchor, """    s->tokens--;
    extern void vq_taken(struct sregs *, s32);
    vq_taken(f, s->tokens);
}""")
anchor = "    if (s) {\n        s->tokens++;\n        fsd_happened();\n    } else"
vmm = replace(vmm, anchor, """    if (s) {
        extern void vq_post(struct sregs *, s32);
        s->tokens++;
        fsd_happened();
        vq_post(f, s->tokens);
    } else""")

# TAILVXD tests the count against tokens promised to parked callers.
vmm = replace(vmm, "    if (s->tokens <= 0) {\n        if (!(f->eflags & EFL_IF) &&",
              "    extern s32 vq_promised(u32);\n    if (s->tokens <= vq_promised(f->eax)) {\n        if (!(f->eflags & EFL_IF) &&")
vmm += """
s32 *vq_tokens(u32 h)
{
    struct sem *s = sem_of(h);
    return s ? &s->tokens : NULL;
}
"""

cpu = read("cpu.c")
anchor = "        int taken = vpicd_hw_int(irq, in_vm);"
cpu = replace(cpu, anchor, """        extern int vq_device_irq(u32, int);
        int taken = vq_device_irq(irq, in_vm);""")
# A call on a private stack recovers before the ordinary client path,
# which knows only the frame of the trap being served on the boot stack.
anchor = "    if (!from_v86 && !from_client && r->vec == 14 && client_armed && client_armed == vm_frame &&"
cpu = replace(cpu, anchor, """    if (!from_v86 && !from_client && r->vec == 14) {
        extern void vq_fault(const struct regs *, u32);
        vq_fault(r, read_cr2());
    }
""" + anchor)
anchor = "        k_longjmp(&client_jb, 1);"
cpu = replace(cpu, anchor, """        extern int vq_active(void);
        if (vq_active())
            panic("VQ client fault with live continuation");
""" + anchor)
anchor = """            vm_irq0(r);         /* virtual timer and scheduler */
            kio_irq_wake(r);    /* a disk wait that ended where nobody could be switched */
"""
cpu = replace(cpu, anchor, """            extern void vq_irq_enter(void);
            extern void vq_irq_return(void);
            vq_irq_enter();
            vm_irq0(r);         /* virtual timer and scheduler */
            kio_irq_wake(r);
            vq_irq_return();
""")
anchor = "    vm_deliver_pending(r);\n    dpmi_null_exit(r);"
cpu = replace(cpu, anchor, """    extern int vq_return_enabled;
    if (to_vm && vq_return_enabled) {
        extern void vq_safe_return(struct regs *);
        vq_safe_return(r);
    }
""" + anchor)

# A private continuation owns the saved 443h frame until completion
# or cancellation. Reading its context and updating priority are safe.
vendor = read("dpmi/vendor.inc")
anchor = "    case W98RW_WAIT: {"
vendor = replace(vendor, anchor, anchor + """
        extern int vq_yield_to_waiter(struct regs *);
        extern int vq_exit_ready(void);
        if (vq_exit_ready()) {
            r->eax = 0;
            return;
        }
        if ((r->ecx & 2) && H->cts[H->ct_cur].state == CT_WAIT) {
            extern int vq_ready(void);
            if (vq_ready()) {
                H->cts[H->ct_cur].woke = 0;
                H->cts[H->ct_cur].state = CT_RUN;
            }
        }
        if (H->cts[H->ct_cur].state == CT_RUN && vq_yield_to_waiter(r))
            return;""")
anchor = """        if (a >= H->ct_cap || a == H->ct_cur || H->cts[a].state == CT_FREE ||
            !prog_ok((uptr)b, sizeof *b, r->ecx == 0)"""
vendor = replace(vendor, anchor, """        if (a >= H->ct_cap || a == H->ct_cur || H->cts[a].state == CT_FREE ||
            (r->ecx && (H->cts[a].state == CT_VXD || H->cts[a].state == CT_VXD_DONE)) ||
            !prog_ok((uptr)b, sizeof *b, r->ecx == 0)""")
anchor = """    case W98RW_THREAD_TERMINATE:
        if (a >= H->ct_cap || a == H->ct_cur || H->cts[a].state == CT_FREE) break;"""
vendor = replace(vendor, anchor, anchor + """
        if (H->cts[a].state == CT_IOWAIT) {
            extern void vq_io_freed(u32);
            vq_io_freed(a);
        }
        if (H->cts[a].state == CT_VXD) {
            extern void vq_cancel(u32);
            extern int vq_exiting(struct regs *, u32);
            if (r->ecx == 1) {
                extern void vq_terminate(struct waiter *);
                vq_terminate(H->cts[a].vq_call);
                r->eax = 997;       /* ERROR_IO_PENDING for the lab DLL */
                return;
            }
            if (vq_exiting(r, a)) {
                if (H->cts[a].state != CT_RUN)
                    panic("VQ exit did not complete wait");
            } else
                vq_cancel(a);
        }""")
anchor = "    case W98RW_THREAD_TERMINATE:"
vendor = replace(vendor, anchor, anchor + """
        if (r->ecx == 3 && a == 0x80000000u) {
            extern int vq_exit_poll(struct regs *);
            r->eax = vq_exit_poll(r) ? 997 : 0;
            return;
        }
        if (r->ecx == 4 && a == 0x80000000u) {
            extern int vq_self_exit(void);
            r->eax = vq_self_exit() ? 997 : 0;
            return;
        }
        if (r->ecx == 2 && (a & 0x80000000u)) {
            extern int vq_external(u32);
            r->eax = vq_external(a & 0x7fffffffu) ? 997 : 0;
            return;
        }""")
anchor = """    case W98RW_THREAD_SET_RUNNABLE:
        if (a >= H->ct_cap || H->cts[a].state == CT_FREE) break;"""
vendor = replace(vendor, anchor, anchor + """
        if (H->cts[a].state == CT_VXD || H->cts[a].state == CT_VXD_DONE) break;""")
threads = replace(read("dpmi/threads.inc"), "CT_WAIT, CT_IOWAIT };", "CT_WAIT, CT_IOWAIT, CT_VXD, CT_VXD_DONE };")
dpmi = replace(read("dpmi.c"), '#include "dpmi/threads.inc"', '#include "vq_threads.inc"')
anchor = "        if (n >= H->ct_top)\n            H->ct_top = n + 1;\n        r->ebx = n;"
vendor = replace(vendor, anchor, anchor + """
        extern void vq_thread_made(u32);
        vq_thread_made(n);""")
# A Win32 session can end with calls that nobody will ever post.
cleanup = replace(read("dpmi/cleanup.inc"), "    as_switch(0);\n    H->as_tab[0].i21_sel = 0;", """    if (!DOSHOST) {
        extern void vq_session_end(void);
        vq_session_end();
    }
    as_switch(0);
    H->as_tab[0].i21_sel = 0;""")
dpmi = replace(dpmi, '#include "dpmi/cleanup.inc"', '#include "vq_cleanup.inc"')
dpmi = replace(dpmi, '#include "dpmi/vendor.inc"', '#include "vq_vendor.inc"')
dpmi += '\n#include "queue_sched.inc"\n'
ios = read("ios.c")
anchor = "static void call_down(struct iop *iop)"
ios = replace(ios, anchor, '#include "ios_stack.inc"\n\n' + anchor)
ios = replace(ios, "    ios_call1(e->io_address, (u32)iop);",
              "    vq_ios_down(e->io_address, (u32)iop);")
# A wait inside an event callback stays synchronous.
vmmev = read("vmmev.c") + """
int vq_in_event(void) { return running; }
"""
asm = read("vxdcall.asm") + "\n" + (here / "queue_start.asm").read_text(encoding="utf-8")

asm += "\n" + (here / "ios_stack.asm").read_text(encoding="utf-8")
out.mkdir(parents=True, exist_ok=True)
for name, body in (("dioc.c", dioc), ("ios.c", ios), ("vxdldr.c", loader), ("vmm.c", vmm), ("vmmev.c", vmmev),
                   ("cpu.c", cpu), ("dpmi.c", dpmi),
                   ("vq_threads.inc", threads), ("vq_vendor.inc", vendor), ("vq_cleanup.inc", cleanup), ("vxdcall.asm", asm)):
    path = out / name
    if path.exists():
        if path.read_text(encoding="utf-8") != body:
            raise SystemExit(f"stale copy: {path}")
    else:
        with path.open("x", encoding="utf-8", newline="\n") as f:
            f.write(body)
