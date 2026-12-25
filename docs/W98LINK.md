# The serial test link

A win98rw machine can be driven from another computer over a null-modem
cable, with nobody at its keyboard: start programs and get their exit
codes, move files both ways, take screenshots, type, move the mouse,
read the kernel log and restart it. This is how the laptops without USB
(Libretto 70CT) are tested.

| Part | Where | Runs on |
|---|---|---|
| the kernel's serial port | `kernel/com.c`, [SERIAL.md](SERIAL.md) | the win98rw machine |
| the agent `W98AGENT.EXE` | `apps/w98agent/agent.c` | the win98rw machine |
| `w98link.exe` | `tools/w98link/w98link.cs` | the other computer, Windows |
| `w98link.py` | `scripts/w98link.py` | the other computer, Linux; the tests |

## Setting it up

1. Connect the two computers with a null-modem cable (TX-RX, RX-TX,
   RTS-CTS, CTS-RTS, DTR-DSR, GND; a USB serial adapter on the other
   computer is fine). A cable without the RTS and CTS wires works too. The
   win98rw side needs a real serial port: COM1 is found by itself
   ([SERIAL.md](SERIAL.md#which-port)). Some laptops need more:
   [Laptops](#laptops).
2. On the other computer, build `w98link.exe` once: run
   `tools\w98link\build.cmd`. It uses the C# compiler of .NET Framework 4
   that comes with Windows; nothing to install.
3. Boot the win98rw system disk. The agent starts with the desktop
   (`W98AGENT.INF` puts it in the Run key). Check:
   `w98link COM3 hello`. The cable may be plugged in at any time. During
   the start `hello` can reach the disk updater instead ("win98rw sync
   loader", [Updating the disk](#updating-the-disk)), which then holds up
   the start for up to 5 seconds. Repeat `hello` until the agent answers.

Until the agent runs, the kernel log comes out of the port as plain
text: `w98link COM3 term` shows it (so does PuTTY with RTS/CTS flow
control). Once the agent runs, the log no longer goes out as text;
`w98link COM3 log /follow` reads it through the agent, and goes on by
itself after a restart or a broken cable. The message of a panic, or the
reason of a restart by the kernel, always goes out as text with the last
2 KiB of the log, also while the agent runs; `w98link` prints any
such text it meets between frames. For a lab machine, set "Restart after
a crash" and "Restart when the test agent stops" on the win98rw settings
page ([SERIAL.md](SERIAL.md#restarts)): it then comes back by itself.

`W98RW_COMAGENT=OFF` (setting "Test agent on the serial port" on the
win98rw settings page) keeps the agent from starting. Without a serial
port it ends at once.

### Laptops

- **Libretto 20CT, 70CT.** The serial connector is on the I/O adapter, not
  on the laptop.
- **Libretto 20CT.** Its factory setting gives COM1 to the infrared port,
  and the connector stays silent. Switch COM1 from IrDA to RS-232C in the
  BIOS setup: hold Esc at power on, then press F1
  ([Libretto FAQ](https://www.fnf.jp/libfaq.htm), 2-1 and 3-15). win98rw
  probably reports a COM1 either way, because the infrared port's UART
  should pass the same test. This was not tried on the laptop.

### A lower speed

If transfers at 115200 baud keep stopping for a second or more, set both
ends to 57600. Over the link itself:

```
REGEDIT4

[HKEY_LOCAL_MACHINE\Software\win98rw\Settings]
"COMBAUD"="57600"
```

Save this as `slow.reg`, then:

```
w98link COM3 put slow.reg C:\SLOW.REG
w98link COM3 run "C:\WINDOWS\REGEDIT.EXE /S C:\SLOW.REG" /wait 20
w98link COM3 reboot
w98link COM3:57600 hello
```

The same setting is "Serial port speed" on the win98rw settings page. The
disk updater listens at both speeds and needs no change.

## w98link commands

```
w98link PORT COMMAND [ARGS]       PORT: COM3, COM3:57600, tcp:host:port
  hello                           the agent's line (version, memory, screen)
  run "CMD" [/wait SECONDS]       start a program; /wait: its exit code
  put LOCAL REMOTE                send a file (LZ4 packed, CRC checked; REMOTE
                                  changes only once the whole file is there)
  get REMOTE LOCAL                fetch a file (CRC checked; LOCAL changes
                                  only once the whole file is here)
  crc REMOTE                      size and CRC-32 of a file
  ls PATTERN                      list (C:\*.*)
  del REMOTE | mkdir REMOTE
  shot FILE.png|.bmp [/24]        a screenshot (16 bits, /24: 24 bits)
  type TEXT                       type on the keyboard (\n: Enter)
  keys HEX...                     scan codes (set 1), e.g. 1C 9C
  mouse DX DY [BUTTONS]           move the mouse (buttons: 1 left, 2 right)
  log [/follow]                   the kernel log; /follow goes on through restarts
  reboot [/hard] | quit
  watchdog SECONDS                the kernel restarts the machine when the
                                  agent stops for that long (0: off)
  reset                           three breaks on the line: the kernel
                                  restarts the machine, agent or not
  term                            show what comes in as text
  sync FOLDER|DISK.IMG [/wait MIN] [/all]
                                  update the disk before Windows starts
                                  (see "Updating the disk")
w98link cabletest PORT1 PORT2 [BAUD] [SECONDS]
```

`run /wait` returns 0 when the program's exit code was 0, so a batch
file on the other computer can test a build:

```
w98link COM3 put build\SERTEST.EXE C:\TESTS\SERTEST.EXE
w98link COM3 run "C:\TESTS\SERTEST.EXE" /wait 60 || echo FAILED
w98link COM3 shot after.png
```

`tcp:host:port` talks to an emulator's serial port on a TCP socket
(QEMU `-serial tcp:127.0.0.1:4555,server=on,wait=off`; 86Box can do the
same). `w98link` uses RTS/CTS only while the win98rw side holds CTS up, so
a cable without these wires or a machine that is off does not stop it.
`/noflow` never uses it.

`cabletest` checks a cable on one computer with two USB serial adapters,
one at each end: blocks of random data both ways, compared, and the
DTR-DSR wires. The FTDI-compatible cables from the shop were clean at
57600 baud and lost or doubled a 62-byte USB packet now and then at
115200, which the link's CRC and retries absorb.

On Linux, [w98link.py](../scripts/w98link.py) uses pyserial for a serial
device or `unix:PATH` for QEMU's `-chardev socket`. With either client a
failed `get` leaves the local file as it was ([w98link.exe](#windows-download-failures),
[w98link.py](#python-download-failures)).

## Updating the disk

`w98link COM3 sync build\system` (a folder laid out like C:\) or
`w98link COM3 sync system.img` (the build's system disk: an MBR with a
FAT16 partition, or FAT16 alone) brings the machine's C: up to date with
only the files that changed, before anything of win98rw runs, so the
kernel and the agent can be replaced too:

1. `FDCONFIG.SYS` of the system disk starts `C:\WINDOWS\W98SYNC.EXE`
   (`tools/w98sync/w98sync.c`, a DOS program) before `W98RW.COM`. It
   listens on COM1 for one second, half of it at 115200 baud and half at
   57600 (`/W:ms`; `/P:port`; `/B:baud` for one speed only), and,
   when nobody calls, DOS goes on as usual. Only HELLO counts as a call.
   A caller who then does not ask for the list is dropped after 5 seconds.
2. `w98link sync` calls it with HELLO every quarter second, up to
   `/wait` minutes (10). If the agent answers instead, w98link asks it to
   reboot and goes on calling: one command does the whole round.
3. W98SYNC answers with `C:\W98SYNC.LST`: the size and CRC-32 of every
   file it has checked before. An entry counts only while the file still
   has the size, date and time it had then, so a file changed on the
   machine in another way is sent again.
4. w98link makes the folders it needs and sends each file whose size or
   CRC differs, as `put` does ([Replacing a file](#replacing-a-file)): a
   mismatch of the CRC is sent once more, and a file that has taken its place
   goes on W98SYNC's list. It ends with QUIT. W98SYNC writes the list and the boot
   goes on with the new files.

Names must be 8.3 (others are skipped with a note). Left out unless
`/all`: `W98SYNC.LST`, the kernel logs `W98RW.LOG` and `W98RW.OLD`, and
the registry `WINDOWS\SYSTEM.DAT` and `WINDOWS\USER.DAT`, which the
machine changes itself. Files on the machine that the source does not
have are left alone. At 115200 baud the first round, with an empty
list, takes about as long as the data (system.img, 193 files of 13 MB: 24
minutes in QEMU at the line's speed, packed); later rounds move only what
was rebuilt.

If the link breaks during a sync, both sides wait: the sync goes on when the
cable is back within about 45 seconds. After a minute, or when somebody
presses a key on the win98rw machine, W98SYNC lets the start go on. Each
file there is then the old or the new one, never a part. They may not fit
each other, so repeat the sync: it sends only what is still missing.

## Replacing a file

`put` and `sync` send a file as `W98LINK.TMP` in the folder where it belongs,
check its size and CRC-32 there and then ask with REPLACE to give it its
name. Until then the file there stays as it was. The old file
steps aside under a temporary name, the new one takes its place, the disk is
flushed, and only then the old one is deleted. If a step fails, the old one
comes back.

- The disk needs room for both, and `W98LINK.TMP` is no name for a file of
  yours. One that a broken transfer leaves is overwritten by the next `put`
  into that folder.
- The agent refuses a folder, a read-only file (error 5) and a file that a
  program uses (error 32). W98SYNC replaces read-only files too, as before.
- After a power failure between the two renames the old contents are in
  `WLxxxx.TMP` (the agent) or `W98LINK.000` (W98SYNC, or the next free
  number). Nothing deletes such a file.
- An older W98AGENT or W98SYNC (protocol 1 in HELLO) does not know REPLACE.
  The clients say so and write the file in place as before, which is how
  the new ones get there. An older client still works with the new agent,
  with the old risk.

## What the agent does

- **Programs.** `CreateProcess` from a GUI program: Win32 programs run
  as they would from the shell; DOS programs run in a DOS window
  ([DOSRUN.md](DOSRUN.md)). Up to 8 at once; `WAIT` gives the exit code
  once one ends.
- **Files.** Whole paths on the win98rw side (`C:\TESTS\X.EXE`); data in
  pieces of 1 KiB, or 4 KiB packed with LZ4 into 1 KiB. Both
  clients check the whole file's size and CRC-32 for `put` and `get`.
- **Screenshots.** The desktop through GDI (`BitBlt` of the screen into
  a DIB section), 16 bits (RGB 555) or 24, packed with LZ4 in blocks of
  64 KiB. A DOS program in full screen is not on the desktop and is not
  in the picture.
- **Keys and the mouse** go through the kernel (vendor 45Ch and 45Dh,
  [SERIAL.md](SERIAL.md#vendor-api)): the scan codes are typed through
  the keyboard controller as from the keyboard, the mouse moves as a PS/2
  mouse's would, so they reach the desktop and DOS programs alike.
- **Restart.** `ExitWindowsEx`; `/hard` resets the machine through the
  keyboard controller at once (after the log file and the disk cache are
  written out).
- **The watchdog.** `WATCHDOG n` (or `W98RW_COMWATCHDOG=n` at the start)
  arms the kernel's watchdog; the agent calls it every second. If the
  machine or the agent hangs, the kernel restarts the machine after n
  seconds ([SERIAL.md](SERIAL.md#restarts)). For a machine that has
  stopped answering altogether, `w98link reset` sends three breaks.

The agent waits for requests with `Sleep`: it costs next to nothing
while nobody talks to it.

## The protocol

Little-endian. A frame:

| Bytes | |
|---|---|
| 2 | A5h 5Ah |
| 1 | type: a request, or the answer's (request + 80h), or FFh (error) |
| 1 | sequence number |
| 2 | payload length (at most 1100) |
| n | payload |
| 4 | CRC-32 (the zlib one) of type, sequence number, length and payload |

The other computer sends one request and waits for its answer, with the
same sequence number. With no answer in time (one second plus twice the
frame's time on the line), it sends the same frame again, up to 8 times
(40 during a sync, 60 to 120 for requests that can take long).
The agent keeps its last answer: a request with the sequence number and
type it just answered gets that answer again, without being carried out
a second time (a lost answer to `RUN` does not start the program twice).
The next request has the next sequence number. Either side skips bytes
until a frame whose CRC is right; bytes that are not part of a frame are
text (the kernel log, a panic). A frame can also lose its end, or have a
damaged length. The agent and W98SYNC stop waiting for the rest when
nothing has come for 300 ms, the clients when they repeat the request.
Without that, one transfer that broke off made the agent deaf to the next
80 HELLOs.

An error answer's payload is a Win32 error code (u32). After a REPLACE that
could not give the old file its name back, the name it has now follows (0).

| Type | Request | Answer |
|---|---|---|
| 01h HELLO | | u32 protocol (2; 1: no REPLACE, and no DEL in W98SYNC), u32 largest payload, u32 data per frame (1024), the agent's line (text, 0) |
| 02h RUN | u32 0, command line (0) | u32 id (0-7) |
| 03h WAIT | u32 id | u32 1 if it ended (the id is free again), u32 exit code |
| 04h READ | u32 offset, u32 bytes (at most 1024), path (0) | u32 file size, the data |
| 05h WRITE | u32 offset, u32 flags (1: a new file, 2: the data is an LZ4 block), u16 path length, path (0), data (flag 2: u32 unpacked size, at most 4096, then the block) | u32 bytes written |
| 06h DEL, 07h MKDIR | path (0) | |
| 08h LIST | u32 first entry, pattern (0) | u32 next entry (FFFFFFFFh: no more), entries: u32 attributes, u32 size, name (0) |
| 09h CRC | path (0) | u32 size, u32 CRC-32 of the file |
| 0Ah REPLACE | path of the file sent (0), path it gets, in the same folder (0) | |
| 10h SHOT | u32 bits (16 or 24) | u32 width, u32 height, u32 bits, u32 bytes of the picture |
| 11h SHOTREAD | u32 offset, u32 bytes (at most 1024) | the picture's bytes: blocks of u32 unpacked size, u32 packed size (equal: not packed), the bytes; unpacked, the bottom-up rows of a DIB, each a multiple of 4 bytes |
| 12h KEYS | scan codes | (once the kernel has them all) |
| 13h MOUSE | s32 dx, s32 dy, u32 buttons, s32 wheel | |
| 14h LOG | u32 position (0: the oldest the kernel still has) | u32 next position, the text (at most 1024 bytes) |
| 15h REBOOT | u32 flags (1: hard) | (sent before the restart) |
| 16h QUIT | | (the agent ends, the watchdog is turned off, the kernel log goes out as text again) |
| 17h WATCHDOG | u32 seconds (0: off, else 2-3600) | |

## Tests

### Read errors during a file CRC

[H32](plan/shell.md#h-desktop-tools): a read that fails while W98AGENT
computes a file's CRC is answered with an error frame carrying that
read's Win32 error, never with the size and CRC of the part before it.
W98SYNC's CRC command does the same with the DOS error, and such a file
does not go on its list. `make check-link` runs both programs' `do_crc`,
cut out of their sources, on files of 0 to 100000 bytes in memory with
every read failing in turn, the one that would find the end included.
No real disk read error was tried in the guest.

### Python download failures

[H33](plan/shell.md#h-desktop-tools): `w98link.py get` takes a file only
when as many bytes came as the agent says it has and the CRC command
agrees. The bytes then go to a new file next to the local one, which
replaces it once written, with the old file's permission bits. On any
failure the local file stays as it was and the command returns 1. A file
that grows while it is fetched is refused. A device such as `/dev/stdout`
is written directly.

`make check-link` runs `get` and `put` against an agent in memory: whole
files, empty ones included, a missing file, a failed read, an empty block
too early, another size or CRC, a failed CRC command, a full disk and a
refused rename. For `put` the file on the agent's side must stay as it was
([H38](plan/shell.md#h-desktop-tools)), also when the link breaks before any
of the answers, and an older agent must still get its files. `sync` sends
only what differs, and a damaged file once more. `w98link.exe` passes the
same checks of `put` and `sync` under Mono, without the broken links.

### Windows download failures

[H35](plan/shell.md#h-desktop-tools): `w98link.exe` checks the size and
CRC of a file it gets, writes the bytes to a new file `.w98link-*` next to
the local one, flushes it and only then puts it in the old file's place
(`File.Replace`, which keeps the attributes and access rights). `shot`
writes its picture the same way. When the disk is full, or the local file
is read-only or open in another program, the old file stays as it was,
the new one is removed and the command returns 3. So the disk needs room
for both copies, and the folder must allow new files.

`make check-link` builds the client and checks this against the same
agent in memory where Mono (`mcs`, `mono`) is installed, with a file size
limit in place of the full disk; the toolchain image has no Mono, so CI
skips it. On Windows run
`python -m unittest test_w98link_cs` in `tests\host`; with `W98LINK_FULL`
set to a folder on a disk with less than 3 MB free it also tries a real
full disk. [On Windows Server 2025](https://github.com/Ultrarr/win98rw/actions/runs/51666624176)
all of it passed on NTFS and on FAT32, with 1 MB free for a 3 MB file.

### Faulty cables

The whole link was tried in QEMU on 2026-12-25 with a program between
COM1 and the clients that passes bytes at the line's speed and loses,
doubles or damages 62-byte USB packets, or drops everything for a while.
The Pentium MMX build (32 MB) passed: `put` and `get` with up to 2% of the
packets lost and 2% doubled, the cable out for 3 s in a `put` and for 15 s
in a `sync`, the cable plugged in after the start, 57600 baud, a panic,
three breaks, and a sync of the whole system disk. The 486 build (20 MB)
passed all but the last and the late cable. QEMU does not check that both
ends have the same speed, and no real cable was tried.

On Windows Server 2022 both clients moved files through a pair of com0com's
virtual ports, with all wires and with CTS never up. Before this change
`w98link.exe` hung forever without CTS
([the run](https://github.com/Ultrarr/win98rw/actions/runs/51762816758)).

### Serial integration

The `serial` group of `scripts/test-qemu.sh` (also run with `main`): on
`serial.img`, after SERTEST, `W98AGENT /T` runs and `scripts/serpeer.py`
drives it with `w98link.py test`: a 30 KB file there and back with its
CRC, the same file replaced twice after a transfer that broke off, a folder
and the running agent's own EXE refused as targets, a listing, a delete, `SERTEST.EXE` started and its exit code, a
missing program refused, `SERTEST /K` sees the keys K and O and a mouse
move the agent makes, a screenshot, the kernel log, then QUIT. The
`sync-pentium3` run boots a copy of `serial.img` with `W98SYNC /W:20000`
in its AUTOEXEC twice: `w98link.py sync` sends three files the first
time (a test program, a batch file that the AUTOEXEC then calls, a
random file in a new folder) and none the second; the random file on
the disk must match. It replaces a read-only one, next to a `W98LINK.TMP`
and a `W98LINK.000` of earlier syncs. The
C# tool was checked by hand against QEMU's TCP serial port under Mono
(`mcs -langversion:5`).
