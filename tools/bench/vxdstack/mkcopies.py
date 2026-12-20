# SPDX-License-Identifier: GPL-2.0-or-later
"""Produce isolated source copies. Never rewrite a different experiment."""
import argparse
from pathlib import Path

src = Path(__file__).resolve().parent
root = src.parents[2]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("mode", choices=["positive", "refusal", "pressure", "irq", "nested", "stress", "warm", "wait"])
mode = parser.parse_args().mode
lab = root / "build/vxdstack" / mode / "src"


def source(name):
    return (root / name).read_text(encoding="utf-8")


def splice(text, before, after):
    if text.count(before) != 1:
        raise SystemExit("source changed near " + repr(before))
    return text.replace(before, after)


lab.mkdir(parents=True, exist_ok=True)
dc = source("kernel/dioc.c")
anchor = "static struct dioc *slot(void)"
dc = splice(dc, anchor, '#include "roundtrip.inc"\n\n' + anchor)
anchor = "        d->hwin32 = a[5];\n        u32 got = 0;"
dc = splice(dc, anchor, """        if (v14_route(d, r, a, in, out, &e))
            break;
""" + anchor)

vmm = source("kernel/vmm.c")
anchor = "    int ok = !(call(d->control, &c) & EFL_CF);"
vmm = splice(vmm, anchor, """    extern void v14_observe(struct ddb *, struct cregs *, int);
    v14_observe(d, &c, -1);
""" + anchor + """
    v14_observe(d, &c, ok);""")

cpu = source("kernel/cpu.c")
anchor = "        k_longjmp(&client_jb, 1);"
cpu = splice(cpu, anchor, """        extern int v14_on_stack(void);
        if (v14_on_stack())
            panic("V14 unexpected client fault");
""" + anchor)
asm = source("kernel/vxdcall.asm") + "\n" + (src / "handoff.asm").read_text(encoding="utf-8")
driver = source("tests/dioctest.asm")
if mode in ("nested", "stress", "warm"):
    from nested import prepare
    vmm, driver = prepare(vmm, driver)

if mode in ("irq", "stress", "warm"):
    anchor = "        vm_irq_kernel(irq);\n        return;"
    cpu = splice(cpu, anchor, """        extern void v14_irq_observe(struct regs *, int);
        v14_irq_observe(r, 0);
        vm_irq_kernel(irq);
        v14_irq_observe(r, 1);
        return;""")
    asm += "\n" + (src / "irq.asm").read_text(encoding="utf-8")

guest = source("tests/dioctest.c")
anchor = '    n = 0;\n    CHECK(DeviceIoControl(a, 1, "abcdef", 6, buf, sizeof buf, &n, NULL)'
guest = splice(guest, anchor, """    for (unsigned i = 0; i < sizeof buf; i++)
        buf[i] = (char)(i + 1);
    n = ~0u;
    CHECK(!DeviceIoControl(a, 1, "abcdef", 6, buf, sizeof buf, &n, NULL)
          && GetLastError() == ERROR_NOT_ENOUGH_MEMORY && n == 0, "refusal");
    for (unsigned i = 0; i < sizeof buf; i++)
        CHECK(buf[i] == (char)(i + 1), "refusal modified output");
    note("V14 refused without touching output");
""" + anchor)
anchor = '&& GetLastError() == ERROR_INSUFFICIENT_BUFFER,\n          "the VxD\'s error code");'
guest = splice(guest, anchor, """&& GetLastError() == ERROR_INSUFFICIENT_BUFFER
          && n == 0 && same(buf, "fedcba", 6),
          "the VxD's error code");""")

if mode == "warm":
    from fpu import prepare as warm_guest
    guest = warm_guest(guest)

for name, body in (("dioctest.asm", driver),
                   ("dioc.c", dc), ("vmm.c", vmm), ("cpu.c", cpu),
                   ("vxdcall.asm", asm), ("negative.c", guest)):
    path = lab / name
    if path.exists():
        if path.read_text(encoding="utf-8") != body:
            raise SystemExit(f"stale copy: {path}")
    else:
        with path.open("x", encoding="utf-8", newline="\n") as out:
            out.write(body)
