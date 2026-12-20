# Synchronous VxD stack check

Use only on disposable 486 test disks. This diagnostic kernel expects
the two specific DIOCTEST requests. It stops on violated invariants
or an unexpected client fault. It cannot suspend, run arbitrary drivers
on the test stack or resume after such a fault.

From the repository root, use the normal cross toolchain and an empty
`build/vxdstack` directory. The generator verifies each insertion point
and writes copies under build. It refuses stale copies. No production
target includes the extra make fragment.

```sh
set -e
d=build/vxdstack
python3 tools/bench/vxdstack/mkcopies.py
make CPU=486 B="$d/control" "$d/control/W98RW.SYS" "$d/control/KERNEL32.DLL"
for mode in positive refusal
do
    make -f Makefile -f tools/bench/vxdstack/lab.mk CPU=486 B="$d/$mode" v14-lab
done
```

Make three copies of a DIOCTEST disk with TESTVXD.VXD present. Use
the control KERNEL32.DLL throughout and the W98RW.SYS from each
corresponding directory. Put the positive DIOCTEST.VXD and DIOCTEST.EXE
on the control and positive disks. Use the refusal DIOCTEST.VXD on
the third disk and install V14NEG.EXE there as DIOCTEST.EXE. Use
the following guest startup on each disk.

```text
W98RW /T TESTVXD.VXD
W32RUN DIOCTEST /T
DONE
```

Boot each disk separately under QEMU with plain 486, 20 MiB, Cirrus,
IDE, no networking, E9 logging and a host timeout. Save each log as
`guest.log` beside its own kernel.map. Check client exit zero,
`DIOCTEST: PASS`, `ALL TESTS DONE` and a read-only FAT check.

```sh
for mode in control positive refusal
do
    python3 tools/bench/vxdstack/check.py "$mode" "$d/$mode/kernel.map" "$d/$mode/guest.log"
done
```

Only code 1 switches stacks. The driver parameters, byte count and
control registers must lie in distinct ranges inside the allocation.
The caller's trap frame stays on the boot stack. The refusal case
first simulates allocation failure and verifies an untouched output,
then runs the same two real calls. Code 11 still waits on the original
stack. See [the observations and limits](../../../docs/BENCH.md#g10b-synchronous-stack-round-trip).
