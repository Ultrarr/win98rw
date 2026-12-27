# The I/O supervisor (IOS): specification

How the kernel provides the I/O supervisor, the VxD (device ID 10h) that
loads Windows 98's layered block device drivers and passes their I/O
requests along, on top of the kernel's own disks
([disk.md](disk.md)). Written for `kernel/ios.c`, `kernel/ios.h`,
`kernel/iosent.asm` and the test `tests/iostest.asm`.

Sources, all public: the Windows 95 DDK's "Layered Block Device Drivers"
part of the Design and Implementation Guide (the IOS architecture, load
groups, the registration of port and layer drivers, calldowns and
callbacks, the asynchronous event packets, the IOS service packets, the
ILB routines, the IOP, IOR, DCB, DDB, DRP, DVT and SGD structures and
their reference pages) and the DDK headers that define those structures
and constants (`aep.h`, `blockdev.h`, `dcb.h`, `ddb.h`, `drp.h`, `dvt.h`,
`ida.h`, `ilb.h`, `iop.h`, `ior.h`, `ios.h`, `irs.h`, `isp.h`, `sgd.h`).
The headers are used for layouts and values only and are not part of
the repository: `kernel/ios.h` declares what the kernel needs in its own
words. No Microsoft code is read. "Our choice" marks behaviour the
sources do not prescribe.

## 1. Why

Windows 98 reaches disks, CD-ROM drives, SCSI adapters and removable
media through IOS and drivers layered under it: a port driver per
adapter (`ESDI_506.PDR` for IDE, `SCSIPORT.PDR` and miniports, vendor
`.PDR` files), type-specific drivers (`DISKTSD`, `CDTSD`), value-added
drivers (`CDVSD`, `DISKVSD`, `APIX`, `VOLTRACK`, vendor VSDs). With
IOS present these drivers load as they do in Windows 98. A CD-ROM drive
gets Windows 98's own driver stack when `ESDI_506.PDR` is there, and
otherwise the kernel's own CD-ROM DCB ([isofs.md](isofs.md)). The kernel's own disks stay on the fast path: a request that
reaches the bottom of their calldown list goes to the kernel's block
cache, whatever drivers sit above it.

## 2. Structures (`ios.h`)

All structures are packed and laid out as in the DDK: DRP, ILB, DVT,
DDB (`struct iddb` in our code, to stay apart from the VxD DDB), the AEP
header and its variants (initialise, DCB configuration, inquiry, boot
complete), the calldown entry, DCB (common part 50h bytes, block-device
part, the rest of the physical DCB), IOR, SGD, IOP (the IOR at 64h, the
callback stack of six entries before it), VRP (30h bytes), the ISP
packets, the IRS packets, and the IOS data area (IDA, 6Eh bytes).
Static assertions check the sizes and offsets that drivers depend on.

## 3. The VxD

- IOS is a VxD built into the kernel with device ID 10h and an init order
  of 10000000h. Its services are in the order of the DDK's `ios.h`:
  `IOS_Get_Version`, `IOS_BD_Register_Device`, `IOS_Find_Int13_Drive`,
  `IOS_Get_Device_List`, `IOS_SendCommand`, `IOS_BD_Command_Complete`,
  `IOS_Synchronous_Command`, `IOS_Register`, `IOS_Requestor_Service`,
  `IOS_Exclusive_Access`, `IOS_Send_Next_Command`, `IOS_Set_Async_Time_Out`,
  `IOS_Signal_Semaphore_No_Switch`, `IOS_Idle_Status`,
  `IOS_MapIORSToI24`, `IOS_MapIORSToI21`, `PrintLog`, `IOS_deregister`,
  `IOS_wait`, `_IOS_SpinDownDrives`, `_IOS_query_udf_mount`.
- `IOS_Register` and `IOS_deregister` take the DRP on the stack (C
  calling convention); the others take registers as documented.
