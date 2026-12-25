# DeviceIoControl to VxDs: specification

How a Win32 program reaches a VxD through `CreateFile` and
`DeviceIoControl`, the interface that VWIN32 provides on Windows 95/98.
Written for `kernel/dioc.c`, the VxD part of `w32/kernel32/device.c`, the
image loader in `kernel/vxdldr.c` and the tests `tests/dioctest.asm`
and `tests/dioctest.c`.

Sources, all public: the Windows 95 DDK's "Using Device I/O Control"
pages of the Win32 SDK (opening and loading the VxD, the
`W32_DEVICEIOCONTROL` message, the `DIOCParams` structure, asynchronous
operations), the `CreateFile` and `DeviceIoControl` reference pages,
and the DDK's `vmm.inc` for the message number and the `DIOC_*` codes
(values only). No Microsoft code is read. "Our choice" marks behaviour
the sources do not prescribe.

## 1. Why

Programs of the Windows 98 era talk to their own drivers this way:
benchmarks and system information tools load a small VxD that reads the
PCI bus or the CPU's registers (PCMark2002 opens `\\.\<its folder>\PciBus.vxd`
and gives up on its hardware tests when it cannot), hardware utilities
and copy protection do the same.

## 2. Names

`CreateFile` with a name `\\.\X`:

