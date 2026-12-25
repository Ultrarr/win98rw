# WDM drivers (.SYS)

Windows 98 runs two kinds of kernel drivers: VxDs and WDM drivers. WDM
drivers are the `.SYS` files of Windows 98 SE and later hardware, such as
the AC'97 sound drivers for ICH, ALi and VIA chipsets, and USB. Windows 98
loads them through `NTKERN.VXD`, which carries a subset of the Windows NT
kernel API. win98rw has a layer of its own for them. It is built in the
same shape: `NTKERN.VXD`, `NTOSKRNL.EXE` and `HAL.DLL`.

USB is out of scope here. win98rw will have its own USB stack.

## Only when a driver needs it

A system without WDM drivers never loads the layer, so it costs no memory
and no boot time. On a 486 with 20 MB of RAM that matters.

1. While CONFIGMG scans the PCI bus, it reads each device's driver key
   (`HKLM\System\CurrentControlSet\Services\Class\<class>\<nnnn>`).
   When the key says `DevLoader=*NTKERN`, which is how Windows 98 marks a
   WDM driver, CONFIGMG hands the device to `kernel/ntk.c`.
2. At the end of the boot, and only if such a device exists, the kernel
   loads `NTKERN.VXD` through VXDLDR. It sends the VxD the
   `W98RW_NTK_START` message with the kernel's interface table
   (`kernel/ntkapi.h`) and the list of devices.
3. `NTKERN.VXD` is a loader of PE images for ring 0. It maps
   `NTOSKRNL.EXE` and `HAL.DLL`, then each device's driver (`NTMPDriver`
   in the driver key), with relocations and imports. Then it calls
   `W98NtkInit` in `NTOSKRNL.EXE`. A driver with an import that is
   missing goes again, with the modules that were loaded only for it.
