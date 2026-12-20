# Synchronous VxD stack checks

Use these opt-in builds on disposable QEMU 486 disks. The stack checks
move DIOCTEST code 1 to a separate stack except in the control and
`wait` modes. Only `wait` moves the two code 11 calls. All calls
return synchronously. The tests cannot switch to another thread while
a driver waits or resume a faulted call.

## Build from the repository root

Use Bash and the project [toolchain](../../../docs/BUILD.md). Start
with a clean `build/vxdstack` directory. Each generator checks its source
anchors and refuses stale copies in the mode's `src` directory. The
ordinary kernel needs neither generator nor the extra make fragment.

```sh
set -e
d=build/vxdstack
t=tools/bench/vxdstack
modes="positive refusal pressure irq nested stress warm wait"
make CPU=486 B="$d/control" "$d/control/W98RW.SYS" "$d/control/KERNEL32.DLL"
for mode in $modes
do
    python3 "$t/mkcopies.py" "$mode"
    make -f Makefile -f "$t/lab.mk" CPU=486 B="$d/$mode" v14-lab
done
python3 "$t/bench.py"
make -f Makefile -f "$t/lab.mk" CPU=486 B="$d/cost" v14-lab
```

## Guest disks

Use a fresh copy of the same bootable 486 test disk for each run.
If you need a new integration disk, run `make CPU=486 B=build images`
in a clean checkout. [mkimages.sh](../../../scripts/mkimages.sh)
puts `W98RW.COM`, `W32RUN.COM`, `TESTVXD.VXD`, the Win32 runtime,
`DIOCTEST.EXE`, `DIOCTEST.VXD` and `DONE.COM` in the root of
`build/test.img`. Keep the boot driver `TESTVXD.VXD` and the original
`FDCONFIG.SYS`. Install the selected kernel, client and dynamic VxD
in the root of each copy with the same `control/KERNEL32.DLL`.