- If X has an extension, a directory or a drive (`.`, `\` or `:`), it
  names a file holding a dynamic VxD. A name with a directory or drive is
  used as given; a bare file name is looked for in the current directory,
  then the Windows SYSTEM directory, then the Windows directory (our
  choice of order). The VxD is loaded (or counted once more if a VxD of
  the same module name is loaded), gets `Sys_Dynamic_Device_Init` on its
  first load, and is then opened. When SYSTEM.INI (or `W98RW`) loaded a
  VxD of that module name at boot, that device is opened and the file is
  not loaded again. ATI's Radeon package opens its mini-VDD
  `\\.\ATI2VXAG.VXD` from `ATI2CQAG.DLL` while the same VxD runs from
  `SYSTEM.INI`; a second copy refused `Sys_Dynamic_Device_Init` and
  EnableDevice failed. DIOCTEST checks it with the boot-time TESTVXD.
  The module name may differ: when loading ends with a device id that is taken and the DDB there has the same name, that device is
  opened. VeriteGL opens `V1000.VXD` by its path while it runs as the mini-VDD, and SE opens it.
- Otherwise X is a device name: the loaded VxD (static, dynamic, or
  built into the kernel) whose DDB name is X, compared without case and
  blank-padded to 8 characters. If none is loaded, the value X under
  `HKLM\System\CurrentControlSet\Control\SessionManager\KnownVxDs`
  names the file to load as above.
- If no VxD answers to the name, the name goes on to the WDM layer
  ([../WDM.md](../WDM.md)), and fails with `ERROR_FILE_NOT_FOUND` if
  nothing has it there either.

`\\?\` names are WDM device interfaces and never reach a VxD.

`FILE_FLAG_DELETE_ON_CLOSE` on such a handle: the VxD is unloaded when
the handle is closed, unless other loads still hold it
(`Sys_Dynamic_Device_Exit` with the last one). Without the flag, a VxD
that `CreateFile` loaded stays loaded. A VxD that exports services is
never unloaded this way (as with VXDLDR's own unload).

## 3. The message

`W32_DEVICEIOCONTROL` is control message 23h. On entry EBX is the VxD's
DDB, ECX the code, EDX the Win32 handle (0 at `DIOC_OPEN`) and ESI points
to a `DIOCParams` block of twelve dwords. The DDK's samples hand these
registers to a C routine (`Control_Dispatch W32_DEVICEIOCONTROL, ...,
sCall, <ecx, ebx, edx, esi>`), and a VxD of ours logged the same on
Windows 98 SE. SE's `SMARTVSD.VXD` tells the requests apart by ECX: with
0 there it takes every call for the open and answers success with no
data. DIOCTEST code 12 checks the three registers.

| Offset | Field | Our value |
|---|---|---|
| 00h | `Internal1` | 0 |
| 04h | `VMHandle` | the VM handle |
| 08h | `Internal2` | the VxD's DDB (our choice) |
| 0Ch | `dwIoControlCode` | the code |
| 10h | `lpvInBuffer` | the program's input buffer (a linear address) |
| 14h | `cbInBuffer` | its size |
| 18h | `lpvOutBuffer` | the program's output buffer |
| 1Ch | `cbOutBuffer` | its size |
| 20h | `lpcbBytesReturned` | a dword the VxD sets to the bytes it returned; it holds the program's own value before, and a call that leaves it alone leaves the program's (SE passes the program's pointer) |
| 24h | `lpoOverlapped` | 0 (see section 4) |
| 28h | `hDevice` | the Win32 handle of the call (0 for the open) |
| 2Ch | `tagProcess` | a value per process (our choice: KERNEL32's index of it) |

The VxD returns in EAX: 0 for success, -1 for an operation still in
progress (only allowed when `lpoOverlapped` is not 0), anything else is
a Win32 error code that `DeviceIoControl` returns through
`GetLastError`. The carry flag is not looked at, except that a VxD that
sets it and leaves EAX at 23h has not handled the message.

Codes the system sends itself:

- `DIOC_OPEN` (= `DIOC_GETVERSION`, 0) at each `CreateFile`: the VxD
  must return EAX = 0 to accept. Anything else (a VxD without the
  message leaves 23h in EAX) fails `CreateFile` with
  `ERROR_NOT_SUPPORTED`, and undoes a load that `CreateFile` made.
- `DIOC_CLOSEHANDLE` (-1) at `CloseHandle`, and when the program ends
  with the handle open. Then the unload of section 2, if asked for.

## 4. Calls

`DeviceIoControl` passes the program's buffers as they are: Win32
programs share the linear address space with the kernel's VxDs, and the
call runs in the program's context. KERNEL32 touches every page of both
buffers first, so they are present while the VxD reads and writes them.
The kernel checks that they lie below the kernel and are mapped, or that
ring 3 could use every page itself.

Windows 98 SE passes the pointers to the VxD without a check. ATI's
`ATI2CQAG.DLL` (Radeon 7000 EXTRA package) relies on that: once its
mini-VDD `ATI2VXAG.VXD` has given ring 3 a flat DPL 3 selector, which
opens VxD memory to ring 3 ([vxd-services.md](vxd-services.md)), the DLL
passes buffers inside the VxD's own allocations at C0000000h and above.
Measured on QEMU RV100 with a real video BIOS: codes FC7h (32-byte output
in a VxD page), FB3h (input in a VxD page) and FBBh (64-byte output in a
VxD page) before the driver sets up its PCI GART. Refusing them made the
driver give up the GART, put the command processor's ring in video
memory and fail EnableDevice. Our choice: such a buffer is accepted when
every page is user accessible; the rest of the kernel stays refused.
DIOCTEST checks it with DIOCTEST.VXD code 10 (a VxD page and a flat
selector) and a reversed copy between two halves of that page.

Our choice: the VxD is always called synchronously, with
`lpoOverlapped` = 0, also when the program passed an `OVERLAPPED`. The
sources make a VxD complete the request before it returns in that case,
and it saves the VWIN32 completion service. With an `OVERLAPPED`,
KERNEL32 then fills in its `Internal` (the error code) and
`InternalHigh` (the bytes returned) fields and sets its event, so that
`GetOverlappedResult` finds the request done.

`ReadFile` and `WriteFile` on a VxD handle fail with
`ERROR_INVALID_FUNCTION`; `DuplicateHandle` refuses it (as for WDM
devices).

## 5. Vendor API (our design)

KERNEL32 reads a VxD's file itself (the kernel's loader can read files
only while the system boots) and gives the image to the kernel, which
loads it with VXDLDR's loader. Functions 440h to 443h of the vendor API;
EAX = 0 or a Win32 error code:

| EAX | In | Out |
|---|---|---|
| 440h | ESI = device name, EDX = process index << 1 | EBX = handle |
| 441h | ESI = file image, ECX = its size, EDI = file name, EDX = delete-on-close (bit 0) + process index << 1 | EBX = handle |
| 442h | EBX = handle | |
| 443h | EBX = handle, ECX = code, ESI = 7 dwords: in, in size, out, out size, `OVERLAPPED` (unused), Win32 handle, the count before the call | ECX = bytes returned |

The kernel keeps 32 open VxD handles at a time (our choice).