- `IOS_Find_Int13_Drive` finds the DCB with the given INT 13h unit and
  `IOS_Get_Device_List` returns the first DCB's block device part;
  `IOS_BD_Command_Complete` sends a request back up its callbacks;
  `IOS_Signal_Semaphore_No_Switch` signals the semaphore;
  `IOS_MapIORSToI24` and `IOS_MapIORSToI21` map the IOR status codes to
  the DOS critical error and error codes
  ([the tables](#iors-status-codes)).
- Our choice: `IOS_BD_Register_Device` and `IOS_Synchronous_Command`
  (Windows 3.1 block devices, "not supported" in the DDK) fail with
  carry set; `IOS_Exclusive_Access` succeeds; `IOS_Send_Next_Command`,
  `PrintLog` do nothing; `IOS_Idle_Status` reports no activity;
  `_IOS_SpinDownDrives` and
  `_IOS_query_udf_mount` return 0.
- `IOS_wait` stalls for the given number of microseconds. Our choice:
  short waits spin on the PIT count (drivers call it for bus delays,
  many times in a row); waits of 10 ms or more halt with interrupts on.

## 4. Driver loading (`ios_boot`)

- Our choice of timing: right after the Device_Init pass of the static
  VxDs, while the system is still initialising, so that port drivers may
  allocate temporary V86 data areas (`_Allocate_Temp_V86_Data_Area`) as
  in Windows 98.
- For every IDE channel with an ATAPI device and no disk of the kernel's
  ([disk.md](disk.md#a-cd-rom-drive-on-the-disks-channel)) the kernel creates a device node
  `ROOT\*PNP0600\000n` with the channel's ports (1F0h-1F7h and 3F6h, or
  170h-177h and 376h) and IRQ (14 or 15) as its boot and allocated
  configuration, class `hdc`, hardware ID `*PNP0600`, and in its software
  key `DevLoader=*IOS` and `PortDriver=ESDI_506.PDR` (the registry values
  Windows 98 uses for an IDE controller). `ESDI_506.PDR` is loaded from
  `SYSTEM\IOSUBSYS` with that node. Our choice: the kernel's ATA probe
  sets nIEN on every channel; on a channel it leaves alone it clears
  nIEN again, as the BIOS leaves it, since the port driver expects the
  interrupt.
- Then every `*.VXD` in `SYSTEM\IOSUBSYS` is loaded as a dynamic VxD.
  The DRP is found through the DDB's reference data, as the DDK
  prescribes; its load group bits say at which layers the driver
  initialises.
- Each driver gets one `Sys_Dynamic_Device_Init` per layer it asks for,
  the lowest layer (the highest bit) first, so that port drivers make
  their DCBs before the layers above look at them. In that call the
  driver calls `IOS_Register`, and the kernel knows from the call which
  layer is being initialised.
- After all layers: one `AEP_BOOT_COMPLETE` to every driver. A driver
  that answers `AEP_FAILURE` is deregistered and unloaded (the DDK: a
  VSD that found no DCB to serve does this).
- `SET W98RW_IOS=OFF` loads no drivers; the kernel's disks are still
  DCBs. `SET W98RW_IOSLOG=1` logs the registrations, the AEPs, the
  service packets and every request.

## 5. Registration (`IOS_Register`)

[IOSLINK](../GAMES.md#colin-mcrae-rally-kernel-panic) calls IOS_Register
with a stack DRP, zero load group mask, no AER and an ILB to fill.
The client subsequently uses the service routine for ISP_GET_DCB.
Our choice pending an SE comparison: supply the linkage block and
return DRP_REMAIN_RESIDENT without retaining the DRP or enrolling the
client for events. There is no DVT and the driver number is FFh.
A zero mask with an AER or without an ILB still gives DRP_INVALID_LAYER.

As the DDK describes, by the DRP's registration type:

- **Port driver** (the port bit in its load group): `AEP_INITIALIZE`
  with an inquiry DCB and the device node; then for every DDB the driver
  made, `AEP_DEVICE_INQUIRY` for unit 0, 1, 2 ... until it answers
  `AEP_NO_MORE_DEVICES`. `AEP_NO_INQ_DATA` skips the unit. A unit with
  data becomes a physical DCB (the driver's own if it made one with
  `ISP_CREATE_DCB`, else a copy of the inquiry DCB), which goes to every
  driver's `AEP_CONFIG_DCB`. A driver with `DRP_FC_IO_FOR_INQ_AEP` gets
  `AEP_CONFIG_DCB` for the inquiry DCB first, so it can do I/O during
  the inquiry. `AEP_BI_FL_SEND_CONFIG_AGAIN` repeats the whole sequence.
  Our choice: the unit goes into `DCB_unit_number`, `DCB_unit_on_ctl`
  and `DCB_scsi_target_id` of the inquiry DCB; a port driver that leaves
  `DCB_device_type` at 0 but fills the SCSI inquiry bytes gets the type
  from the first of them (5 for a CD-ROM drive).
- **Generic layer driver:** `AEP_INITIALIZE`, then `AEP_CONFIG_DCB` for
  every DCB.
- **Noncompliant driver:** no AEPs.
- `AEP_CONFIG_DCB` goes to the drivers by layer, from the bottom up.
  Drivers with `DRP_FC_NEED_PRELOAD` go first.
- The result is written to `DRP_reg_result`; the ILB is filled in for
  the driver; the driver's DVT is linked into the DVT chain.

## 6. DCBs and the calldown list

- Our choice: every DCB the kernel makes is 4A3h bytes (the size of the
  largest kind the DDK defines, the CD-ROM DCB), followed in the same
  block by its calldown table of 11 entries (10 and an empty one).
  `DCB_ptr_cd` points at the first entry.
- `ISP_INSERT_CALLDOWN` keeps the table sorted by load group number:
  the lowest layer number (the top) first, a new entry above the
  entries of its own group. The DCB's demand flags take the inserted
  driver's flags. The table grows backwards from a fixed terminator.
  Only entries above the insertion point move, so the port driver can
  retain a pointer to its entry when other layers register. Moving that
  entry caused a page fault on an empty QEMU CD-ROM drive during error
  recovery with Windows 98 SE's `ESDI_506.PDR`.
- Expansion areas lie before the IOP (the DDK): an entry's
  `DCB_cd_expan_off` is negative, the distance from the start of the IOP
  back to its area, and `DCB_expansion_length` counts all areas. A
  packet is therefore `DCB_expansion_length` bytes of expansion, the IOP
  header (64h bytes) and the IOR; the IOR is at
  `DCB_expansion_length + 64h` from the start of the block (the delta a
  driver passes to `ISP_CREATE_IOP`). Each new area goes below the
  previous ones, rounded up to 4 bytes. Our choice: IOS itself takes the
  first 34 x 8 bytes (110h) of the expansion, nearest the IOP, for its
  own scatter/gather list, so `DCB_expansion_length` starts at 110h.
- A driver passes a request down by moving `IOP_calldown_ptr` to the
  entry in `DCB_cd_next` of its own (the DDK's sample; on Windows 98 SE
  the entries are not adjacent, a driver that adds the entry size, 14h,
  hangs the boot) and calling that entry's routine with the IOP on the
  stack; it completes one by subtracting 8 from `IOP_callback_ptr` and
  calling the routine there with the IOP on the stack (the DDK's
  conventions). The kernel's own calls follow them too.
- The kernel's disks: one physical DCB per disk the kernel serves,
  type disk, bus ESDI, vendor `GENERIC`, the drive's model as product,
  the drive's geometry and size, `DCB_port_specific` the disk's index.
  Its only calldown entry, at the port layer, is the kernel's routine,
  which serves `IOR_READ`, `IOR_WRITE`, `IOR_WRITEV`, `IOR_VERIFY` and
  the flushes from the block cache and accepts the media functions.
  A flush also has the drive write out its own cache (FLUSH CACHE, on a
  USB disk SYNCHRONIZE CACHE) if anything was written since the last.
  SE's `ESDI_506.PDR` answers `IOR_FLUSH_DRIVE` and
  `IOR_FLUSH_DRIVE_AND_DISCARD` for a disk with 16h, "invalid command", and sends the drive nothing.
  With `IORF_LOGICAL_START_SECTOR` it adds the partition start of the
  logical DCB once (`IORF_PARTITION_BIAS_ADDED`).
  `DCB_pEid` points at the drive's 512 bytes of IDENTIFY DEVICE and
  `DCB_bEidLength` is 1, as in the DCB of SE's ESDI_506.
- `IOR_IDE_PASS_THROUGH` (2Bh) sends a program's ATA command to the
  drive. SE's `SMARTVSD.VXD` makes these requests, synchronous, with the
  IOR as logged on SE: the first dword of the requestor's area (2Ch)
  points to the task file in the order of the SMART API's `IDEREGS`,
  `IOR_xfer_count` is the number of sectors that follow (0 for none) at
  `IOR_buffer_ptr`, and `IORF_DATA_IN` (200000h) is set when they come
  from the drive. On return the task file holds the drive's registers,
  the error register in the first byte and the status in the command's.
  A command that the drive refuses ends with status 16h (Win32 error 22
  through `IOSMapIORSToI21`) if data were to follow, and with success if
  not: the client looks at the registers. The kernel's port routine
  polls the command and does not look at what it does to the disk. The
  kernel's CD-ROM drives serve it too (#680): IDENTIFY PACKET DEVICE
  (A1h) from the words read at the start, other commands as for a disk.
- SMARTVSD.VXD counts a CD-ROM drive only if its DCB has bit 1 of
  `DCB_device_flags2` set, as ESDI_506.PDR sets it for an ATAPI drive,
  and only if it gets `AEP_CONFIG_DCB` before `AEP_BOOT_COMPLETE`; later
  drives are not in its table (seen by comparing the DCBs and the order
  of the events). So the kernel makes the DCBs of its CD-ROM drives
  before boot complete and offers them to the drivers of layer 17
  (`DRP_VSD_9`) only. Our choice: SE's CD-ROM class drivers (CDTSD,
  CDVSD) would take the drives as well and need a port driver that
  serves SCSI requests; they still unload, and ISOFS serves the drive.
- The data of a request is, in order of preference: the scatter/gather
  list IOS built or converted (byte counts), else the client's list in
  the buffer (`IORF_SCATTER_GATHER`, BlockDev pairs of count then buffer
  address, counts in blocks or bytes for character commands), else
  `IOR_buffer_ptr`. IOS descriptors have the address first and byte count
  second. The count must cover the transfer within 256 client entries.
  Our choice: `IOR_private_ios` holds the address of a list IOS made or
  converted, so the port routine can tell them apart.

## 7. Requests

- `IOS_SendCommand` (ESI the IOR, EDI the DCB's `DCB_bdd`): IOS sets the
  IOP's physical and original DCB, a 15-second timer, the calldown
  pointer at the top of the list and the callback stack with its own
  routine at the bottom, builds the scatter/gather list (split at page
  boundaries when the DCB demands physical addresses), and calls the
  first entry. When the request comes back to IOS, it calls
  `IOR_callback` with `IOR_req_req_handle` on the stack and the IOR in
  EBX, ESI and EDI (checked with VFAT and IOSTEST), or for a synchronous command
  (`IORF_SYNC_COMMAND`) sets `IORF_SYNC_CMD_DONE` and returns only then
  (our choice: waiting with interrupts on, at most 30 seconds).
- The kernel's FSDs supply the drive number in `IOR_vol_designtr`.
  CD-ROM probes set `IORF_BYPASS_VOLTRK` until the VRP has an FSD
  entry. An empty drive then returns status 18h without attempting
  to notify an FSD during mount. Reads on a mounted disc use normal
  volume tracking.
- `ISP_CREATE_IOP` returns a zeroed IOP of the requested size with the
  IOR at the requested delta. Our implementation returns an error and
  a null pointer if the delta leaves less than 110h bytes for IOS before
  the 64h-byte header, or the IOR does not fit in the requested size.
  Callers must also include their drivers' expansion areas.
  The callback stack already
  holds IOS's own completion routine, with `IOP_callback_ptr` above it,
  so that an IOP sent with `ILB_internal_request` completes like one
  sent with `IOS_SendCommand`.
- `ILB_internal_request` (EDI the IOP, EBX a DCB, EDX a calldown routine
  or 0): with 0 to the top of the calldown list, else to the entry below
  the given routine (the DDK). With `IORF_SYNC_COMMAND` it returns only
  when the request has completed (the DDK; drivers free the IOP right
  after the call), so IOS waits for `IORF_SYNC_CMD_DONE` as for
  `IOS_SendCommand`. Our choice: the IOP's physical and original DCB are
  set to the given DCB and its physical DCB unless they already name a
  known DCB. An IOP whose callback stack is empty (one sent again after
  it completed) gets IOS's own completion entry back first.
- Waiting. While IOS waits for a synchronous request it keeps
  interrupts on, polls its timers and runs VMM global events that are
  due, even when it waits from inside such an event: `VOLTRACK` does its
  media work in global events and sends synchronous requests from them,
  and the completion of one may need another event. `Wait_Semaphore`
  and `_BlockOnID` in ring 0 do the same. A file system driver's call that waits
  here [lets other threads and VMs run](ifsmgr.md#11-a-drivers-calls-on-a-stack-of-their-own). The timer interrupt
  acknowledges the PIC before it runs events, and does not run them
  again while they run.
- Queueing (the DDK). A physical DCB whose `DCB_queue_freeze` is non-zero
  does not get new requests from `IOS_SendCommand`; they wait in IOS's
  queue for the DCB, in order, until `IOS_Send_Next_Command` or an
  `IOR_RESTART_QUEUE` request for it. CDVSD, which freezes the queue
  while it polls the drive, uses neither: our choice is that IOS looks at
  the freeze count itself at every timer tick. A request with
  `IORF_BYPASS_QUEUE` goes down at once. A synchronous request that
  waits in the queue still returns only when it has completed. Our
  choice: up to 8 DCBs at a time have queued requests; past that a
  request goes down at once.
- `ILB_io_criteria_rtn` and `ILB_int_io_criteria_rtn` turn the client's
  block counts into byte counts and answer whether the request meets the
  DCB's demands (physical, contiguous pages); `ILB_enqueue_iop` and
  `ILB_dequeue_iop` keep the driver's queue of a DCB, as two queues
  (the DDK): with `DCB_q_algo` 0 one FIFO; with 1 (sorted) an elevator
  on the IOR start sector: an ascending and a descending queue,
  `DCB_DEV_QUE_DESCEND` telling which is current; a request ahead of the
  current position (the start of the last request taken) in the current
  direction joins the current queue in sector order, any other the
  other queue; when the current one is
  empty the other becomes current. Our choice: the links are in
  `IOP_reserved`, the position in the DCB's block device data; `ILB_Wait_10th_Sec`
  waits 100 ms; `ILB_dprintf_rtn` does nothing (as in the retail IOS).
- Timers: drivers whose DRP feature code asks for them get
  `AEP_HALF_SEC`, `AEP_1_SEC`, `AEP_2_SECS` or `AEP_4_SECS` when that
  time has passed; the
  timeouts of `IOS_Set_Async_Time_Out` run from the timer interrupt.

## 8. Service packets (`ILB_service_rtn`)

`ISP_CREATE_DDB`, `ISP_CREATE_DCB`, `ISP_CREATE_IOP`, `ISP_ALLOC_MEM`,
`ISP_DEALLOC_MEM`, `ISP_INSERT_CALLDOWN`, `ISP_ASSOCIATE_DCB`,
`ISP_GET_DCB`, `ISP_GET_FIRST_NEXT_DCB`, `ISP_DEALLOC_DDB`,
`ISP_DESTROY_DCB`, `ISP_DISASSOCIATE_DCB`,
`ISP_DRIVE_LETTER_PICK` and `ISP_BROADCAST_AEP` as the DDK describes.
The routine
keeps every register, EAX included; the answer is in the packet (observed
on Windows 98 SE). VOLTRACK relies on it: it holds the function code of
its next request in EAX across `ISP_CREATE_IOP`. IOSTEST check 9 covers it.
Our choices:

- `ISP_ASSOCIATE_DCB` gives a logical DCB or the physical DCB of a
  CD-ROM a drive letter. A physical hard disk gets an INT 13h unit.
  A number below 80h counts from the first hard disk (80h).
- `ISP_DRIVE_LETTER_PICK` gives the first letter from D: that is neither
  a drive of the kernel's file system nor associated nor picked before. A
  drive with removable disks gets one: DISKTSD asks again for such a drive
  until the packet fails.
- A removable USB disk of the kernel's mass storage driver whose letter is in
  `W98RW_FATFSD` gets a physical DCB (`BDF_Removable`, SCSI bus) after
  the ATA disks' and, when no type-specific driver makes one, a logical DCB.
  `IOR_MEDIA_CHECK` tells a changed medium. A request that comes with the
  VRP of an earlier disk ends in `IORS_WRONG_MEDIA` and does not reach the
  drive.
- After the drivers are up, a logical DCB on one of the kernel's disks
  whose partition start is a partition the kernel mounted is moved to
  the kernel's letter for it, also one left to an FSD (`W98RW_FATFSD`).
- `ISP_REGISTRY_READ`, `ISP_FIND_LDM_ENTRY` and `ISP_DELETE_LDM_ENTRY`
  fail: there is no real-mode drive map. `ISP_QUERY_REMOVE_DCB`,
  `ISP_DEVICE_REMOVED` and `ISP_DEVICE_ARRIVED` succeed and do nothing
  (there is no shell to tell). `ISP_QUERY_MATCHING_DCBS` answers that no
  other drives match: no compression or other value-added volumes exist.

## 9. The IOS data area

`ILB_ios_mem_virt` points at an IDA: the first DCB of the chain, the
flags (`IDAF_BOOT_COMPLETE` once the drivers are up), the bus type (ISA),
the claims of the primary and secondary IDE channels by the kernel's
disks, and the number of floppy drives from the BIOS data area. Our
choice: the logical and physical drive maps the IDA points at are kept
empty, since their entries are not documented.

## 10. Calling drivers (`iosent.asm`)

IOS passes an IOP or event packet on the stack and in EBX, ESI and
EDI, with one exception. For `AEP_CONFIG_DCB`, EDI holds the DCB
named in the event. This convention is based on observations in QEMU.
With the packet in EDI, Windows 98 SE's `CDVSD` passed the packet's
address to `ISP_INSERT_CALLDOWN` at layer 13. Putting the DCB in EBX
or ESI alone had the same result. With the DCB in EDI, both layers
14 and 13 inserted on the CD-ROM DCB and reads through `CDTSD` succeeded.

The client's `IOR_callback` takes a handle on the stack and the IOR
in all three registers (section 7). IOS saves the caller's stack pointer
in a separate table because drivers can change EBP. Entry stubs for
the ILB routines keep the registers the DDK says they keep.

## 11. Testing

`IOSTEST.VXD` (`tests/iostest.asm`) is a value-added driver in
`SYSTEM\IOSUBSYS` of `test.img`, loaded at layer 17. It inserts itself
into the first hard disk's calldown list with an expansion area. Check 1
also requires EDI to match the DCB in the `AEP_CONFIG_DCB` packet
and the port entry to keep its address across the insert.
At `AEP_BOOT_COMPLETE` the driver checks `ISP_GET_FIRST_NEXT_DCB`,
`ISP_CREATE_IOP` (including rejection of a packet without expansion
space and of an IOR offset at the end of the packet),
a synchronous read of sector 0 (55AAh at its end, passing through its
calldown and callback with its expansion area intact), an asynchronous
read with `IOR_callback` and its handle, a write and read-back,
`ILB_internal_request`, and the order in which `ILB_dequeue_iop` hands
back requests from `ILB_enqueue_iop` on a DCB of its own, FIFO and
sorted (check 8). It prints `IOSTEST: PASS` or the number of the
check that failed.

On QEMU with 20 MiB, a test image with the pre-#518 IOSTEST used a
delta of 64h. The scatter/gather list landed before the allocation and
the next DIOCTEST failed in the kernel heap. With the size checks the
old IOSTEST stops at check 3 and DIOCTEST passes. With the current
IOSTEST both pass. Rebuild the image along with the kernel.

With Windows 98's drivers copied into `SYSTEM\IOSUBSYS` (locally, never
committed) `DISKTSD`, `DISKVSD`, `CDTSD`, `CDVSD`, `APIX`, `VOLTRACK`
and `SCSI1HLP` register over the kernel's disk and IOSTEST still
passes, and `ESDI_506.PDR` finds QEMU's ATAPI CD-ROM drive on the
secondary channel with the CD-ROM drivers inserted above it. With
`ESDI_506.PDR`, `CDTSD`, `CDVSD` and `VOLTRACK` in the `ifs` run the
system boots, `VOLTRACK`'s synchronous internal requests from its
global events return, and the FSD tests pass; `CDVSD`'s SCSI requests
at configuration (MODE SENSE pages 2Ah and 01h) reach the drive and
complete.

### G01. CD-ROM reads on QEMU

Use a copy of the test disk with the four Windows 98 SE drivers above
in `SYSTEM\IOSUBSYS`, the `ifs` test partition on the primary slave and
`cd.iso` on the secondary master. With `W98RW_IOSLOG=1` look for five
calldowns on the CD-ROM DCB, in order from `VOLTRACK` through `CDTSD`,
both `CDVSD` entries and `ESDI_506.PDR`. VOLTRACK's internal requests for
a new volume are, as on SE, functions 06h, 0Ch, 22h, 00h, 01h and 23h. The first file system read requests sector 16. The
[kernel's ISO 9660 FSD](isofs.md) mounts the 79-block Joliet disc on
D: and IFSTEST mounts the partition on E:. Omitting the four drivers
gives the reverse letter assignment with the kernel's ATAPI driver.

Both paths passed IOSTEST, IFSTEST, IFSDOS, IFSW32, CDDOS, CDW32 and
LFNDOS. CDW32 checks all 100000 bytes of `BIG.BIN`, including three
16-block reads. The first mismatch was at byte 8192 when the DCB
still described 512-byte blocks and the VRP described 2048-byte blocks.
A separate probe with `IOR_COMPUTE_GEOM` and `IORF_BYPASS_VOLTRK` on
a loaded drive returned success but left the DCB at 512 bytes. The
mount path therefore sets the [data block size](isofs.md#the-cd-rom-dcb-iosc)
when filling in the VRP. With the tray empty, use `CDDOS /T /E`
in place of the disc tests to check that MSCDEX exposes the drive
and returns error 21 when asked for a volume descriptor.

## IORS status codes

What Windows 98 SE's `IOSMapIORSToI21` and `IOSMapIORSToI24` answer, read
by calling both services with every status through QEMU's gdb stub (hex;
class, action and locus are not covered):

| IORS | 10 | 11 | 12 | 13 | 14 | 15 | 16 | 17 | 18 | 19 | 1A | 1B | 1C | 1D | 1E | 1F |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| INT 21h | 1B | 1F | 1F | 1F | 1E | 1F | 16 | 14 | 15 | A3 | 1F | 1F | 0B | 08 | 1F | 13 |

| IORS | 20 | 21 | 22 | 23 | 24 | 25 | 26 | 27 | 28 | 29 | 2A | 2B |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| INT 21h | 15 | 1F | B0 | B1 | B2 | B3 | B4 | B5 | 1F | 28 | 1F | 70 |

Any other error is 14h. INT 24h (AH, AL as returned): 10h 0408, 14h 100B
(100A for a write), 16h 0103, 17h 0101, 18h and 20h 8002, 19h and 2Ah
010F, 1Fh 0300, the others 010C.

## 12. Not yet

- IOS does not send `AEP_ASSOCIATE_DCB`, and `IRS_REAL_MODE_HANDOFF`
  does nothing.
- The real-mode drive map, the real-mode mapper (`RMM.PDR`) and safe
  INT 13h hook detection.
- `ESDI_506.PDR` for the kernel's own channels (the kernel keeps them),
  floppy drives (`HSFLOP.PDR`), SCSI miniports.
