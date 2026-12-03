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
   `W98NtkInit` in `NTOSKRNL.EXE`.
4. `NTOSKRNL.EXE` calls the driver's `DriverEntry` and `AddDevice`, then
   sends `IRP_MN_START_DEVICE` with the device's resources.

Files are read through DOS, and DOS can only be called while the system
starts, so every driver loads at boot. Files are looked up in
`SYSTEM32\DRIVERS`, then `SYSTEM`, then the Windows directory.

Measured sizes: `NTKERN.VXD` is 4 KB, `NTOSKRNL.EXE` 82 KB on disk
(112 KiB in memory) and `HAL.DLL` 6 KB.

## Where the code comes from

| Part | Where | Origin |
|---|---|---|
| The kernel's side: device list, IRQs, timer tick, vendor API 430h–434h | `kernel/ntk.c`, `kernel/ntkapi.h`, `kernel/configmg.c` | ours |
| `NTKERN.VXD`: the PE loader | `ntkern/vxd/` | ours, after Microsoft's published PE specification |
| `NTOSKRNL.EXE`: scheduler, DPCs, timers, events, threads, KPCR | `ntkern/ntoskrnl/ke.c` | ours |
| I/O manager: drivers, devices, symbolic links, interfaces, PnP and power IRPs, the PCI bus driver's PDO, DMA adapters, Win32 requests | `ntkern/ntoskrnl/io.c` | ours |
| IRPs, MDLs, device stacks, lookaside lists | `ntkern/ntoskrnl/wine/iomgr.c` | Wine, `dlls/ntoskrnl.exe/ntoskrnl.c`, LGPL-2.1-or-later ([THIRD_PARTY.md](../THIRD_PARTY.md)) |
| Objects and handles, registry (over the kernel's registry), pool and memory, Rtl, C runtime, SEH, `DbgPrint` | `ob.c`, `reg.c`, `mm.c`, `rtl.c`, `printf.c` | ours |
| HAL: ports, registers, stall, bus data, interrupt vectors, adapters | `ntkern/ntoskrnl/hal.c`; `HAL.DLL` only forwards to it (`ntkern/hal/hal.def`) | ours |

The headers are mingw-w64's DDK headers (`<ddk/wdm.h>` and others), and
the drivers link against mingw-w64's `libntoskrnl.a` and `libhal.a`.
`tools/mkntdef.py` builds the export table of `NTOSKRNL.EXE` from its
objects. There are about 570 exports. Functions whose names the headers
already use as macros carry a `W98` suffix in our sources, and the suffix
is cut from the exported name (`KeTickCountW98` is exported as
`KeTickCount`).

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

## Win32 programs

`CreateFile("\\.\NAME")` in KERNEL32 opens the device behind the
symbolic link `\DosDevices\NAME`, through the kernel's vendor API:

| Function | What it does |
|---|---|
| 430h | open: `IRP_MJ_CREATE` |
| 431h | close: `IRP_MJ_CLEANUP` and `IRP_MJ_CLOSE` |
| 432h | `DeviceIoControl`: buffered, direct (`METHOD_IN_DIRECT` / `METHOD_OUT_DIRECT`) and neither I/O |
| 433h, 434h | `ReadFile`, `WriteFile`, with the device's own I/O method |

The request is synchronous. A program's `OVERLAPPED` is completed before
the call returns. NTSTATUS values become Win32 error codes.

## Tests

`wdm.img` (`make images`, `scripts/mkimages.sh`) holds:

- `TESTWDM.SYS` (`tests/wdm/testwdm.c`), a WDM driver for QEMU's `edu`
  PCI device. DRVINST installs it from `tests/wdm/TESTWDM.INF`, the way
  Windows 98 installs a WDM driver.
- `WDMTEST.EXE` (`tests/wdmtest.c`).

The driver checks for itself:

- the KPCR, and a value from its registry key;
- resources, registers and the device's factorial;
- the device's interrupt with its DPC;
- bus-master DMA both ways through a common buffer;
- a timer, a system thread and a work item.

`WDMTEST.EXE` then sends it buffered, direct and neither requests, reads
and writes, and checks create and close.

`scripts/test-qemu.sh` runs it in the `video` group, on the 486 with
20 MiB and on the Pentium III with 64 MiB. The `edu` device needs MSI,
so the 486 gets an APIC. The test does not use the APIC: the interrupt
comes through the PIC.

## Next

1. **Sound.** `PORTCLS.SYS` and `KS.SYS` on this layer (ReactOS's, which
   is allowed reading and code for us). A `wdm` backend for WINMM and
   DirectSound that plays through kernel streaming. AC'97 through a WDM
   miniport.
2. **Real drivers.** The WDM drivers of the test laptops' sound chips.
   Each missing kernel function is logged by name, which shows what to
   add next.