Replace the main suite's entire `AUTOEXEC.BAT` on the copy. The helper
uses the isolated [DIOCTEST startup](../../../docs/testing/win32.md#stack-and-buffer-checks-for-g10bd)
without the suite's BLASTER, W98RW_IDEDMA and W98RW_UMB overrides.
Appending another DIOCTEST invocation would run the probe twice.

The helper uses the project's [raw IDE layout](../../../scripts/disk.sh)
with C: at sector 63. Adjust the offset and partition extraction together if
using a different disk. Give each boot a fresh output directory.
The debug exit device returns host status 1 on normal completion.
Verify the guest log separately. Preserve the command line, checksums
of the binaries and matching kernel map, and the read-only FAT report.

```sh
base=build/test.img
boot_v14() {
    local run=$1 kernel=$2 client=$3 driver=$4 rc=0
    shift 4
    test ! -e "$run"
    mkdir -p "$run"
    cp "$base" "$run/guest.img"
    local disk="$run/guest.img@@32256"
    printf '%s\r\n' '@ECHO OFF' 'W98RW /T TESTVXD.VXD' 'W32RUN DIOCTEST /T' 'DONE' > "$run/AUTOEXEC.BAT"
    mcopy -o -i "$disk" "$run/AUTOEXEC.BAT" "$kernel/W98RW.SYS" "$d/control/KERNEL32.DLL" ::/
    mcopy -o -i "$disk" "$client" ::/DIOCTEST.EXE
    mcopy -o -i "$disk" "$driver" ::/DIOCTEST.VXD
    sha256sum "$base" "$kernel/W98RW.SYS" "$kernel/kernel.map" "$d/control/KERNEL32.DLL" \
        "$client" "$driver" "$run/guest.img" > "$run/inputs.sha256"
    timeout 180 qemu-system-i386 -cpu 486 -m 20 -vga cirrus -display none \
        -no-reboot -nic none -serial none -monitor none -boot c \
        -rtc base=2026-01-15T12:00:00 -debugcon "file:$run/guest.log" \
        -device isa-debug-exit,iobase=0xf4,iosize=0x01 \
        -drive "file=$run/guest.img,format=raw,if=ide,index=0" "$@" || rc=$?
    test "$rc" -eq 1
    dd if="$run/guest.img" of="$run/c.img" bs=512 skip=63 status=none
    fsck.fat -n "$run/c.img" > "$run/fsck.txt"
}
```

## Check stack and caller state

The trace control uses the ordinary kernel and the positive client's
EXE and traced VxD. Each other mode uses its own kernel and
`V14TEST.VXD`. The latter includes the two serial code 11 samples.
Use plain 486 without instruction counting for these checks.

| Mode | Client | What to verify |
|---|---|---|
| control | positive/DIOCTEST.EXE | The original kernel runs both code 11 waits on the boot stack. |
| positive | DIOCTEST.EXE | Both code 1 calls return on the original stack with intact boundaries and frame counts. |
| refusal | V14NEG.EXE | A forced refusal leaves the output untouched before the two real calls. |
| pressure | V14NEG.EXE | Fragmentation prevents a contiguous allocation. Release all reserved frames before returning. |
| irq | DIOCTEST.EXE | IRQ 0 arrives after the first stack switch, before entry into the driver. Verify the interrupt frame on the new stack and the return to `v14_irq_cli`. |
| nested | DIOCTEST.EXE | Re-enter the same driver on a second stack while the outer frames remain live. |
| stress | V14NEG.EXE | Combine fragmentation, a timer interrupt and nested dispatch. |
| warm | V14NEG.EXE | Repeat stress with live x87 values and a non-default rounding mode. Requires an x87. |
| wait | DIOCTEST.EXE | Run both code 11 event waits on a separate stack. Each wait must consume its own signal. Code 1 uses the ordinary path. |

```sh
for mode in control $modes
do
    files="$d/$mode"
    client=DIOCTEST.EXE
    case "$mode" in
        control) files="$d/positive" ;;
        refusal|pressure|stress|warm) client=V14NEG.EXE ;;
    esac
    run="$d/runs/$mode"
    boot_v14 "$run" "$d/$mode" "$files/$client" "$files/V14TEST.VXD"
    python3 "$t/check.py" "$mode" "$d/$mode/kernel.map" "$run/guest.log"
done
```

Require `DIOCTEST: PASS`, client exit zero, `ALL TESTS DONE` and
a clean FAT check on every disk. See [observations and limits](../../../docs/BENCH.md#g10b-synchronous-stack-round-trip).

## Measure the cost separately

Run two fresh disks with the **same** `cost/V14COST.EXE` and ordinary
`cost/DIOCTEST.VXD` without stack tracing. Select the ordinary kernel
for the timing control and the cost kernel for the experiment. Run
one VM at a time, with builds stopped. Keep separate output directories
on repeats and reverse the boot order on alternate runs.

```sh
for mode in control cost
do
    run="$d/timing/$mode"
    boot_v14 "$run" "$d/$mode" "$d/cost/V14COST.EXE" "$d/cost/DIOCTEST.VXD" \
        -icount shift=5,sleep=off
    python3 "$t/bench.py" "$mode" "$run/guest.log" > "$run/cost.json"
done
```

The guest uses QueryPerformanceCounter around blocks of 128 calls
after warming each slot. Nine rounds rotate ABC, BCA and CAB. The
ordinary kernel takes the same path for all three slots. In the cost
kernel A calls the worker directly, B also allocates and releases
eight contiguous frames, and C additionally switches stacks and back.
The JSON records raw PIT counts and paired differences per call.
Use B−A for allocation and release, C−B for the stack round trip and
C−A for both. The intervals exclude painting, scanning, scrubbing and
logging. Instruction counting measures virtual time. Keep physical
486 timing and full-system regressions separate.
