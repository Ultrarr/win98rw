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
anchor = "        d->hwin32 = a[5];"
dioc = replace(dioc, anchor, """        if (vq_route(d, r, a, in, out))
            return;                  /* r may already belong to a different thread */
""" + anchor)

# Only the explicit queue wait and its matching No_Switch signal participate.
vmm = read("vmm.c")
anchor = "            if (vtd_ms() - start > SEM_DEADLOCK_MS)"
vmm = replace(vmm, anchor, """            extern void vq_wait(struct sregs *, s32);
            vq_wait(f, s->tokens);
""" + anchor)
anchor = "    s->tokens--;\n}"
vmm = replace(vmm, anchor, """    s->tokens--;
    extern void vq_taken(struct sregs *, s32);
    vq_taken(f, s->tokens);
}""")
anchor = "    if (s)\n        s->tokens++;\n    else"
vmm = replace(vmm, anchor, """    if (s) {
        extern void vq_post(struct sregs *, s32);
        s->tokens++;
        vq_post(f, s->tokens);
    } else""")

cpu = read("cpu.c")
anchor = "        k_longjmp(&client_jb, 1);"
cpu = replace(cpu, anchor, """        extern int vq_active(void);
        if (vq_active())
            panic("VQ client fault with live continuation");
""" + anchor)
threads = replace(read("dpmi/threads.inc"), "CT_WAIT, CT_IOWAIT };", "CT_WAIT, CT_IOWAIT, CT_VXD };")
dpmi = replace(read("dpmi.c"), '#include "dpmi/threads.inc"', '#include "vq_threads.inc"')
dpmi += '\n#include "queue_sched.inc"\n'
asm = read("vxdcall.asm") + "\n" + (here / "queue_start.asm").read_text(encoding="utf-8")

out.mkdir(parents=True, exist_ok=True)
for name, body in (("dioc.c", dioc), ("vmm.c", vmm), ("cpu.c", cpu), ("dpmi.c", dpmi),
                   ("vq_threads.inc", threads), ("vxdcall.asm", asm)):
    path = out / name
    if path.exists():
        if path.read_text(encoding="utf-8") != body:
            raise SystemExit(f"stale copy: {path}")
    else:
        with path.open("x", encoding="utf-8", newline="\n") as f:
            f.write(body)
