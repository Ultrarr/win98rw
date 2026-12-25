# USB

win98rw has its own USB stack inside the kernel. It does not go through
the WDM layer ([WDM.md](WDM.md)) and loads no Windows 98 USB driver. It
covers what the laptops need from USB 1.1: mice, keyboards, flash drives
and a serial link for debugging.

| File | What it does |
|---|---|
| `kernel/usb.c`, `usb.h` | the core: finding the controllers on the PCI bus, numbering devices (USB 2.0 chapter 9), hubs (chapter 11), binding class drivers, the timer hook, vendor API 450h/451h |
| `kernel/uhci.c` | UHCI host controllers (Intel, VIA) |
| `kernel/ohci.c` | OHCI host controllers (ALi, SiS, NEC, Apple, many laptops of 1998–2004) |
| `kernel/usbhid.c` | HID mice and keyboards |
| `kernel/usbmsd.c` | mass storage: flash drives and card readers as disks of the kernel's disk layer ([cleanroom/disk.md](cleanroom/disk.md)) |
| `kernel/usbgate.c` | what the rest of the kernel calls: it answers without a controller, when the memory of the other files is freed ([the kernel's memory](structure/kernel.md#memory)) |
| `kernel/usbser.c` | serial adapters: CDC-ACM, FTDI and CH340; the kernel log out of the first one; vendor API 452h–455h |
| `tests/usbtest.c` | `USBTEST.EXE`, the automatic test (below) |

## Cost when there is no USB

`usb_init` scans the PCI bus once at boot. When there is no PCI bus or no
UHCI/OHCI controller (the 486 laptops), it allocates nothing, the timer
hook returns at once and the disk layer sees no extra disks. The code
itself is about 30 KB of the kernel image.

`SET W98RW_USB=OFF` before `W98RW` leaves every controller to the BIOS:
its legacy keyboard and boot-disk emulation then keep working as under
DOS. `SET W98RW_DISK=BIOS` also leaves all USB controllers with the BIOS,
including keyboards, mice and serial adapters. Taking over a controller
would cut off BIOS access to any boot disk attached to it.

## Design: everything is polled

There is no USB interrupt.

- Control and bulk transfers are waited for where they are started. Ring 0
  runs with interrupts off, so nothing else can start a transfer
  meanwhile and the controller's one asynchronous queue is never shared.
  A bulk transfer that times out part way returns the bytes that did go
  through (the data toggle stays right), so the caller can go on from there.
- Pipes that are polled by the device class (HID reports, a hub's status
  change, serial input) are interrupt pipes or bulk IN pipes kept queued
  on the controller. `usb_tick()`, called from the timer interrupt
  (`vm_irq0`), looks at their transfer descriptors and calls the drivers'
  completion functions. Each successful pipe open increments the host
  controller's count. Closing a live pipe decrements it. When the count
  is zero, the timer skips that controller's completion loop. The HID
  and serial timers and the root port scan still run.
- While a mouse, keyboard or serial adapter is attached the stack asks
  `vtd.c` for an 8 ms timer period, so reports are picked up at about the
  rate a full-speed mouse sends them. Without one the period stays as it
  was.
- Root ports are looked at four times a second; a hub's ports when its
  change pipe reports something.

Device addresses are the device slot plus one. Hubs may be nested; the
depth and the parent's port are kept for low-speed devices behind hubs.

### Controllers

- **UHCI**: a 1024-entry frame list whose entries all point to one head
  QH, then one QH per polled pipe, then the asynchronous QH. Transfer
  descriptors of a control or bulk transfer are linked depth first; IN
  descriptors have short packet detect set, and a short packet in the data
  stage of a control transfer moves the QH on to the status stage. The
  legacy support register is set to 8F00h: the BIOS's SMI handler and the
  PIRQ routing for USB keyboard emulation are off from then on.
- **OHCI**: if the BIOS owns the controller (InterruptRouting), the stack
  asks for it with OwnershipChangeRequest and waits, then resets it. One
  endpoint descriptor on the control list serves both control and bulk
  transfers, with the data toggle in each transfer descriptor. Polled
  pipes have their own descriptors behind one interrupt head that all 32
  HCCA entries point to. IN data uses one descriptor of at most 8 KiB with
  buffer rounding allowed; the stack works out the length from what is
  left.
- **EHCI**: not driven. A USB 2.0 controller is taken from the BIOS
  (its legacy capability), stopped, and CONFIGFLAG is cleared, so every
  port goes to the UHCI or OHCI companion controllers: high-speed devices
  then run at full speed.

Memory for descriptors and data comes from the kernel's low physical
pages: a two-page pool for transfer descriptors and a 16 KiB bounce
buffer for data (one bulk transfer is at most 16 KiB).

## HID: mice and keyboards

- **Mice**: the report descriptor is parsed for relative X and Y, the
  wheel and the buttons. If it has none the mouse is switched to the boot
  protocol; a device that is not a boot mouse and reports absolute
  positions (a joystick, a gamepad, a tablet) is left alone. Movement goes to `input_mouse()` in `input.c`, the same
  queue as the PS/2 mouse: the desktop (USER32) and DirectInput see it
  with no change. Vendor call 413h (the kernel's mouse) answers 0 when a
  USB controller exists, so USER32 uses the kernel's queue even on a
  laptop without a PS/2 mouse.
- **Keyboards** use the boot protocol. Each key that goes down or up is
  turned into set 1 scan codes and written into the 8042 keyboard
  controller's output buffer with command D2h, one byte per tick, so DOS,
  the BIOS, DOS windows and Win32 programs see a normal keyboard. Keys
  repeat after 500 ms, every 92 ms. The lock LEDs follow the BIOS flags at
  0040:0017.
- A DOS mouse driver (CuteMouse) that takes the desktop's INT 33h keeps
  it; the USB mouse then only reaches programs through DirectInput.

## Mass storage

Bulk-Only Transport with the SCSI transparent command set: INQUIRY, TEST
UNIT READY, REQUEST SENSE, READ CAPACITY(10), READ(10) and WRITE(10), at
most 128 sectors (64 KiB, moved through the 16 KiB bounce buffer) per
command. Card readers with several slots give one disk per LUN. A stalled
endpoint is cleared; a broken transport gets a reset recovery; a command
is tried up to three times while the device answers "becoming ready" or
tells of a reset. A command that meets "medium may have changed" (sense
6/28h) or "no medium" (2/3Ah) on a disk in use fails at once and is not
sent again: what was meant for the old disk must not reach the new one.
On a disk whose medium can be taken out, a reset told instead (6/29h) and
an answer that got lost do the same, as they may hide a change.

Each LUN becomes a disk of the kernel's disk layer (`DISK_USB0` = 4 and
up, at most four), behind the same cache as the IDE disks. Its FAT volume
gets a drive letter:

- A BIOS that booted from the stick, or that emulates it as a hard disk,
  gave it a DOS drive letter. With the kernel disk and USB drivers enabled,
  the stack takes the controller over
  (the BIOS path is dead from then on), finds which BIOS unit the stick
  was by the sum of sector 0 and its volume serial number, and serves it
  under the same letter.
- Otherwise the volume gets the first free letter of DOS's current
  directory structure (`LASTDRIVE=Z` in `FDCONFIG.SYS` gives enough), in
  every DOS machine.
- Pulling the stick out clears the letter, drops its sectors from the
  cache and frees the volume once none of its files is open.

A disk whose INQUIRY says that its medium can be taken out (the RMB bit:
card readers and most sticks) is a removable drive, `DRIVE_REMOVABLE` for
GetDriveType and INT 21h 4408h; other USB disks are fixed ones:

- It keeps its letter without a medium. Calls fail with 21 (not ready),
  GetDiskFreeSpace with 15, as on Windows 98 SE.
- Before a call uses the drive after a quarter of a second without a
  command to it, the kernel asks it whether the medium changed. Another
  disk's volumes take the letters over. The boot sector tells whether it
  is another one, without the OEM name, where Windows keeps a number of
  its own.
- A file open on a disk that was replaced fails with 31. What was not
  written yet is lost, with a log line; it never goes to the new disk. A
  disk that was only taken out and put back goes on with its open files.
- What a closed file, a new directory, a delete or a rename changed is in
  the drive when the call returns. An open file's changes wait about a
  second, as on the other disks. The write goes [in parts](cleanroom/disk.md#10-waiting-for-the-disk-without-stopping-the-others), with
  other programs in between.

A drive may keep what it was sent in a cache of its own. SYNCHRONIZE
CACHE(10) for the whole medium makes it write that down (`usbmsd_flush`):

- Before FlushFileBuffers, a DOS commit or disk reset and the other full flushes return. A
  failure is error 31, and the command stays due.
- By itself 100 ms after the last write to a removable disk and a second
  after the last to a fixed one (our choice). Sent after every closed
  file it made [copying small files 14% slower](BENCH.md#h02b-drive-caches-behind-usb-and-ifsmgr).
- Many sticks do not know the command. One that refuses it as illegal
  (sense 5), or that breaks off, stays silent or gives no reason the first time, is not
  asked again, and its flushes succeed as before (our choice). The log has
  `no SYNCHRONIZE CACHE`. A silent one holds the system for 5 s, once.
  An error of the medium or the hardware is always an error.
  After one success so is anything else but a refusal as illegal.

## Serial adapters and the debug link

Supported: CDC-ACM (abstract control model) devices, for example a
Raspberry Pi Pico; FTDI FT232 cables (vendor 0403h); WCH CH340/CH341
cables (vendor 1A86h: the HL-340 and most cheap USB serial cables). The
line is 115200 baud, 8 data bits, no parity, one stop bit, with DTR and
RTS on.

The first adapter carries the kernel log: everything logged since boot,
then every new line as it comes; a kernel panic's message is sent at once,
before the machine stops. `SET W98RW_USBCON=OFF` keeps the log off the
adapter. Programs can use the adapter through the vendor API.

To read the log of a laptop on another computer, put one USB serial cable
into the laptop and one into the other computer, and join them so that
each one's transmit line goes to the other's receive line:

- Two USB-to-RS-232 cables with a DB9 plug (the HL-340 is one): join the
  plugs with a null-modem adapter (DB9 female to female, crossed).
- Two USB-to-TTL cables (3.3 V, loose wires): TX to RX, RX to TX, GND to
  GND.
- Never join an RS-232 cable straight to a TTL one: RS-232 swings to
  ±12 V.

On the other computer: Windows 10 installs the CH340 driver from Windows
Update; open the new COM port in PuTTY at 115200 baud. macOS has a driver
for CH340 as well: `screen /dev/tty.usbserial-* 115200`.

PL2303 cables are not supported.

## Vendor API

The "W98RW" vendor entry (INT 2Fh AX=168Ah), function in EAX:

| EAX | What it does |
|---|---|
| 450h | counts: EBX controllers, ECX devices, EDX mice, ESI mouse reports, EDI keyboard reports so far |
| 451h | device list into DS:ESI, room for ECX entries of 16 bytes; ECX = entries written. Entry: vendor ID, product ID (words), class, subclass, protocol, address, parent hub's address (0: root port), port, low speed, controller number, byte 12 the drivers bound (1 hub, 2 HID, 4 mass storage, 8 serial), 3 bytes zero |
| 452h | serial status: EBX adapters attached, ECX bytes received and not read, EDX 1 while the kernel log goes out of the first one |
| 453h | write ECX bytes (at most 4096) from DS:ESI to the first adapter; ECX = bytes written |
| 454h | read up to ECX bytes into DS:ESI without waiting; ECX = bytes read |
| 455h | EBX = 0 stops the kernel log on the adapter, 1 starts it again |

EAX is 0 on success, 87 for a bad argument.

## Environment variables

| Variable | What it does |
|---|---|
| `W98RW_USB=OFF` | no USB stack: the controllers stay with the BIOS |
| `W98RW_USBLOG=1` | logs every device found and every transfer (slow) |
| `W98RW_USBCON=OFF` | no kernel log on the first serial adapter |

The same switches are on the Control Panel's win98rw Settings page
(registry values `USB`, `USBLOG`, `USBCON`; [SETTINGS.md](SETTINGS.md)).

## Limits

- No USB interrupt; isochronous transfers (audio, cameras) are not done.
- No high-speed transfers: EHCI ports are handed to the companions.
- No CBI transport: USB floppy drives do not work.
- No PL2303 serial cables, and no COM port for DOS programs on the
  adapter.
- CH340 follows the vendor requests that open-source drivers (Linux
  `ch341`, BSD `uchcom`) use; QEMU has no such device, so it is checked
  on real hardware only.
- Printers, network adapters and other classes are not bound.

## Tests

`msdtest` (`make check-kernel`) runs `usbmsd.c` against models of devices
that refuse SYNCHRONIZE CACHE, break off, say nothing or fail.
[diskfault.sh](testing/win32.md#disk-faults) with `PARTS="usb usbfsd usbbusy"` lets
writes and flushes of an emulated stick fail. No real stick was tried.

`usb.img` (`make images`), group `usb` of `scripts/test-qemu.sh`. QEMU
gets a USB controller with a `usb-mouse`, a `usb-kbd`, a
`usb-storage` stick (a FAT16 image built by the script), and a
`usb-serial` on a socket that `scripts/usbser-peer.py` serves; with four
devices QEMU adds a hub of its own, so the hub driver is in every run. It runs
three times: UHCI (`piix3-usb-uhci`) on the 486/20 MiB profile and on the
Pentium III/64 MiB profile, and OHCI (`pci-ohci`) on the Pentium III
profile. `USBTEST /T` checks:

- the devices: hub, mouse, keyboard, stick, serial adapter;
- the stick as a drive: 300 KiB written and read back, a directory
  listing, free space;
- the serial adapter: a line out (the peer writes it to a file the script
  checks) and `PING` back in;
- the mouse and the keyboard: `scripts/qemu-input.py` moves the mouse
  and turns the wheel and types `USB` through QEMU's monitor; the test
  waits for the moves, the wheel and the keys;
- hot plugging: the stick is removed (`device_del`), the letter goes, it
  comes back (`device_add`) and the file is still there.

DOS then copies files to and from the stick (`COPY`, `MD`) and
`USBTEST /T /D` checks them. The script checks the stick with `fsck.fat`
and looks for the files on it.

On a laptop: boot `system.img` with a USB mouse, keyboard and flash drive
attached; the log (`W98RW_USBLOG=1`) lists what was found.
