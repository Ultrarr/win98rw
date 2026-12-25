# Synchronous VxD stack checks

Use these opt-in builds on disposable QEMU 486 disks. The stack checks
move DIOCTEST code 1 to a separate stack except in the control and
`wait` modes. Only `wait` moves the two code 11 calls. All calls
return synchronously. These DIOCTEST modes cannot switch to another
thread while a driver waits or resume a faulted call. The separate
[WAITVXD experiment](#run-a-win32-peer-while-waitvxd-waits) below
allows a single peer to run during a wait.

The anchors of all generators match the kernel and KERNEL32 of
25 December 2026 (#829). Every build below was made and its win98rw boots
passed the checkers then, except [the real drivers](#real-drivers-on-a-486).
The SE boots were not repeated.

## Build from the repository root

Use Bash and the project [toolchain](../../../docs/BUILD.md). Start
with a clean `build/vxdstack` directory. Each generator checks its source
anchors and refuses stale copies in the mode's `src` directory. The
ordinary kernel needs neither generator nor the extra make fragment.
The guest programs share `lab.h` and the log checkers `vxdlog.py`.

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
python3 "$t/bench.py" --generate policy
make -f Makefile -f "$t/lab.mk" CPU=486 B="$d/cost" v14-lab
make -f Makefile -f "$t/lab.mk" CPU=486 B="$d/policy" v14-lab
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
    local exe=${V14_EXE:-DIOCTEST} vxd=${V14_DRIVER:-DIOCTEST}
    local dll=${V14_DLL:-$d/control/KERNEL32.DLL}
    local -a serial=(-serial none) startup=('@ECHO OFF')
    if [[ ${V14_UART:-0} == 2 ]]; then
        serial=(-serial null -serial null)
    elif [[ ${V14_UART:-0} == 1 ]]; then
        serial=(-serial null -serial null)
        startup+=('SET W98RW_COM=OFF')
    fi
    shift 4
    test ! -e "$run"
    mkdir -p "$run"
    cp "$base" "$run/guest.img"
    local disk="$run/guest.img@@32256"
    printf '%s\r\n' "${startup[@]}" 'W98RW /T TESTVXD.VXD' "W32RUN $exe /T" 'DONE' > "$run/AUTOEXEC.BAT"
    mcopy -o -i "$disk" "$run/AUTOEXEC.BAT" "$kernel/W98RW.SYS" "$dll" ::/
    mcopy -o -i "$disk" "$client" "::/$exe.EXE"
    mcopy -o -i "$disk" "$driver" "::/$vxd.VXD"
    sha256sum "$base" "$kernel/W98RW.SYS" "$kernel/kernel.map" "$dll" \
        "$client" "$driver" "$run/guest.img" > "$run/inputs.sha256"
    timeout 180 qemu-system-i386 -cpu 486 -m "${V14_RAM:-20}" -vga cirrus -display none \
        -no-reboot -nic none "${serial[@]}" -monitor none -boot c \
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

The `policy` build has seven slots with its own client. A calls the
worker directly. B allocates one page per call and C also clears it.
D switches to one page that is kept and E clears that page. F and G
repeat B and C with eight pages. Seven rounds rotate the order. The
kernel frees the kept page after the last block and prints how many
frames the allocator looked at.

```sh
for mode in policy-control policy
do
    kernel="$d/${mode/policy-control/control}"
    run="$d/timing/$mode"
    boot_v14 "$run" "$kernel" "$d/policy/V14COST.EXE" "$d/policy/DIOCTEST.VXD" \
        -icount shift=5,sleep=off
    python3 "$t/bench.py" "$mode" "$run/guest.log" > "$run/cost.json"
done
```

Leave the host idle. With `sleep=off` the guest clock runs ahead while
the host reads the disk, and ATA requests can time out on a busy host.
Repeat such a boot. Its log has no timing records.

## Run a Win32 peer while WAITVXD waits

Use the `boot_v14` function above with a fresh `build/test.img` as the
source. These three runs are independent of the DIOCTEST builds. Use
plain QEMU 486 with 20 MiB, an x87 for `contexts`, and no instruction
counting. Start with clean control and peer build directories or reuse
the ordinary control build from the same checkout.

```sh
set -e
d=build/vxdstack
t=tools/bench/vxdstack
base=build/test.img
make CPU=486 B="$d/control" "$d/control/W98RW.SYS" "$d/control/KERNEL32.DLL"
python3 "$t/peer.py"
python3 "$t/peer_x87.py"
make -f Makefile -f "$t/lab.mk" CPU=486 B="$d/peer" v14-lab

for mode in control peer contexts
do
    kernel="$d/peer"
    client="$d/peer/VXDWAIT.EXE"
    case "$mode" in
        control) kernel="$d/control" ;;
        contexts) client="$d/peer/V15CTX.EXE" ;;
    esac
    run="$d/peer-runs/$mode"
    V14_EXE=VXDWAIT V14_DRIVER=WAITVXD boot_v14 \
        "$run" "$kernel" "$client" "$d/peer/WAITVXD.VXD" -accel tcg,tb-size=16
    python3 "$t/peer_check.py" "$mode" "$kernel/kernel.map" "$run/guest.log"
done
```

The overrides apply only to this invocation of the helper. Each disk
receives `WAITVXD.VXD` and the selected client as `VXDWAIT.EXE` in its
root. Startup runs `W98RW /T TESTVXD.VXD`, `W32RUN VXDWAIT /T` and `DONE`.
Keep the raw logs, input hashes and clean FAT reports from all three runs.
For the [recorded series](../../../docs/BENCH.md#g10b-peer-signal-and-return),
alternate `peer` and `contexts` three times, then boot the control.
Use distinct run directories. The TCG option limits the host translation
cache. It does not change the guest RAM.

Every boot must first report `WTR source=timer signals=1 returns=1`
for the 100 ms event. In the thread test, W marks entry into the wait
and G opens the gate after 50 ms. P marks the peer's signal request,
T the fallback timer winning after 500 ms, and R the wait returning.

| Mode | Required thread result | Interpretation |
|---|---|---|
| `control` | `WGTRP source=timer` | The timer supplies the token. The peer runs after the wait returns. |
| `peer` | `WGPR source=peer` | The peer signals while the owner is still in Wait_Semaphore. |
| `contexts` | `WGPR source=peer` | The same kernel also passes the guest's independent x87, FS, TEB and TLS checks in both threads. |

Require one signal and one return in each case. The diagnostic kernel
prints a `V15` record between R and `source=peer`. The checker validates
it against the matching map before joining the two parts. It checks the
return to the original thread and ESP, separate stacks, consumed token
and restored frame counts. In `contexts`, require `G10a contexts PASS`
immediately before `G10a done`. All modes require driver unload, client
exit zero and `ALL TESTS DONE`.

This experiment parks one synchronous WAITVXD code 2 call on a 32 KiB
stack. A second 32 KiB stack takes kernel entries from the only runnable
peer in the same address space. The owner resumes after the peer's code 3
dispatch finishes. The experiment stops on unexpected state. It does
not cover arbitrary drivers, cancellation, teardown during a wait or
recovery from a fault.

## Compare semaphore wake order with Windows 98 SE (G10c)

Build the [Win32 client](queue.c) and [dynamic VxD](queue.asm) once.
Use the same two files for both systems, one instance per fresh boot.
Use the Bash session with `boot_v14` from [Guest disks](#guest-disks),
a clean queue build directory and a new output directory.
When changing revisions, rename the old `build/vxdstack/queue` directory
before the first step. `make clean` leaves generated files in `src/`.

```sh
set -e
d=build/vxdstack
t=tools/bench/vxdstack
q="$d/queue"
runs="$d/queue-runs"
make -f Makefile -f "$t/lab.mk" CPU=486 B="$q" vq-guests
mkdir "$runs"
sha256sum "$q/VQTEST.EXE" "$q/QUEUEVXD.VXD" > "$runs/guests.sha256"
```

### Record the SE reference first

Use a local, disposable copy of the [SE reference installation](../../../docs/BENCH.md#the-reference-image).
Start with an empty StartUp folder on the copy so no other probe runs.
The example assumes an English installation on a raw IDE disk with its
partition at sector 63. Set `SE_DISK` to that copy. The client opens
`C:\QUEUEVXD.VXD` by absolute path. Keep the original SE runtime.

```sh
disk="${SE_DISK:?set SE_DISK to the disposable SE copy}@@32256"
mcopy -i "$disk" "$q/QUEUEVXD.VXD" ::/
mcopy -i "$disk" "$q/VQTEST.EXE" "::/WINDOWS/START MENU/PROGRAMS/STARTUP/"
sha256sum "$SE_DISK" > "$runs/se-disk.sha256"
timeout 330 qemu-system-i386 -cpu 486 -m 20 -accel tcg,tb-size=16 \
    -vga cirrus -display none -no-reboot -nic none -serial none \
    -monitor stdio -boot c -rtc base=2026-01-15T12:00:00 \
    -debugcon "file:$runs/SE.log" \
    -drive "file=$SE_DISK,format=raw,if=ide,index=0,snapshot=on"
python3 "$t/queue_check.py" se "$runs/SE.log" > "$runs/se.json"
```

Watch port 0xE9 with `tail -F build/vxdstack/queue-runs/SE.log` in
another terminal. Enter `quit` in the QEMU monitor after `VQ DONE` or
`VQ FAIL`. SE stays at the desktop after the client exits. Reject a
timeout, a failure or an incomplete run. Keep the disk identity and
command line with the raw log. Both systems can report the same
`GetVersion()` value.

### Check the isolated win98rw kernel

```sh
base=build/test.img
make CPU=486 B="$d/control" "$d/control/KERNEL32.DLL"
python3 "$t/queue.py"
make -f Makefile -f "$t/lab.mk" CPU=486 B="$q" v14-lab
sha256sum -c "$runs/guests.sha256"
V14_EXE=VQTEST V14_DRIVER=QUEUEVXD boot_v14 \
    "$runs/rw" "$q" "$q/VQTEST.EXE" "$q/QUEUEVXD.VXD" -accel tcg,tb-size=16
python3 "$t/queue_check.py" rw "$runs/rw/guest.log" --pages-per-stack 1 --reference "$runs/SE.log" \
    > "$runs/rw.json"
```

The ordinary build supplies KERNEL32.DLL. The generated kernel parks
the waiting calls and records its choices in `VQK`. The `rw` check alone
validates the kernel trace, driver unload and clean exit. Include
`--reference` to require the same return order as SE in every round.
Keep the map, input hashes, FAT check and both raw logs for each pair.

### Read the three rounds

Each round starts with one empty semaphore. The controller starts
waiters 1, 2 and 3 in order, each on its own handle. It waits for the
driver's delayed 50 ms event before starting the next waiter. Require
`W1G1W2G2W3G3` before the first signal. Letters in each column below
give the priorities of threads 1, 2 and 3 in that order. L, N and H
mean Win32 lowest, normal and highest.

| Round | At entry | At signal | What it checks |
|---|---|---|---|
| 1 | NNN | NNN | Observe how equal priorities are resolved. |
| 2 | LHN | LHN | Distinguish priority selection from arrival order. |
| 3 | LHN | NLH | Change priorities after all three gates to test when the queue reads them. |

Each `P` marks one controller request for `Signal_Semaphore_No_Switch`.
The controller joins one thread and checks its ID against the driver's
return record (`R` and the ID) before posting again. Require three distinct returns and
zero timeouts. The four-second fallback (`T`) can release blocked calls
even when the controller never runs. Any such release invalidates
the round. The SE check records the observed permutation without
assuming a tie rule. On win98rw also check the live priority of each
selection and the release of all three stacks. The ordinary win98rw
kernel can serve as a negative control. While its first waiter holds
the CPU, the controller cannot start the second waiter. Expect the
fallback and reject that log as a successful queue run.

This test covers one process, one semaphore and one outstanding post
at a time. It leaves cancellation, teardown during a wait, simultaneous
posts, immediate switching and performance under load untested.

## Check the dynamic queue and stack budget

Use the preceding queue setup and the same SE reference log. For each
size, save the kernel and map before switching sizes. The queue build
always recompiles the object that chooses the allocation size.
The default is one page. Eight pages reproduce the previous allocation
size using the new queue. Two pages are also accepted for diagnosis.

```sh
for pages in 8 1; do
    make -f Makefile -f "$t/lab.mk" CPU=486 B="$q" VQ_STACK_PAGES="$pages" v14-lab vq-scale
    sha256sum -c "$runs/guests.sha256"
    out="$runs/pages-$pages"
    mkdir "$out"
    cp "$q/W98RW.SYS" "$q/kernel.map" "$out/"
    V14_EXE=VQTEST V14_DRIVER=QUEUEVXD boot_v14 \
        "$out/three" "$out" "$q/VQTEST.EXE" "$q/QUEUEVXD.VXD" -accel tcg,tb-size=16
    python3 "$t/queue_check.py" rw "$out/three/guest.log" \
        --pages-per-stack "$pages" --reference "$runs/SE.log"
    for ram in 20 8; do
        if [ "$ram" = 8 ] && [ "$pages" = 8 ]; then continue; fi
        V14_RAM="$ram" V14_EXE=VQSCALE V14_DRIVER=SCALEVXD boot_v14 \
            "$out/scale-$ram" "$out" "$q/VQSCALE.EXE" "$q/SCALEVXD.VXD" -accel tcg,tb-size=16
        python3 "$t/queue_check.py" scale "$out/scale-$ram/guest.log" --pages-per-stack "$pages"
    done
done
```

Only run [VQSCALE](scale.c) and [SCALEVXD](scale.asm) on disposable
win98rw guests with the queue hooks. They share a single worker handle.
After the fourth admission in round one, a special request (ID 65535)
temporarily holds every unpromised frame with interrupts disabled.
Require error 8, zero output bytes and no extra driver entry or event.
The following ordinary caller must be able to reuse the same gate.
The driver has no fallback timer. Keep the external timeout.

Check 40 simultaneous waiters twice. First change all priorities to
normal and require FIFO. Then assign low, normal, high cyclically after
arrival. Require all high IDs, then normal, then low, in arrival order
within each group. One post must correspond to one completed Win32
thread and one driver return. Check both frame counts at each allocation
and release, no outstanding pages at the end, and the largest observed
fill-pattern depth per round. The 192-byte header and two 64-byte
sentinels come out of the allocation. A sentinel detects corruption
after the fact and cannot stop a stack overflow.

## Check posts that race with a wait

[RACEVXD](race.asm) takes COM1 and COM2 for each round and gives them
back. Its caller waits with interrupts off. [VRTEST](race.c) runs
rounds 1–18 on both systems. The `/T` that `boot_v14` passes adds
rounds 19–24, which need the lab kernel. Both UARTs must be idle.

| Rounds | What happens |
|---|---|
| 1 | A post arrives before any wait. |
| 2–5 | The call posts itself, enters with COM1 pending, lets the service run an event that posts, or takes COM1 just before the service. |
| 6 | COM2 interrupts at entry, during another call and in ring 3 code. |
| 7–15 | Caller 1 is blocked. Caller 2 brings one post by its own call, COM1 or an event, at equal, higher and lower priority. |
| 16–17 | Three nested waits in event callbacks, in the controller and in a call that then blocks. The outermost gets its post first. |
| 18 | 64 calls with one post each. |
| 19–24 | The kernel raises COM1 after its last look at the count or once the caller is linked. |

```sh
set -e
base=build/test.img
d=build/vxdstack
t=tools/bench/vxdstack
q="$d/queue"
vr="$d/race-runs"
mkdir -p "$vr"
python3 "$t/queue.py"
python3 "$t/queue_k32.py"
make -f Makefile -f "$t/lab.mk" CPU=486 B="$q" v14-lab vq-runtime vq-race
```

Boot SE as [described above](#record-the-se-reference-first) with
VRTEST.EXE in StartUp, RACEVXD.VXD in the root and
`-serial null -serial null` instead of `-serial none`. Keep the log as
`$vr/se.log` and stop after `VR DONE` or `VR FAIL`.

```sh
python3 "$t/race_check.py" se "$vr/se.log"
for ram in 8 20; do
    V14_UART=1 V14_RAM="$ram" V14_DLL="$q/KERNEL32.DLL" V14_EXE=VRTEST V14_DRIVER=RACEVXD \
        boot_v14 "$vr/rw-$ram" "$q" "$q/VRTEST.EXE" "$q/RACEVXD.VXD" -accel tcg,tb-size=16
    python3 "$t/race_check.py" rw "$vr/rw-$ram/guest.log" --reference "$vr/se.log"
done
```

W and R mark a caller's wait and return, P a post, H and E the interrupt
or event that made it, N and n a nested wait and its return, D the
deepest callback. A dot means that no other call returned for 120 ms.
The checker requires the exact trace, equal posts and returns, and
from the kernel how many calls parked (`parked`) or found their token
on the way (`early`). `differs_from_se` must be `[16]`: SE runs the
released caller before the controller leaves its outermost wait. On the
ordinary kernel expect round 1 to stop with `nothing signalled it`.

## Burst signals, timer IRQ and deferred termination

Use a fresh queue build directory and the Bash function in
[Guest disks](#guest-disks). Generate both halves of the lab before
building. A previous queue directory can contain stale generated copies.
Use the resulting KERNEL32.DLL only with this kernel on a disposable
guest. Its private TerminateThread request can return ERROR_IO_PENDING.

```sh
set -e
base=build/test.img
d=build/vxdstack
t=tools/bench/vxdstack
q="$d/queue"
vb="$d/burst-runs"
mkdir -p "$vb"
python3 "$t/queue.py"
python3 "$t/queue_k32.py"
make -f Makefile -f "$t/lab.mk" CPU=486 B="$q" v14-lab vq-runtime vq-scale vq-burst
sha256sum "$q/VBTEST.EXE" "$q/BURSTVXD.VXD" > "$vb/pair.sha256"
```

Repeat [the SE reference boot](#record-the-se-reference-first) twice
with VBTEST.EXE in StartUp, BURSTVXD.VXD in the root and no other
probe. Use the original SE runtime. Use fresh snapshots and separate
logs `$vb/se1.log` and `$vb/se2.log`. Stop after `VB DONE` or `VB FAIL`.
Set the host timeout above the boot time. There is no fallback post.

```sh
sha256sum -c "$vb/pair.sha256"
for i in 1 2; do
    python3 "$t/burst_check.py" se "$vb/se$i.log"
done
for ram in 20 8; do
    V14_RAM="$ram" V14_DLL="$q/KERNEL32.DLL" V14_EXE=VBTEST V14_DRIVER=BURSTVXD \
        boot_v14 "$vb/rw$ram" "$q" "$q/VBTEST.EXE" "$q/BURSTVXD.VXD" -accel tcg,tb-size=16
    for i in 1 2; do
        python3 "$t/burst_check.py" rw "$vb/rw$ram/guest.log" --reference "$vb/se$i.log"
    done
done
```

The new [client](burst.c) and [driver](burst.asm) admit three waiters
at low, high and normal priority. Check all four rounds. The client
holds all handles through driver cleanup.

1. Post three times with interrupts masked across the burst. Require
   three P marks before the first R, then one return per ID.
2. Arm a global timeout. Its first callback (N) posts nothing. The
   second callback (T) checks for zero returns, then posts three times.
   Require three IRQ0 posts on win98rw and none in the other rounds.
3. Request termination of waiter 2 with code 77. Expect WAIT_TIMEOUT
   on the first zero-time wait even though the exit code is visible.
   After two posts, require 2 and 3 finished and 1 still waiting.
   Post once more. Require driver returns from all three and application
   returns from 1 and 3 only (mask 5).
4. Repeat the first round with newly created threads before unloading.

The checker validates these conditions on both guests, the win98rw
kernel counters and the release of every stack. Compare every observed
order. `--reference` reports differing permutations explicitly.
Add `--exact-order` to reject any difference. The two SE boots can
themselves differ when several calls are released at once. Rerun
QUEUEVXD and SCALEVXD with the same V14_DLL override and the one-page
kernel to check single-post behavior and memory pressure.

## Check semaphore handoff, UART interrupts and last close

Use [boot_v14](#guest-disks) in Bash, a clean queue build directory
and a new run directory. If switching revisions, rename the old
`build/vxdstack/queue` before starting. `make clean` leaves its
generated `src/` in place. Build [VLTEST.EXE](life.c) and
[LIFEVXD.VXD](life.asm) once for both guests. Keep the SE runtime on
SE. Only the win98rw experiment uses the queue kernel and its matching
KERNEL32.DLL.

```sh
set -e
d=build/vxdstack
t=tools/bench/vxdstack
q="$d/queue"
vl="$d/life-runs"
mkdir -p "$d"
mkdir "$vl"
make -f Makefile -f "$t/lab.mk" CPU=486 B="$q" vq-life
sha256sum "$q/VLTEST.EXE" "$q/LIFEVXD.VXD" > "$vl/pair.sha256"
```

Set `SE_DISK` to a fresh disposable copy as in
[the SE reference boot](#record-the-se-reference-first), with an empty
StartUp folder and C: at sector 63. Provide two emulated UARTs with
null backends. Watch the separate E9 log and enter `quit` at the QEMU
monitor after `VL DONE` or `VL FAIL`. Reject a timeout or incomplete log.

```sh
boot_vl_se() {
    local image=$1 driver=$2 run=$3 disk="$1@@32256"
    mcopy -i "$disk" "$driver" ::/
    mcopy -i "$disk" "$q/VLTEST.EXE" "::/WINDOWS/START MENU/PROGRAMS/STARTUP/"
    sha256sum "$image" > "$run/se-disk.sha256"
    timeout 330 qemu-system-i386 -cpu 486 -m 20 -accel tcg,tb-size=16 \
        -vga cirrus -display none -no-reboot -nic none -serial null -serial null \
        -monitor stdio -boot c -rtc base=2026-01-15T12:00:00 \
        -debugcon "file:$run/se.log" \
        -drive "file=$image,format=raw,if=ide,index=0,snapshot=on"
}
boot_vl_se "${SE_DISK:?set SE_DISK to the disposable SE copy}" "$q/LIFEVXD.VXD" "$vl"
python3 "$t/life_check.py" se "$vl/se.log" > "$vl/se.json"
```

For win98rw, `V14_UART=1` gives the helper the same two serial devices
and inserts `SET W98RW_COM=OFF` before `W98RW /T TESTVXD.VXD`. This
leaves the UARTs free for the probe. The cross-process run uses
`V14_UART=2` with both ports and the normal serial driver settings.
Other runs default to `-serial none`.
Keep each kernel and map together before rebuilding the next variant.
Start with both switches off. Then enable `VQ_RETRY_UNLOAD=1` with
each handoff mode. The checker uses `--retry-unload` only for those
two win98rw boots. The SE reference stays the same in all three runs.

```sh
base=build/test.img
python3 "$t/queue.py"
python3 "$t/queue_k32.py"
run_vl_rw() {
    local preempt=$1 retry=$2 driver=$3 logs=$4
    local kernel="$vl/preempt-$1-retry-$2" run="$4/preempt-$1-retry-$2"
    shift 4
    local -a flags=("$@")
    if [[ $preempt == 1 ]]; then flags+=(--preemptible); fi
    if [[ $retry == 1 ]]; then flags+=(--retry-unload); fi
    sha256sum -c "$logs/pair.sha256"
    V14_UART=1 V14_RAM=20 V14_DLL="$kernel/KERNEL32.DLL" V14_EXE=VLTEST V14_DRIVER=LIFEVXD \
        boot_v14 "$run/rw" "$kernel" "$q/VLTEST.EXE" "$driver" -accel tcg,tb-size=16
    python3 "$t/life_check.py" rw "$run/rw/guest.log" "${flags[@]}" \
        --reference "$logs/se.log" > "$run/rw.json"
}
build_vl_rw() {
    local preempt=$1 retry=$2 out="$vl/preempt-$1-retry-$2"
    make -f Makefile -f "$t/lab.mk" CPU=486 B="$q" VQ_STACK_PAGES=1 \
        VQ_PREEMPTIBLE="$preempt" VQ_RETRY_UNLOAD="$retry" v14-lab vq-runtime vq-life
    mkdir "$out"
    cp "$q/W98RW.SYS" "$q/kernel.map" "$q/KERNEL32.DLL" "$out/"
    run_vl_rw "$preempt" "$retry" "$q/LIFEVXD.VXD" "$vl"
}
# Arguments are VQ_PREEMPTIBLE and VQ_RETRY_UNLOAD, in that order.
build_vl_rw 0 0
build_vl_rw 0 1
build_vl_rw 1 1
```

Read all seven rounds alongside the raw logs and FAT reports.

* In rounds 1 and 7 the waiter has higher priority. B and A surround
  `Signal_Semaphore` (28h), R marks the driver's return from the wait,
  X the worker's return to user code and M the controller's return.
  The default hands off at the end of the IOCTL (`BARXM`, as observed
  on SE). The optional `VQ_PREEMPTIBLE=1` path switches inside 28h
  (`BRXAM`). Round 2 uses a lower-priority waiter (`BAMRX`).
* Rounds 3 and 4 use COM1 on IRQ 4 and COM2 on IRQ 3. Require the
  hardware callback H, a single post via 131h and release of the line
  on win98rw. On SE, `irq=50` records an unavailable probe and a
  fallback through 28h. Count only `irq=0` with H as hardware coverage.
* Round 5 closes the last handle before a 400 ms timer signals the
  waiter. Round 6 exits a child with code 42 during that wait. Inspect
  C (close notification), U (unload request), T (timer) and R. U alone
  cannot prove unload because the driver can refuse an early request.
  With the default `VQ_RETRY_UNLOAD=0`, the driver stays resident after
  the round 5 refusal. Rounds 6 and 7 reuse that instance, as on SE.
  With `VQ_RETRY_UNLOAD=1`, expect a second U after R in round 5,
  an actual unload record and a fresh load in each subsequent round.

`--reference` reports differing traces by round, including fallback and
close timing. Preserve these differences even when both runs complete.

### Check whether the same driver stays resident

Continue in the same Bash session. Set `SE_RES_DISK` to another fresh
disposable SE copy with an empty StartUp folder. Reuse both saved
`VQ_PREEMPTIBLE=0` kernels with their matching DLLs and the original
VLTEST.EXE. The extra target builds a separate
`build/vxdstack/queue/residency/LIFEVXD.VXD` under the same guest name.
Boot SE as above and quit at the completion marker. `boot_v14` creates a
new win98rw disk from `base`.

```sh
res="$vl/residency"
mkdir "$res"
make -f Makefile -f "$t/lab.mk" CPU=486 B="$q" vq-residency
sha256sum -c "$vl/pair.sha256"
driver="$q/residency/LIFEVXD.VXD"
sha256sum "$q/VLTEST.EXE" "$driver" > "$res/pair.sha256"
test ! "${SE_RES_DISK:?set SE_RES_DISK to a fresh SE copy}" -ef "$SE_DISK"
boot_vl_se "$SE_RES_DISK" "$driver" "$res"
python3 "$t/life_check.py" se "$res/se.log" --residency > "$res/se.json"
run_vl_rw 0 0 "$driver" "$res" --residency
run_vl_rw 0 1 "$driver" "$res" --residency
```

I marks `SYS_DYNAMIC_DEVICE_INIT`. The digit immediately before D counts
begin calls in this image. In rounds 5 through 7 expect `I1D`, `2D`,
`3D` on SE and the default kernel. With a retry, expect `I1D` in all
three rounds. `--residency` applies to both logs in the comparison.
Keep the ordinary VLTEST logs separate.

## Check multiple open handles and external process termination

Use [boot_v14](#guest-disks) in Bash and a fresh
`build/vxdstack/queue` directory. Save any previous queue build under
another name first, including its generated sources. Build the pair
once. [VXTEST.EXE](cross.c) needs the [LIFEVXD.VXD](life.asm) from
`cross/` with both `LIFE_CROSS` and `LIFE_RESIDENCY` enabled.

```sh
set -e
d=build/vxdstack
t=tools/bench/vxdstack
q="$d/queue"
vx="$d/cross-runs"
mkdir -p "$d"
mkdir "$vx"
make -f Makefile -f "$t/lab.mk" CPU=486 B="$q" vq-cross
driver="$q/cross/LIFEVXD.VXD"
sha256sum "$q/VXTEST.EXE" "$driver" > "$vx/pair.sha256"
```

Set `SE_CROSS_DISK` to a fresh disposable SE copy as in
[the reference boot](#record-the-se-reference-first). Start with an
empty StartUp folder and C: at sector 63. Copy only the client and
driver to SE. For the recorded comparison both guests had two UARTs with null backends. Watch the E9
log separately and enter `quit` at the QEMU monitor on `VX DONE` or
`VX FAIL`. Reject timeouts and incomplete logs.

```sh
disk="${SE_CROSS_DISK:?set SE_CROSS_DISK to the disposable SE copy}@@32256"
mcopy -i "$disk" "$driver" ::/
mcopy -i "$disk" "$q/VXTEST.EXE" "::/WINDOWS/START MENU/PROGRAMS/STARTUP/"
sha256sum "$SE_CROSS_DISK" > "$vx/se-disk.sha256"
timeout 330 qemu-system-i386 -cpu 486 -m 20 -accel tcg,tb-size=16 \
    -vga cirrus -display none -no-reboot -nic none -serial null -serial null \
    -monitor stdio -boot c -rtc base=2026-01-15T12:00:00 \
    -debugcon "file:$vx/se.log" \
    -drive "file=$SE_CROSS_DISK,format=raw,if=ide,index=0,snapshot=on"
python3 "$t/cross_check.py" se "$vx/se.log" > "$vx/se.json"
```

Generate the queue kernel and its matching KERNEL32.DLL together for
win98rw. Use the same two guest files as on SE.

```sh
base=build/test.img
python3 "$t/queue.py"
python3 "$t/queue_k32.py"
make -f Makefile -f "$t/lab.mk" CPU=486 B="$q" VQ_STACK_PAGES=1 \
    VQ_TRACE_WAIT=0 VQ_RETRY_UNLOAD=0 VQ_PREEMPTIBLE=0 v14-lab vq-runtime
sha256sum -c "$vx/pair.sha256"
V14_UART=2 V14_RAM=20 V14_DLL="$q/KERNEL32.DLL" V14_EXE=VXTEST V14_DRIVER=LIFEVXD \
    boot_v14 "$vx/rw" "$q" "$q/VXTEST.EXE" "$driver" -accel tcg,tb-size=16
python3 "$t/cross_check.py" rw "$vx/rw/guest.log" --reference "$vx/se.log" > "$vx/rw.json"
```

* Round 1 opens the driver twice. The first close (`LCK`) must leave
  the waiter parked. The second handle runs a nested semaphore wait
  with one event callback (`[NVvn]`) before waking the original waiter
  (`BARXM`). Only the final close requests unload (`LCUK`).
* In round 2 the child arms a 400 ms timer and signals readiness.
  The parent calls `TerminateProcess` with code 77. SE already reports
  that code while a zero-time wait still returns 258. Expect `TRCU`
  before the second poll one second later, with no worker return to
  user code. The second poll must report completion and code 77.
  If `ZTRX` precedes `term=1`, the timer and worker returned before
  the parent logged the immediate result. Preserve this racing trace
  separately. It cannot establish that termination suppressed the
  worker's user-mode return.
* Round 3 adds a third open (`Hh`). The worker waits on the second
  handle while the controller closes the first. The third runs the
  nested call and signals the waiter. After cleanup, closing the
  second handle must leave the third valid for the final close
  (`FLCKLCUK`). Require two aliases and one nested call on win98rw.
* Require a fresh driver initialization and session 1 in each round.
  Check `VXK` and `VLK` for balanced stack allocations and releases
  and inspect `rw/fsck.txt`. These probes cover one parked waiter and
  a single nested call. They do not test arbitrary process teardown
  or multiple simultaneous nested waits.

## Real drivers on a 486

Use a fresh 486 integration build (`make CPU=486 B=build images`) and
a clean queue directory. Set `SE_IOS` to the private SE
`WINDOWS/SYSTEM/IOSUBSYS` directory. Keep proprietary files and guest
disks out of commits. Use one fixed, 486-tested `CD_FULL` for the full
CDW32 check. The Windows host run used the copy from its original test
disk because the local MinGW formatting library used SSE2. The second
invocation uses the current build's data-only check.

```sh
set -e
t=tools/bench/vxdstack
q=build/vxdstack/queue
g=build/vxdstack/real-runs
mkdir -p build/vxdstack
mkdir "$g"
python3 "$t/queue.py"
python3 "$t/queue_k32.py"
make -f Makefile -f "$t/lab.mk" CPU=486 B="$q" VQ_TRACE_WAIT=1 v14-lab vq-runtime
printf '%s\r\n' '@ECHO OFF' 'SET W98RW_IOSLOG=1' 'W98RW /T IFSTEST.VXD TESTVXD.VXD' \
    'IFSDOS /T' 'W32RUN IFSW32 /T' 'IFSDOS /T /Z' 'CDDOS /T' 'W32RUN CDW32 /T' \
    'W32RUN CDREAD /T /R' 'LFNDOS /T' 'W32RUN DIOCTEST /T' 'DONE' > "$g/AUTOEXEC.BAT"
drivers=("${SE_IOS:?set SE_IOS}"/{VOLTRACK.VXD,CDTSD.VXD,CDVSD.VXD,ESDI_506.PDR})
for pair in build "$q"; do
    for mode in native se; do
        run="$g/${pair##*/}-$mode"
        mkdir "$run"
        cp --reflink=auto build/ifs.img "$run/c.img"
        c="$run/c.img@@32256"
        mcopy -o -i "$c" "$g/AUTOEXEC.BAT" "$pair/W98RW.SYS" "$pair/KERNEL32.DLL" ::/
        mcopy -o -i "$c" "${CD_FULL:-build/CDW32.EXE}" ::/CDW32.EXE
        mcopy -o -i "$c" build/CDW32.EXE ::/CDREAD.EXE
        if [[ $mode == se ]]; then
            mcopy -o -i "$c" "${drivers[@]}" ::/SYSTEM/IOSUBSYS/
            sha256sum "${drivers[@]}" > "$run/drivers.sha256"
        fi
        sha256sum "$pair/W98RW.SYS" "$pair/KERNEL32.DLL" "$run/c.img" \
            build/ifs-disk.img build/cd.iso > "$run/inputs.sha256"
        rc=0
        timeout 240 qemu-system-i386 -cpu 486 -m 20 -vga cirrus -accel tcg,tb-size=16 \
            -display none -monitor none -no-reboot -nic none -serial none -boot c \
            -rtc base=2026-01-15T12:00:00 -debugcon "file:$run/guest.log" \
            -device isa-debug-exit,iobase=0xf4,iosize=0x01 \
            -drive "file=$run/c.img,format=raw,if=ide,index=0,snapshot=on" \
            -drive file=build/ifs-disk.img,format=raw,if=ide,index=1,snapshot=on \
            -drive file=build/cd.iso,format=raw,if=ide,index=2,media=cdrom,readonly=on \
            -drive file=build/floppy.img,format=raw,if=floppy,snapshot=on || rc=$?
        test "$rc" = 1
        grep -a 'ALL TESTS DONE' "$run/guest.log"
    done
done
```

Require IOSTEST, IFSTEST, IFSDOS, IFSW32, IFSDOS ALL RELEASED, CDDOS,
both CDW32 passes, LFNDOS and DIOCTEST, four zero client exits and no
exception, panic, failure or missing stack. For [G01](../../../docs/cleanroom/ios.md#g01-cd-rom-reads-on-qemu)
expect the 79-block CD on E: with native ATAPI and D: with the SE
drivers. On SE's driver stack, match the CD DCB's layers 5, 6, 13, 14
and 22 to VOLTRACK, CDTSD, CDVSD twice and ESDI_506. Check the sector 16
read and the 16-block reads at sectors 29, 45 and 61 in both CDW32 runs.

Map each `VXI from` address to a loaded LE object. The first 12 calls
and later powers of two give sampled stack depths in bytes. IOSTEST
alone cannot establish real driver coverage. Match each `VXW from`
to its return by address and report zero and nonzero tokens separately.
A synchronous calldown on a private stack does not establish a parked
driver wait or a handoff to another thread.

For a separate [G04](../../../docs/cleanroom/ifsmgr.md) boot, use a fresh
64 MiB FAT16 secondary disk (type 06h, LBA 63, four sectors per cluster)
in place of the IFS disk and omit the CD. Put SE's `VMM32/VFAT.VXD`,
`FATDOS.COM` and `FATW32.EXE` on C: with each kernel/DLL pair. Run
`SET W98RW_FATFSD=D`, `W98RW /T VFAT.VXD`, `FATDOS /T`,
`W32RUN FATW32 /T`, `FATDOS /T R` and `DONE`. Check that the D: mount
callback belongs to VFAT and require FATDOS CREATED, FATW32 PASS and
FATDOS PASS. This checks one boot without a remount.

## Control the order of posts and process termination

Use [boot_v14](#guest-disks) in Bash. Start with a clean queue directory
and save the previous kernel, map and matching DLL separately. Build
both probes with tracing off.

```sh
set -e
t=tools/bench/vxdstack
d=build/vxdstack
q="$d/queue"
vc="$d/controlled-runs"
base=build/test.img
python3 "$t/queue.py"
python3 "$t/queue_k32.py"
make -f Makefile -f "$t/lab.mk" CPU=486 B="$q" VQ_STACK_PAGES=1 \
    VQ_TRACE_WAIT=0 VQ_RETRY_UNLOAD=0 VQ_PREEMPTIBLE=0 v14-lab vq-runtime vq-controlled vq-perf
mkdir "$vc"
sha256sum "$q/VCTEST.EXE" "$q/EXITVXD.VXD" > "$vc/pair.sha256"
```

Set `SE_VC_DISK` to a fresh [disposable SE copy](#record-the-se-reference-first)
with an empty StartUp folder. SE uses its own runtime. Watch the E9 log
and quit the monitor at `VC DONE` or `VC FAIL`. Reject a timeout.

```sh
disk="${SE_VC_DISK:?set SE_VC_DISK to the disposable SE copy}@@32256"
mcopy -i "$disk" "$q/EXITVXD.VXD" ::/
mcopy -i "$disk" "$q/VCTEST.EXE" "::/WINDOWS/START MENU/PROGRAMS/STARTUP/"
timeout 330 qemu-system-i386 -cpu 486 -m 20 -accel tcg,tb-size=16 -vga cirrus \
    -display none -no-reboot -nic none -serial null -serial null -monitor stdio \
    -boot c -rtc base=2026-01-15T12:00:00 -debugcon "file:$vc/se.log" \
    -drive "file=$SE_VC_DISK,format=raw,if=ide,index=0,snapshot=on"
python3 "$t/controlled_check.py" se "$vc/se.log" > "$vc/se.json"
for ram in 8 20; do
    sha256sum -c "$vc/pair.sha256"
    V14_UART=2 V14_RAM="$ram" V14_DLL="$q/KERNEL32.DLL" V14_EXE=VCTEST V14_DRIVER=EXITVXD \
        boot_v14 "$vc/rw-$ram" "$q" "$q/VCTEST.EXE" "$q/EXITVXD.VXD" -accel tcg,tb-size=16
    python3 "$t/controlled_check.py" rw "$vc/rw-$ram/guest.log" \
        --reference "$vc/se.log" > "$vc/rw-$ram.json"
done
```

Only the parent posts. The timers acknowledge entry into the driver.
Round 1 waits for the worker's user return X before requesting exit Z.
Rounds 2 and 3 request exit with one and three workers blocked.
Round 4 waits for one of three workers to reach X before Z and releases
the remaining two afterwards. In round 5 the child prints A and spins
in its EXE. Require the win98rw kernel to report `active=1` only here.
Expect code 77 and wait status 258 while any forced return is outstanding,
then status 0 and code 77. Compare the return IDs, child close and final
unload. On win98rw, require `held=0` in each `VCK` record and `forced`
counts of 0, 1, 3, 2 and 1 in round order. Repeat with new output paths
for three boots per configuration. Inspect the FAT reports.

### Delay a post past the synchronous wait timeout

Use a fresh SE disk and a new output directory. Build the long case
separately to keep the original five rounds and their hashes available.

```sh
make -f Makefile -f "$t/lab.mk" CPU=486 B="$q" vq-late
sha256sum "$q/late/VCTEST.EXE" "$q/EXITVXD.VXD"
```

Repeat the SE and win98rw commands above using `$q/late/VCTEST.EXE`
in place of `$q/VCTEST.EXE` everywhere, including the hash checks.
Keep the installed filename VCTEST.EXE. Pass `--late` to both checker
commands and use the long SE log for `--reference`. Allow time for the
31.5 second hold in addition to boot. The child's open must keep the
driver loaded while the parent closes and reopens its own handle.
Require LCOK without another init, a second 258/77 poll after at least
31 seconds, one post and return, no X, final 0/77 and a single unload.
The completion is deliberately late. There is no driver cancellation
or synthetic timeout signal.

## Overlap two process exits

Use the [controlled build](#control-the-order-of-posts-and-process-termination)
and add the following target. The second module has its own DDB and
semaphore. For each SE boot copy both VxDs to the root of a disposable
disk and install only VDTEST.EXE in StartUp. Use the same QEMU settings
as for VCTEST. Stop at VD DONE and save the E9 log as `$vd/se.log`.
Use a fresh directory for every repeat.

```sh
make -f Makefile -f "$t/lab.mk" CPU=486 B="$q" vq-dual
vd="$d/dual-runs"
mkdir "$vd"
sha256sum "$q/VDTEST.EXE" "$q/EXITVXD.VXD" "$q/EXITVXB.VXD" > "$vd/pair.sha256"
```

After recording SE, add EXITVXB to a copy of the base volume. The
[boot helper](#guest-disks) stages EXITVXD and the client.

```sh
python3 "$t/dual_check.py" se "$vd/se.log" > "$vd/se.json"
(
    cp "$base" "$vd/base.img"
    base="$vd/base.img"
    mcopy -i "$base@@32256" "$q/EXITVXB.VXD" ::/
    for ram in 8 20; do
        sha256sum -c "$vd/pair.sha256"
        V14_UART=2 V14_RAM="$ram" V14_DLL="$q/KERNEL32.DLL" V14_EXE=VDTEST V14_DRIVER=EXITVXD \
            boot_v14 "$vd/rw-$ram" "$q" "$q/VDTEST.EXE" "$q/EXITVXD.VXD" -accel tcg,tb-size=16
        python3 "$t/dual_check.py" rw "$vd/rw-$ram/guest.log" \
            --reference "$vd/se.log" > "$vd/rw-$ram.json"
    done
)
```

For a missing signal use `$q/lost/VDTEST.EXE` on both systems. Record
fresh hashes and logs. Keep the installed name VDTEST.EXE. Stage the
same files on a fresh copy and use the QEMU command from the helper
with `snapshot=on` on the drive and `-monitor stdio` instead of
`-monitor none`. After VD HELD check that the VM remains live, quit
through the monitor and verify that the staged disk hash is unchanged.
Pass `--lost` to both checker invocations with the new reference.
A timeout or a guest exit is a failure. Skip the normal shutdown and
FAT checks for this deliberately outstanding wait.

## Suspend the primary thread

Use the [controlled build](#control-the-order-of-posts-and-process-termination)
from a clean queue directory. Build the two extra clients. Only the
suspend client opens EXITVXD. Both clients install as VCTEST.EXE.

```sh
make -f Makefile -f "$t/lab.mk" CPU=486 B="$q" vq-suspend vq-primary
vs="$d/suspension"
mkdir "$vs"
sha256sum "$q/suspend/VCTEST.EXE" "$q/primary/VCTEST.EXE" "$q/EXITVXD.VXD" > "$vs/clients.sha256"
```

Use two independent SE copies with empty StartUp folders. Repeat the
controlled SE commands for each, using the client under `suspend/`
or `primary/`. Stop at VC DONE. Save E9 as `$vs/suspend-se.log` and
`$vs/primary-se.log`. Reject VC FAIL, a timeout or an incomplete trace.
Then use [boot_v14](#guest-disks) in Bash.

```sh
for kind in suspend primary; do
    opts=()
    if [[ $kind == primary ]]; then opts=(--primary); fi
    ref="$vs/$kind-se.log"
    python3 "$t/suspend_check.py" se "$ref" "${opts[@]}"
    for ram in 8 20; do
        sha256sum -c "$vs/clients.sha256"
        run="$vs/$kind-$ram"
        V14_UART=2 V14_RAM="$ram" V14_DLL="$q/KERNEL32.DLL" V14_EXE=VCTEST V14_DRIVER=EXITVXD \
            boot_v14 "$run" "$q" "$q/$kind/VCTEST.EXE" "$q/EXITVXD.VXD" -accel tcg,tb-size=16
        python3 "$t/suspend_check.py" rw "$run/guest.log" "${opts[@]}" --reference "$ref"
    done
done
```

In [controlled.c](controlled.c) rounds 7 and 8 suspend the primary
after the worker has entered the driver. Only round 8 uses an EXE
loop. The parent asks for exit code 77 and posts once after checking
the handle. It never resumes the primary. The private kernel records
suspension at acceptance, the return path and page accounting.
`resumed=1` counts a VxD return on the private stack.

[primary.c](primary.c) checks normal suspension. The child polls an
event. While suspended it must not acknowledge the parent's signal.
ResumeThread must return one. The first child calls ExitThread and
the second calls ExitProcess. Keep the first thread handle open while
the next process starts and check the old exit code again.

## Check the caller's state and page faults

[OWNRVXD](owner.asm) records its registers, selectors, VM, thread and
buffers before a wait and compares them afterwards. OWNRVXB is the same
driver under a second name. [VOTEST](owner.c) runs these rounds.

| Round | Calls | What it checks |
|---|---|---|
| 0 | One, in the parent | A fault in a VMM service before any wait, on a private stack and on the boot stack |
| 1 | Two children, two each | State and buffers with equal linear addresses in both processes |
| 2 | Three | A fault after the wait and one before it, with other calls parked and two posts in one request |
| 3 | Two | The driver itself writes to a released reply page |
| 4 | Three | Both kinds of fault after TerminateProcess with code 77 |

Generate both halves of the queue lab, then build and run it.

```sh
set -e
t=tools/bench/vxdstack
d=build/vxdstack
q="$d/queue"
vo="$d/owner-runs"
python3 "$t/queue.py"
python3 "$t/queue_k32.py"
make -f Makefile -f "$t/lab.mk" CPU=486 B="$q" VQ_STACK_PAGES=1 \
    VQ_TRACE_WAIT=0 VQ_RETRY_UNLOAD=0 VQ_PREEMPTIBLE=0 v14-lab vq-runtime vq-owner
mkdir "$vo"
(
    cp build/test.img "$vo/base.img"
    base="$vo/base.img"
    mcopy -i "$base@@32256" "$q/OWNRVXB.VXD" ::/
    V14_EXE=VOTEST V14_DRIVER=OWNRVXD boot_v14 "$vo/control" "$d/control" \
        "$q/control/VOTEST.EXE" "$q/OWNRVXD.VXD" -accel tcg,tb-size=16
    python3 "$t/owner_check.py" control "$vo/control/guest.log"
    for ram in 8 20; do
        V14_UART=2 V14_RAM="$ram" V14_DLL="$q/KERNEL32.DLL" V14_EXE=VOTEST V14_DRIVER=OWNRVXD \
            boot_v14 "$vo/rw-$ram" "$q" "$q/VOTEST.EXE" "$q/OWNRVXD.VXD" -accel tcg,tb-size=16
        python3 "$t/owner_check.py" rw "$vo/rw-$ram/guest.log"
    done
)
```

`control/VOTEST.EXE` runs round 0 only and needs no queue kernel. For
SE put both VxDs in the root of a [disposable copy](#record-the-se-reference-first)
and `se/VOTEST.EXE`, which runs round 1 only, in StartUp. Check the log
with `owner_check.py se` and pass it to the `rw` check with
`--reference`. `se-freed/VOTEST.EXE` runs round 3 only. SE stops on a
blue screen in OWNRVXD, so use another copy and take a screen dump.

Each `VO c=` line is one call. `mask` names what changed for the driver
(1 registers, 2 ESP, 4 DF, 8 selectors, 10h CR3, 20h VM, 40h thread,
80h DIOCParams, 100h input, 200h stack words), `data` what the client
found wrong in its buffers and `ctx` in its own x87, FS, TLS or flags.
`fl` gives IF and DF after and before the wait. `exc` and `at` give the
exception and its offset in the released page. `VOF` comes from the
kernel for each recovered fault with the calls still parked (`held`)
and the posts not yet used (`pending`). Require `held=0` and equal page
counts in every `VCK`.

## End processes that wait for the disk or share a driver

[TAILVXD](tail.asm) has three semaphores, keeps count of its calls and
timers and refuses to unload while one is left. [VTTEST](tail.c) runs
rounds 1–10. `lost/VTTEST.EXE` runs round 11, which never posts, and
with `/AGAIN` round 12, a second Win32 session after it.
[tail_run.py](tail_run.py) prepares a copy of the disk and slows it down
to 128 KiB/s while the log is between `[slow]` and `[fast]`.

```sh
set -e
t=tools/bench/vxdstack
q=build/vxdstack/queue
vt=build/vxdstack/tail-runs
python3 "$t/queue.py"
python3 "$t/queue_k32.py"
make -f Makefile -f "$t/lab.mk" CPU=486 B="$q" v14-lab vq-runtime vq-tail
mkdir "$vt"
run() { python3 "$t/tail_run.py" "$1" "$vt/$2" --files "$q" "${@:3}"; }
se="${SE_DISK:?set SE_DISK to the disposable SE copy}"
run se se --disk "$se"
run se se-lost --disk "$se" --lost
for ram in 8 20; do
    run rw "rw-$ram" --disk build/test.img --ram "$ram"
    run rw "rw-$ram-lost" --disk build/test.img --ram "$ram" --lost
    python3 "$t/tail_check.py" rw "$vt/rw-$ram/guest.log" --reference "$vt/se/guest.log"
    python3 "$t/tail_check.py" rw "$vt/rw-$ram-lost/guest.log" --lost --reference "$vt/se-lost/guest.log"
done
```

`SE_DISK` is a [disposable copy](#record-the-se-reference-first) with an
empty StartUp folder. The runner works on a copy of it. `se-lost` asks
SE to restart after `VT HELD` and stops at the time limit if it does not.

| Mark | Meaning |
|---|---|
| O, L | The client opens or closes the driver |
| I, C, U, K | Driver init, close notification, unload request, close done |
| Y, ! | The client starts a process, the process is ready |
| W1, G1 | Call 1 enters the driver, its delayed event has run |
| P0, T0 | A post to semaphore 0 by a request or by an armed timer |
| R1, X1 | Call 1 returns from the wait, its thread is back in the EXE |
| Z, E | The parent asks for the exit, the child ends itself |

`wait`, `held`, `mid`, `orphan` and `late` are polls of the process
handle. 258 with the exit code means that the process has its code but
has not ended. `fresh=1 beat=0` means that a new thread ran and that the
stopped reader read nothing more.

The kernel adds one `VTK` line per process. `io=1` means that the
controller waited for the disk when the exit was accepted, `freed` counts
other threads stopped in such a wait, `self` an exit from inside,
`early` calls that found their token. `VTR` appears when a new thread
takes the slot of a stopped one while its request is still out. The
checker reports this as `reused_busy` and does not require it, since
paging on 8 MiB can end the wait first. Repeat until at least one boot
shows it. `VTE` gives the calls and pages dropped at the end of the
Win32 session. The checker requires the exact SE trace in every round.
In round 10 it lets win98rw's parent write `!` before the child's C: a
thread that waits for a signal runs at once there (#729), and the two
processes do not wait for each other at that point.

## Compare ordinary DeviceIoControl calls

Continue with the same build. Set `REF486` and `PREVIOUS` to directories
holding `W98RW.SYS`, `kernel.map` and `KERNEL32.DLL` from the original
486 reference and the preceding queue version respectively. Use one
[VPTEST.EXE](perf.c) and one ordinary DIOCTEST.VXD throughout. Stop
other builds and run the nine boots serially.

```sh
vp="$d/perf-runs"
mkdir "$vp"
sha256sum "$q/VPTEST.EXE" "$q/DIOCTEST.VXD" > "$vp/pair.sha256"
pairs=("${REF486:?set REF486}" "${PREVIOUS:?set PREVIOUS}" "$q")
for r in 0 1 2; do
    for p in 0 1 2; do
        i=$(( (r + p) % 3 ))
        pair=${pairs[i]}
        run="$vp/round-$((r+1))-pair-$i"
        sha256sum -c "$vp/pair.sha256"
        V14_UART=0 V14_RAM=20 V14_DLL="$pair/KERNEL32.DLL" V14_EXE=VPTEST V14_DRIVER=DIOCTEST \
            boot_v14 "$run" "$pair" "$q/VPTEST.EXE" "$q/DIOCTEST.VXD" \
                -accel tcg,tb-size=16 -icount shift=5,sleep=off
        grep -a '^VP ' "$run/guest.log"
    done
done
```

Require one driver load and unload, `VP QPC=1193182 block=128 warm=3 calls=2304`,
rounds 1 through 9, `VP DONE`, client exit zero, `ALL TESTS DONE` and
clean FAT reports. For each operation, take the median block ticks per
boot, then the median of the three boot medians. Multiply by
`1000000 / (1193182 * 128)` for simulated microseconds per checked call.
Keep the adjacent counter pair (`base`) separate. Both the six-byte
reverse and the counter query use ordinary dispatch. This measures
overhead on that path and excludes stack switching and blocked waits.

## Native SB16 playback and semaphore tracing

Use the [trace build](#real-drivers-on-a-486) and a private raw test
disk with [the SE SB16 package](../../../docs/testing/sound.md#native-windows-98-sound-drivers),
the three sound tests and both DIOCTEST files. For each kernel and K32
pair, put the pair and this AUTOEXEC.BAT on a fresh copy at LBA 63.
Replace the SNDTEST line with `SBTEST /T /V` or `W32RUN DSTEST /T` for
the other boots. Run each in a separate output directory.

```sh
printf '%s\r\n' '@ECHO OFF' 'SET BLASTER=A220 I5 D1 H5 P330 T6' \
    'SET W98RW_SOUND=native' 'W98RW /T' 'W32RUN SNDTEST /T /W' \
    'W32RUN DIOCTEST /T' 'DONE' > AUTOEXEC.BAT
cp --reflink=auto "${SB_BASE:?}" c.img
mcopy -o -i c.img@@32256 AUTOEXEC.BAT "${PAIR:?}/W98RW.SYS" "$PAIR/KERNEL32.DLL" ::/
rc=0
timeout 240 qemu-system-i386 -cpu 486 -m 20 -vga cirrus -accel tcg,tb-size=16 \
    -display none -monitor none -no-reboot -nic none -serial none -boot c \
    -rtc base=2026-01-15T12:00:00 -debugcon file:guest.log \
    -device isa-debug-exit,iobase=0xf4,iosize=0x01 -audiodev wav,id=audio,path=guest.wav \
    -device sb16,audiodev=audio -drive file=c.img,format=raw,if=ide,index=0,snapshot=on || rc=$?
test "$rc" = 1
grep -aE '^(VXW |.*TEST: (PASS|FAIL)|DSTEST: 0.3 s|ALL TESTS DONE)' guest.log
```

Repeat DSTEST with `-icount shift=4,align=off,sleep=on`. From the
repository root run `python3 scripts/wavcheck.py "$run/guest.wav" 1000:400 500:500`
for SNDTEST and use `2000:450 1200:200` for both DSTEST recordings.

[All three pairs](../../../docs/bench/g10d-vsb16.json) passed wave-only
playback and DOS DMA in a new VM. Check that IRQ 5 enters SB16.VXD.
Only DIOCTEST produced `VXW` on the trace build, with two zero-token
waits per boot. DirectSound failed check 42 under both clocks. The
300 ms one-shot stopped before the 280 ms lower bound and both tones
fell short. Check the sound client's exit even when DIOCTEST passes.
