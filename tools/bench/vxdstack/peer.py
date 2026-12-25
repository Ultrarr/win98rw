# SPDX-License-Identifier: GPL-2.0-or-later
"""Build the WAITVXD-only copies. Refuse drift at every hook."""
from pathlib import Path

here = Path(__file__).resolve().parent
root = here.parents[2]
lab = root / "build/vxdstack/peer/src"


def read(name):
    return (root / "kernel" / name).read_text(encoding="utf-8")


def splice(text, anchor, insert):
    if text.count(anchor) != 1:
        raise SystemExit("source changed near " + repr(anchor))
    return text.replace(anchor, insert + anchor)


dioc = splice(read("dioc.c"), "static struct dioc *slot(void)", '#include "peer.inc"\n\n')
dioc = splice(dioc, "        d->hwin32 = a[5];", """        if (v15_route(d, r, a, in, out, &e))
            break;
""")
vmm = splice(read("vmm.c"), "            if (vtd_ms() - start > SEM_DEADLOCK_MS)", """            extern void v15_wait(struct sregs *, s32);
            v15_wait(f, s->tokens);
""")
anchor = "    s->tokens--;\n}"
if vmm.count(anchor) != 1:
    raise SystemExit("expected one semaphore consumption")
vmm = vmm.replace(anchor, """    s->tokens--;
    extern void v15_take(struct sregs *, s32);
    v15_take(f, s->tokens);
}""")
vmm = splice(vmm, "    if (s) {\n        s->tokens++;\n        fsd_happened();\n    } else", """    extern void v15_signal(struct sregs *, s32);
    if (s)
        v15_signal(f, s->tokens);
""")
cpu = splice(read("cpu.c"), "        k_longjmp(&client_jb, 1);", """        extern int v15_active(void);
        if (v15_active())
            panic("V15 client fault while stack live");
""")
cpu = splice(cpu, "    int to_vm = (r->eflags & EFL_VM) || (r->cs & 3) == 3;",
             "    int v15_v86 = (r->eflags & EFL_VM) != 0;\n")
cpu = splice(cpu, "    vm_deliver_pending(r);\n    dpmi_null_exit(r);", """    extern void v15_return(struct regs *, int);
    v15_return(r, v15_v86);
""")
cpu += '\n#include "peer_cpu.inc"\n'
dpmi = read("dpmi.c") + '\n#include "peer_sched.inc"\n'
asm = read("vxdcall.asm")
for name in ("handoff.asm", "peer.asm"):
    asm += "\n" + (here / name).read_text(encoding="utf-8")

lab.mkdir(parents=True, exist_ok=True)
for name, body in (("dioc.c", dioc), ("vmm.c", vmm), ("cpu.c", cpu),
                   ("dpmi.c", dpmi), ("vxdcall.asm", asm)):
    path = lab / name
    if path.exists():
        if path.read_text(encoding="utf-8") != body:
            raise SystemExit(f"stale copy: {path}")
    else:
        with path.open("x", encoding="utf-8", newline="\n") as out:
            out.write(body)