4. `NTOSKRNL.EXE` calls the driver's `DriverEntry` and `AddDevice`, then
   sends `IRP_MN_START_DEVICE` with the device's resources.
   On failure of `DriverEntry`, the loader can release the driver and
   unused imports. An export driver must agree through `DllUnload`.
   A device still on the driver's list or a reference recognised by
   `ke_uses` keeps the image loaded. The latter checks interrupts, timers,
   DPCs, threads and [work items](#work-items-after-a-failed-driverentry).
   A driver whose `AddDevice` or start fails stays loaded and is not
   called to unload, as on Windows 98 SE, where a timer of such a driver
   goes on. After a failed start it gets `IRP_MN_STOP_DEVICE`, as there.

Files are read through DOS, and DOS can only be called while the system
starts, so every driver loads at boot.

A VxD can also bring in `NTKERN.VXD` alone, without `NTOSKRNL.EXE`: see
[Services for VxDs](#services-for-vxds). Files are looked up in
`SYSTEM32\DRIVERS`, then `SYSTEM`, then the Windows directory.

Measured sizes: `NTKERN.VXD` is 6 KB, `NTOSKRNL.EXE` 85 KB on disk
(112 KiB in memory) and `HAL.DLL` 6 KB.

## Where the code comes from

| Part | Where | Origin |
|---|---|---|
| The kernel's side: device list, IRQs, timer tick, vendor API 430h–438h | `kernel/ntk.c`, `kernel/ntkapi.h`, `kernel/configmg.c` | ours |
| `NTKERN.VXD`: the PE loader | `ntkern/vxd/` | ours, after Microsoft's published PE specification |
| `NTOSKRNL.EXE`: scheduler, DPCs, timers, events, threads, KPCR | `ntkern/ntoskrnl/ke.c` | ours |
| I/O manager: drivers, devices, symbolic links, interfaces, PnP and power IRPs, the PCI bus driver's PDO, DMA adapters, Win32 requests | `ntkern/ntoskrnl/io.c` | ours |
| IRPs, MDLs, device stacks, lookaside lists | `ntkern/ntoskrnl/wine/iomgr.c` | Wine, `dlls/ntoskrnl.exe/ntoskrnl.c`, LGPL-2.1-or-later ([THIRD_PARTY.md](../THIRD_PARTY.md)) |
| Objects and handles, registry (over the kernel's registry), pool and memory, Rtl, C runtime, SEH, `DbgPrint` | `ob.c`, `reg.c`, `mm.c`, `rtl.c` (the memory functions from `w32/lib/memfn.h`), `printf.c` | ours |
| HAL: ports, registers, stall, bus data, interrupt vectors, adapters | `ntkern/ntoskrnl/hal.c`; `HAL.DLL` only forwards to it (`ntkern/hal/hal.def`) | ours |
| `PCI.DLL`: what a chipset's AGP GART miniport imports (configuration space, its handle, pages, caching) | `ntkern/ntoskrnl/pci.c`; `PCI.DLL` only forwards to it (`ntkern/pci/pci.def`). NTKERN loads the miniport for the kernel ([cleanroom/gart.md](cleanroom/gart.md)) | ours, after the Windows 98 DDK's `pci.h` |
| `IoCreateFile` with relative opens (KS pins), security and loader-resource stubs | `io.c`, `se.c` | ours |
| `KS.SYS`, `PORTCLS.SYS`, `DRMK.SYS`: kernel streaming and the audio port class | built from `drivers/ksfilter/ks`, `drivers/wdm/audio/backpln/portcls` (without its `miniport_dmus.cpp` and `miniport_fmsynth.cpp`) and `drivers/wdm/audio/drm/drmk` of ReactOS at the commit in `scripts/reactos.env` (`scripts/reactos.sh` fetches them) | ReactOS, GPL-2.0 ([THIRD_PARTY.md](../THIRD_PARTY.md)) |
| PortCls's own MIDI miniports (`PcNewMiniport`): the MPU-401 UART and the FM synthesizer, whose engine is WINMM's `fm.c` | `ntkern/portcls/` | ours |
| `KSUSER.DLL` (`KsCreatePin` and the other creates), the device interfaces of `SETUPAPI.DLL` | `w32/ksuser/`, `w32/setupapi/` | ours |
| PortCls rendering ahead of the hardware, WavePci pins that complete what was played, MIDI pins that play, subdevices that stay | `ntkern/reactos/patches/*.patch`, applied by `scripts/reactos.sh` | ours, GPL-2.0 like the files they change |
| WINMM's `wdm` backend: waveOut, waveIn, the mixer through the topology filter, midiOut through a MIDI pin, and so DirectSound | `w32/winmm/wdm.c` | ours |

The headers are mingw-w64's DDK headers (`<ddk/wdm.h>` and others), and
the drivers link against mingw-w64's `libntoskrnl.a` and `libhal.a`.
`tools/mkntdef.py` builds the export table of `NTOSKRNL.EXE` from its
objects. There are about 600 exports. Functions whose names the headers
already use as macros carry a `W98` suffix in our sources, and the suffix
is cut from the exported name (`KeTickCountW98` is exported as
`KeTickCount`).

The ReactOS drivers are built with ReactOS's own headers from the same
commit, because PortCls is C++ and wants the full DDK. Some of those
headers are templates: `tools/xdkgen.py` expands them into
`build/reactos-src/gen/`. `ntkern/reactos/include/` replaces two pieces
that ReactOS generates or takes from a library: the `_SEH2_` macros
(`pseh/pseh2.h`: the guarded block runs and the handler never does, since
our `ProbeForRead` and `ProbeForWrite` do not raise) and `bugcodes.h`.
Four changes are made to ReactOS's PortCls (`ntkern/reactos/patches`).
`portcls-render-ahead.patch`: a WaveCyclic render pin copies its data into the cyclic buffer just behind
where the hardware is, so what it is given is heard a whole buffer later
(0.3 s with our AC'97 driver, more with drivers that take a bigger
buffer), and it copies at most one notification frame per interrupt. The
patch writes the data right ahead of the hardware, as much as the
queued writes hold, turns what the hardware just played into silence,
and makes `KSPROPERTY_AUDIO_POSITION`'s `PlayOffset` the bytes the
hardware played. A capture pin gives the queued reads everything recorded
since the last interrupt; with one frame at most, a driver that interrupts
less often than once a frame recorded slower than real time. `portcls-dmus-pin.patch`: the pin of a MIDI or
DirectMusic port answered no request. With the patch, a pin of an
`IMiniportMidi` miniport takes `KSPROPERTY_CONNECTION_STATE` and
`IOCTL_KS_WRITE_STREAM`, whose `KSMUSICFORMAT` events go to the
miniport's stream in order, after their time; a pin of an
`IMiniportDMus` miniport has the DirectMusic path described under
[DirectMusic pins](#directmusic-pins). `portcls-subdevice-ref.patch`:
`PcRegisterSubdevice` let go of the port it registered, so a port the
adapter released afterwards (as drivers do) was freed while its filter
could still be opened; the create item now keeps the reference.
`portcls-wavepci.patch`: completion, positions, recording and STOP of
[WavePci pins](#wavepci-pins).

PortCls's own MPU-401 and FM synthesizer miniports, which drivers ask for
with `PcNewMiniport`, are ours (`ntkern/portcls/midiports.cpp`):
ReactOS's MPU-401 miniport is Microsoft's sample code, so it is not built,
and its FM synthesizer is an empty stub. The FM synthesizer plays
through WINMM's own engine (`w32/winmm/fm.c`, built into `PORTCLS.SYS`)
and has a volume node. `tools/spec2def.py` turns their
`.spec` files into export tables and import libraries. The toolchain's
GCC is built with C++ for them (`scripts/toolchain.sh`), without
`libstdc++`.

The behaviour follows the Windows DDK documentation. Wine and ReactOS
code may be used as described in [CLEANROOM.md](CLEANROOM.md). No
Microsoft code is used, and nothing is disassembled.

## How it runs

- **Ring 0, one processor.** The drivers run in the kernel's ring 0 with
  the kernel's selectors. `FS` points at a KPCR of our own while NTOSKRNL
  code runs: `fs:[0]` holds the SEH chain, `fs:[24h]` the IRQL and
  `fs:[124h]` the current thread, so code from Microsoft's compiler finds
  what it expects. Each entry from the kernel loads `FS`. The driver
  loader loads it again after reading a file, because the call into DOS
  reloads it.
- **Threads are cooperative.** `PsCreateSystemThread` threads run when
  the others wait. The kernel's timer tick runs timers and DPCs, and so
  does every call in from the kernel.
- **IRQL.** An IRQL is a level only. The real masking is the PIC's. The
  translated interrupt is vector `50h + irq` at level `27 - irq`, as on
  Windows. The ISR runs at the device's IRQL with interrupts off, and its
  DPC runs before the kernel returns to the interrupted code.
- **PCI.** `NTOSKRNL.EXE` has a bus driver of its own, `\Driver\PCI`, for
  the device's PDO. It answers `QUERY_ID`, `QUERY_CAPABILITIES`,
  `QUERY_RESOURCES`, `QUERY_BUS_INFORMATION`, the target device relation,
  `BUS_INTERFACE_STANDARD` and `READ_CONFIG`/`WRITE_CONFIG`. On
  `START_DEVICE` it turns on I/O, memory and bus mastering in the
  command register, because the BIOS leaves bus mastering off.
- **DMA.** Only bus masters are supported. `IoGetDmaAdapter` returns an
  adapter whose common buffers are physically contiguous kernel memory,
  and whose map registers translate addresses one to one.
- **Registry.** The `\Registry\Machine` keys map onto the kernel's
  registry. A driver's `RegistryPath` is its driver key, as on Windows 98.
- **Logging.** `DbgPrint` writes to the kernel log. `DbgPrintEx` at
  the trace and info levels writes only with `W98RW_NTKTRACE=1` in the
  environment. The layer always logs an import it does not have and a
  stub that a driver calls, each by name.

## Services for VxDs

Windows 98's `NTKERN.VXD` also has a VxD service table (device 4Bh),
and plain VxDs link to it. Ten VxDs of the driver pack do: the Matrox
and PowerVR mini-VDDs call `_NtKernPhysicalDeviceObjectToDevNode`
([DRIVERPACK-SURVEY.md](DRIVERPACK-SURVEY.md)). Our `NTKERN.VXD` has the
table with all 15 services of the Windows 98 DDK's `ntkern.inc`
(`ntkern/vxd/ddb.asm`, `ntkern/vxd/ntkern.c`).

When it loads:

- A VxD links to a service through `INT 20h` and a dword with device
  4Bh in its code. The kernel looks for that pattern in the code of each
  VxD it loads: static ones (`kernel/vmm.c`) and VXDLDR's
  (`kernel/vxdldr.c`). On the first match it loads `NTKERN.VXD` and sends
  it `W98RW_NTK_SERVICES` with the kernel's table (`kernel/ntk.c`).
- This happens before the VxD's first control message, while files can
  still be read. A VxD loaded later, after the system has started, gets
  the "not implemented" stub for each NTKERN service.
- Only `NTKERN.VXD` is loaded for this: 6 KB. `NTOSKRNL.EXE` and
  `HAL.DLL` still load only for a WDM device or for an AGP chipset
  (GART) miniport, which also loads `PCI.DLL`
  ([cleanroom/gart.md](cleanroom/gart.md)). A system without such
  VxDs and without WDM drivers loads nothing.
- When a WDM device is there too, the same `NTKERN.VXD` starts
  `NTOSKRNL.EXE` at the end of the boot. From then on, the file and
  device services go to `NTOSKRNL.EXE` (its export
  `W98NtkVxdService`).

What each service does:

| Service | Without `NTOSKRNL.EXE` | With it |
|---|---|---|
| 0 `_NTKERN_Get_Version` | EAX = 0410h, CF clear | the same |
| 1 `_NtKernCreateFile` (11 args, stdcall) | `STATUS_OBJECT_NAME_NOT_FOUND` | `ZwCreateFile`: opens a device by its NT name, as `IoCreateFile` |
| 2 `_NtKernClose` | `STATUS_INVALID_HANDLE` | `IRP_MJ_CLEANUP` and `IRP_MJ_CLOSE` to the driver, then `ZwClose` |
| 3, 4 `_NtKernReadFile`, `_NtKernWriteFile` (9) | `STATUS_INVALID_HANDLE` | `ZwReadFile`, `ZwWriteFile` |
| 5 `_NtKernDeviceIoControl` (10) | `STATUS_INVALID_HANDLE` | `ZwDeviceIoControlFile` |
| 14 `_NtKernInternalDeviceIoControl` (10) | `STATUS_INVALID_HANDLE` | the same with `IRP_MJ_INTERNAL_DEVICE_CONTROL` |
| 12 `_NtKernCancelIoFile` (2) | `STATUS_INVALID_HANDLE` | `STATUS_SUCCESS`: nothing is ever pending |
| 7 `_NtKernLoadDriver` (1) | `STATUS_NOT_SUPPORTED` | `ZwLoadDriver`: the service key's `ImagePath`, else `NAME.SYS`; only while the system starts |
| 8 `_NtKernQueueWorkItem` (2) | the routine runs at once, in the caller | `ExQueueWorkItem`: the worker thread runs it |
| 9 `_NtKernPhysicalDeviceObjectToDevNode` (C) | 0 | the CONFIGMG device node of one of our PDOs, 0 for any other pointer |
| 10 `_NtKernSetPhysicalCacheTypeRange` (4) | uncached, write back or write combining through the variable MTRRs, [as Windows 98 SE](cleanroom/vxd-services.md#caching-of-a-physical-range); `STATUS_NOT_SUPPORTED` without MTRRs | the same |
| 6 `_NtKernGetWorkerThread`, 13 `_NtKernGetVPICDHandleFromInterruptObj` (C) | 0: there are no VMM threads or VPICD handles behind them | the same |
| 11 `_NtKernWin9XLoadDriver` (C) | 0, not loaded: its arguments are not in our sources | the same |

The file services work synchronously. A request is over when the
service returns, so an event handle in the arguments is set and an APC
routine is never called. Each service logs its name once, the first
time a VxD calls it.

The specification is [cleanroom/vxd-services.md](cleanroom/vxd-services.md),
section 16.

## Win32 programs

`CreateFile("\\.\NAME")` in KERNEL32 opens the device behind the
symbolic link `\DosDevices\NAME`, through the kernel's vendor API:

| Function | What it does |
|---|---|
| 430h | open: `IRP_MJ_CREATE` |
| 431h | close: `IRP_MJ_CLEANUP` and `IRP_MJ_CLOSE` |
| 432h | `DeviceIoControl`: buffered, direct (`METHOD_IN_DIRECT` / `METHOD_OUT_DIRECT`) and neither I/O |
| 433h, 434h | `ReadFile`, `WriteFile`, with the device's own I/O method |
| 435h | open relative to an open file: `IRP_MJ_CREATE` with `RelatedFileObject` and a name, the way KS creates pins, allocators, clocks and nodes |
| 436h | `DeviceIoControl` with an `OVERLAPPED`: started, returns `ERROR_IO_PENDING` |
| 437h | the result of a request 436h started, or still pending |
| 438h | the name of the Nth device interface of a class, for SETUPAPI |

`ReadFile`, `WriteFile` and `DeviceIoControl` without an `OVERLAPPED`
are synchronous, and so are the codes other than the two below with one.

`IOCTL_KS_WRITE_STREAM` and `IOCTL_KS_READ_STREAM` with an `OVERLAPPED`
run asynchronously. The kernel copies the `KSSTREAM_HEADER`s and their
data into pool memory and sends a kernel-mode IRP. The `OVERLAPPED`'s
event is reset before the request starts and set when the IRP completes
(KERNEL32 passes it as a ring-0 handle, `OpenVxDHandle`, and NTOSKRNL
sets it through the kernel's VWIN32 from a completion routine), as on
Windows 98, so a program may wait for the event alone. The program's
`GetOverlappedResult` asks with 437h (waiting, it sleeps 1 ms between
asks); on completion the headers are copied back, and for a read the
data too. `CancelIo` and closing the handle drop the requests still
pending. NTSTATUS values become Win32 error codes.

`SetupDiGetClassDevs` with `DIGCF_DEVICEINTERFACE`,
`SetupDiEnumDeviceInterfaces` and `SetupDiGetDeviceInterfaceDetailA` list
the interfaces drivers registered with `IoRegisterDeviceInterface`, as
`\\?\...` paths that `CreateFile` opens. `KSUSER.DLL` creates pins and
the other KS objects on such a handle.

## Tests

`wdm.img` (`make images`, `scripts/mkimages.sh`) holds:

- `TESTWDM.SYS` (`tests/wdm/testwdm.c`), a WDM driver for QEMU's `edu`
  PCI device. DRVINST installs it from `tests/wdm/TESTWDM.INF`, the way
  Windows 98 installs a WDM driver.
- `WDMTEST.EXE` (`tests/wdmtest.c`).
- `NTKTEST.VXD` (`tests/ntktest.asm`, `tests/ntktest.c`), loaded as a
  static VxD (`W98RW /T NTKTEST.VXD`).

The driver checks for itself:

- the KPCR, and a value from its registry key;
- resources, registers and the device's factorial;
- the device's interrupt with its DPC;
- bus-master DMA both ways through a common buffer;
- a timer, a system thread and a work item;
- `ZwLoadDriver` of `TWFAIL.SYS` (`tests/wdm/twfail.c`), which imports a
  function that `TWDEP.SYS` does not have, twice: neither stays loaded;
- `ZwLoadDriver` of `TWNO.SYS` (`tests/wdm/twno.c`), whose `DriverEntry`
  fails: each load finds fresh data, also in `TWDEP.SYS`. When it leaves
  a timer running, it stays until a failure after the timer is over. The
  same goes for [a work item](#work-items-after-a-failed-driverentry).

`WDMTEST.EXE` then sends it buffered, direct and neither requests, reads
and writes, and checks create and close.

`NTKTEST.VXD` (`tests/ntktest.asm`, `tests/ntktest.c`) is a static VxD
on the same image that calls NTKERN's VxD services. Its links make the
kernel load `NTKERN.VXD` before the VxD's `Device_Init`. There, before
`NTOSKRNL.EXE` runs, it checks the answers without the WDM layer. Then
`WDMTEST.EXE` asks it, through `DeviceIoControl`, to run the services
against `TESTWDM.SYS`:

- open, device control, write and read;
- the PDO by an internal device control, and its device node;
- cancel, a work item, and close.

`WDMTEST.EXE` fails if any of these checks fails.

`scripts/test-qemu.sh` runs it in the `video` group, on the 486 with
20 MiB and on the Pentium III with 64 MiB. The `edu` device needs MSI,
so the 486 gets an APIC. The test does not use the APIC: the interrupt
comes through the PIC.

### Work items after a failed DriverEntry

A driver whose `DriverEntry` fails stays loaded, with its imports, while
one of its work items waits or runs. The next failed load after the
routine has returned unloads it.

- `IoQueueWorkItem` queues NTOSKRNL's `run_work_item`, so each queued item
  also carries the address of the driver's routine. `ke_uses`
  ([ke.c](../ntkern/ntoskrnl/ke.c)) compares that address with the image.
- The device given to `IoAllocateWorkItem` stays until the routine
  returns, also after `IoDeleteDevice`. A device keeps its driver object
  ([io.c](../ntkern/ntoskrnl/io.c)).
- The routine may free its own item with `IoFreeWorkItem`.

`TESTWDM.SYS` loads `TWNO.SYS` under four service names: `TWIOQ` and
`TWIOR` use `IoQueueWorkItem` on a device that `DriverEntry` deletes,
`TWEXQ` and `TWEXR` use `ExQueueWorkItem`. With Q another item holds the
worker, so the routine has not started when `DriverEntry` fails. With R it
is running and waits. Each case loads four times:

| Load | Expected status | Meaning |
|---|---|---|
| first | `c000000e` | fresh data; the item is left behind |
| second, before the routine returns | `80000011` | the same image is still there |
| third, after it returned | `c000003e` | the same image, which now goes with `TWDEP.SYS` |
| `TWNO` | `c000000e` | fresh data again |

NTOSKRNL before #773 panics in `TWIOQ` with a page fault (486,
QEMU).

### Sound

`wdmsnd.img` holds the same layer with `KS.SYS`, `PORTCLS.SYS`,
`DRMK.SYS` and `AC97WDM.SYS` (`tests/wdm/ac97wdm.cpp`, ours): a WaveCyclic
miniport for the Intel ICH AC'97 controller, installed by DRVINST from
`tests/wdm/AC97WDM.INF`. It plays 48 kHz 16-bit stereo through a ring of
32 buffer descriptors, interrupting at the end of each. A topology
miniport describes the codec's mixer: wave, CD and line in through
volume and mute nodes into a sum, then the master volume and mute; the
microphone through the record gain. Physical connections tie it to the
wave filter. A MIDI port with PortCls's FM synthesizer miniport plays
QEMU's AdLib at 388h, as the WDM drivers of ISA-era chips do.

`KSTEST.EXE` (`tests/kstest.c`) plays the way a program does without
WINMM:

- finds the render filters through SETUPAPI (the wave filter, the FM
  synthesizer and the DirectMusic loop) and opens the wave filter;
- counts its pins with `KSPROPERTY_PIN_CTYPES`;
- creates pin 0 with `KsCreatePin` and runs it;
- writes 1.5 s of 1000 Hz and 1 s of 500 Hz in 100 ms frames, four
  queued with overlapped `IOCTL_KS_WRITE_STREAM`, and checks how long
  they took.

Then `SNDTEST` and `DSTEST` run on the same driver through WINMM's
`wdm` backend (below).

`scripts/test-qemu.sh` runs it in the `sound` group on the 486 with
20 MiB and the Pentium III with 64 MiB, and `scripts/wavcheck.py` looks
for all the tones in QEMU's recordings of the codec and of the AdLib.
The log must show the topology's nodes as WINMM found them, `SNDTEST`'s
wave volume reaching the codec's register through them, and the FM
synthesizer's MIDI pin. `wdmrec.img` runs
`RECTEST /R` through the driver's capture pin (waveIn, DirectSound
capture, both directions at once) with a tone on QEMU's ALSA input, as
`rec.img` does for WINMM's own AC'97 driver.

The driver's fourth subdevice, "DMusLoop" (`tests/wdm/dmloop.cpp`), is a
DirectMusic port with an `IMiniportDMus` miniport that needs no
hardware: whatever the port hands it on its render pin (pin 0) comes back
on its capture pin (pin 3), stamped with the master clock's time then,
and every event and state change goes to the debug port E9h with its
time. `DMKSTEST.EXE` (`tests/dmkstest.c`) opens both pins in DirectMusic's
format and checks:

- an event for time 0 comes back at once, which also places the master
  clock against `QueryPerformanceCounter` (the same, to 0.1 ms);
- events 200, 250 and 300 ms ahead in one write come back at their times
  (within 30 ms; about 1 ms late in QEMU), with their channel groups,
  bytes and `DMUS_EVENT_STRUCTURED`;
- of two writes, the one due first comes back first;
- a 12-byte system exclusive whole, and a 5000-byte one in pieces that
  join up (the port cuts what is longer than a page);
- an event still waiting when the render pin stops does not come back,
  and the pin works after it runs again;
- reads still waiting when the capture pin closes end.

`DMKSTEST /D` instead tries four ways of handing back what was captured
and reports which reads ended (for Windows 98 SE, below).

The fifth subdevice, "PciLoop" (`tests/wdm/pciloop.cpp`), is a render
filter with an `IMiniportWavePci` miniport that needs no hardware either:
it takes mappings from the port, "plays" them by the clock and releases
each when its last byte is due. The driver takes it out of the render and
capture classes, so WINMM does not see it. `KSPOS /T /L` (`tests/kspos.c`)
plays through it and checks what is described under
[WavePci pins](#wavepci-pins). The miniport logs the mappings revoked at
each STOP and any break in the ramp KSPOS sends. Without `/L`, KSPOS uses
the first render filter, and without `/T` it only reports to `KSPOS.LOG`
(also on Windows 98 SE). `/T` is for WavePci drivers: a WaveCyclic pin
completes a write once it is copied into the cyclic buffer.

AC97WDM tells PortCls a notification frame of one period. QEMU finishes
several buffer descriptors between two interrupts when its audio timer
runs slowly (the recording run's is 40 ms), so RECTEST also checks that a
capture pin takes more than one frame at an interrupt.

## WINMM on a WDM sound driver

`w32/winmm/wdm.c` is a sound card for the rest of WINMM, like the chips'
own drivers (`ac97.c`, `sb.c`, ...), and it comes first: when the kernel
has a `KSCATEGORY_RENDER` device interface whose filter has a streaming
sink pin for PCM, the chip is the WDM driver's and WINMM plays through
it. `W98RW_SOUND=wdm` asks for it by name, another name skips it.

- **The pin.** The filter's pins are read with `KSPROPERTY_PIN_CTYPES`,
  `_DATAFLOW`, `_COMMUNICATION` and `_DATARANGES`. WINMM takes 16-bit
  PCM with the channels and rates of the ranges and converts the rest.
  A range can include a rate the pin rejects. On `WAVERR_BADFORMAT`
  from a WDM playback open, `waveOutOpen` tries higher standard rates
  in ascending order within the advertised ranges. It converts to the
  first format that opens. Direct opens do not retry and format queries
  do not open the pin.
  The pin is created when a program opens the device and closed with
  it. A `KSCATEGORY_CAPTURE` filter with such a source pin is the wave
  input; without one there is none.
- **Playing.** WINMM writes a ring as for a chip; the backend sends it to
  the pin in pieces of 20 ms with overlapped `IOCTL_KS_WRITE_STREAM`,
  never more than three pieces ahead of where the hardware is
  (`KSAUDIO_POSITION`), so the latency is about 60 ms. KERNEL32 hands
  the data to the kernel when a piece is sent, so the ring can be written
  again behind it. `waveOutGetPosition`, `WOM_DONE` and DirectSound's
  play cursor follow what the hardware played, not what was sent
  (`card_heard`), as on Windows 98 SE ([F02](testing/sound.md#hd-audio-hdasys-on-qemu)).
  WaveCyclic can keep playing silence after it runs out of writes.
  WINMM subtracts that silence from the hardware position so the
  number of queued bytes cannot wrap on underrun and block new writes.
  Closing waits until the hardware played what was sent.
- **Recording** queues four reads of 20 ms into the recording ring; the
  ring holds data up to the end of the last read that finished.
- **The mixer** is the driver's topology filter, the one of the same
  device (`KSCATEGORY_TOPOLOGY`). The wave line starts at the pin the
  wave filter's analog output is physically connected to
  (`KSPROPERTY_PIN_PHYSICALCONNECTION`), the MIDI, CD and line-in lines
  at the input pins of those categories. The path from each to the
  speakers (`KSPROPERTY_TOPOLOGY_CONNECTIONS`) gives the line its volume
  and mute nodes before the first sum, and the master its nodes after
  the last one. A level is a place in the node's range of decibels
  (`KSPROPERTY_AUDIO_VOLUMELEVEL`'s basic support), linear in decibels
  like the chips' own registers; WINMM starts from what the nodes are
  set to. What has no node, the master and wave volumes and mutes, scales
  the samples as they are sent.
- **MIDI.** A render filter with a sink pin for
  `KSDATAFORMAT_TYPE_MUSIC` / `_SUBTYPE_MIDI` is the one MIDI device
  (the chips' own FM and MPU-401 drivers stay off: the chips are the
  driver's). The range's technology gives the device's (FM synthesizer,
  port, ...). Each message is written at once as one `KSMUSICFORMAT`
  event; WINMM keeps the time, for streams and the MCI sequencer as for
  its own synthesizer. `midiOutSetVolume` sets the filter's volume node.
- **The handles** belong to the process that opened the device. When
  W32RUN's first program ends, KERNEL32 closes the WDM handles left open,
  so the next program finds the pins free.

DirectSound plays through WINMM's ring, so it works on the driver too.

### WavePci pins

Drivers of chips that read the client's buffers themselves (scatter/gather,
like `VINYL97.SYS`) use the WavePci port. It follows the public
documentation of `IMiniportWavePciStream`, `IPortWavePciStream` and
`KSAUDIO_POSITION`:

- **Completion.** `GetMapping` hands out a write page by page under the
  miniport's tags. The write completes when the miniport has released the
  last of its mappings, not earlier.
- **Position.** `PlayOffset` is the miniport's `GetPosition`.
  `WriteOffset` grows with each mapping handed out (render) or released
  (capture). Both are modulo the buffer for a looped pin and 0 after STOP.
  ReactOS added a write to `PlayOffset` when it was sent, before RUN, and
  never set `WriteOffset`.
- **STOP and closing** first take the mappings back with `RevokeMappings`,
  then end every write still queued with `STATUS_CANCELLED` (Win32 error
  995). ReactOS left the ones the miniport held pending.
- **Capture.** Each released mapping adds to its header's `DataUsed`.
  ReactOS left it at 0, so WINMM recorded silence.
- **The DMA channel** that `NewStream` returns stays the miniport's. Its
  documentation says that the port never releases it.

Windows 98 SE gives the same completions, positions and samples with the
same driver ([comparison](testing/sound.md#wavepci-playback-vinyl-ac97-on-qemu)).

### DirectMusic pins

A pin of a port whose miniport is an `IMiniportDMus` (written from the
Windows DDK documentation of `IMiniportDMus`, `IMXF`, `IAllocatorMXF`,
`IMasterClock` and `DMUS_KERNEL_EVENT`; ReactOS's PortCls had only its
skeleton):

- **Format.** `KSDATAFORMAT_SUBTYPE_DIRECTMUSIC` both ways: the stream
  header's presentation time is the base, then `DMUS_EVENTHEADER`s
  (`cbEvent`, `dwChannelGroup`, `rtDelta`, `dwFlags`) with their bytes,
  each padded to 8 bytes.
- **Render.** Each event becomes a `DMUS_KERNEL_EVENT` from the pin's
  allocator, its `ullPresTime100ns` the base plus `rtDelta`; an event of
  more than a page goes as pieces marked incomplete. The pin keeps them
  in time order and hands them to the miniport's stream
  `SchedulePreFetch` ahead of their time (what the miniport chose in
  `NewStream`) from a timer, only while it runs. The write completes
  once its events are queued. Stopping the pin drops what waits.
- **Capture.** The miniport's capture stream gets a sink of the pin's
  (`ConnectOutput`). What it sends there waits, in order, for
  `IOCTL_KS_READ_STREAM`s; a waiting read takes what fits and completes,
  its presentation time the first event's. An event bigger than a read
  goes into several. Reads still waiting end when the pin closes.
- **Allocator and clock.** The pin gives the miniport an allocator
  (events, and page buffers for longer ones; `PutMessage` frees a whole
  chain with its buffers and packages) and a master clock: the
  performance counter in 100 ns, the same base as `QueryPerformanceCounter`.
  ReactOS passed the pin itself as both, which is neither interface, so
  the first `GetTime` called into the pin's IRP methods.
- **State.** A change goes to the miniport one state at a time (PAUSE to
  STOP as PAUSE, ACQUIRE, STOP), as Windows 98 SE's port does it.

Windows 98 SE, with its own KS and PortCls, runs `AC97WDM.SYS` and
DMKSTEST as well (QEMU, [the F04 recipe](testing/sound.md#directmusic-pins-of-a-wdm-driver-f04)).
What it showed: the port asks a service group of the miniport in `Init`
and `NewStream` (without one the pin is not created, `ERROR_GEN_FAILURE`);
render events reach the miniport at their presentation time, 1 to 4 ms
late in QEMU, on the same clock as `QueryPerformanceCounter`; state
changes come one state at a time. SE's capture sink takes the events the
miniport sends it (`STATUS_SUCCESS`), but none of DMKSTEST's reads ever
completes there: neither a whole event, nor one per byte or one
incomplete event, with `Notify` of the miniport's service group or of
none, nor 300 events. At STOP the reads but the first end aborted; the
first stays until the program ends. What SE's port waits for is not
known yet (a master clock set on the pins, as DirectMusic may do, is the
next thing to try: `KsCreateClock` on the "Microsoft Proxy Clock" with no
name fails with error 2).

### Drivers from the driver pack

`system.img` carries the WDM layer (`NTKERN.VXD`, `NTOSKRNL.EXE`,
`HAL.DLL`, `KSUSER.DLL` in `C:\WINDOWS\SYSTEM`, `KS.SYS`, `PORTCLS.SYS`,
`DRMK.SYS` in `C:\WINDOWS\SYSTEM32\DRIVERS`). It is loaded only when a
device has a WDM driver. DRVINST gives a driver whose INF names an
`NTMPDriver` but leaves `DevLoader` to Windows 98's own INFs (`ks.inf`,
`wdmaudio.inf` through `AlsoInstall` or `Needs`) `DevLoader=*ntkern`.
CONFIGMG matches an installed driver to its chip by vendor and device id
when the installed device is at another place on the bus.

Checked by hand on QEMU (not in CI, the pack is not downloaded there):

| Driver | Device | Result |
|---|---|---|
| `[SND]_andrew-hoffman_hdaudio` (`HDA.SYS`, MIT licence, WaveCyclic) | `-device intel-hda -device hda-duplex`, `-cpu coreduo` | Loads and plays through WINMM and DirectSound. Positions and `WOM_DONE` follow the hardware as on SE ([F02](testing/sound.md#hd-audio-hdasys-on-qemu)). SNDTEST passes with rate conversion. DSTEST passes too ([clock and capture](testing/sound.md#hd-audio-clock-and-capture-speed)). The driver does not record: its capture pin delivers silence, on SE as well. The driver uses `MFENCE` and needs SSE2. |
| `[SND]_via_vinyl_ac97` (`VINYL97.SYS`, `VinylCmp.inf`) | `-device AC97`: the INF also names Intel's `8086:2415`, and DRVINST `/F` ranks it over `VALCX95.INF` (newer date) | installs, loads and plays through WINMM and DirectSound ([installed on a disk copy](DRIVERPACK.md#installing-on-a-disk-copy), 18 December 2026). Completions, positions and recorded samples as on SE. SNDTEST, DSTEST and RECTEST pass on a QEMU whose AC'97 Run bit is fixed. On stock QEMU sound is lost, on SE as well ([details](testing/sound.md#wavepci-playback-vinyl-ac97-on-qemu)) |

## Next

1. **Real drivers.** The WDM drivers of the test laptops' sound chips
   (HD Audio on the VAIOs and the LOOX, the U100's AD1981B). Each missing
   kernel function is logged by name, which shows what to add next.
2. **DirectMusic's kernel ports.** The DirectMusic pins work
   ([above](#directmusic-pins)), but our DMUSIC.DLL does not list a WDM
   driver's DirectMusic pins as ports yet, and PortCls's own MPU-401
   miniport (`CLSID_MiniportDriverDMusUART`) is still an `IMiniportMidi`
   without input. MIDI input of a WDM driver is not there either. The
   MPU-401 miniport is not checked on QEMU, which has no MPU-401.
