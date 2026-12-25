# The serial port

The kernel drives a 16550-compatible UART (COM1 to COM4) itself
(`kernel/com.c`). It is the link to another computer over a null-modem
cable: the kernel log goes out of it, a panic's message too, and
programs (the test agent, see below) send and receive through it with the
vendor API. A laptop without USB (Libretto 70CT) can then be tested from
another computer with no one at its keyboard: the test agent and the
tools on the other computer are in [W98LINK.md](W98LINK.md).

The code follows the National Semiconductor PC16550D data sheet
(registers, divisor latch, FIFO control, interrupt identification). An
8250 or 16450 also works, one byte per interrupt.

## Which port

| `W98RW_COM` | Port |
|---|---|
| `ON` or unset | the first of COM1 (3F8h, IRQ 4) and COM2 (2F8h, IRQ 3) that passes the loopback test |
| `COM1` to `COM4` | that port (COM3 3E8h IRQ 4, COM4 2E8h IRQ 3), if it passes the loopback test |
| `OFF` | none: the kernel does not touch the ports |

The loopback test sets the modem control register's loop bit and checks
that the modem status register's inputs follow DTR, RTS, OUT1 and OUT2.
A missing port reads FFh and fails it.

The line is `W98RW_COMBAUD` bits per second (115200 by default; 57600,
38400, 19200, 9600), 8 data bits, no parity, one stop bit, with DTR, RTS
and OUT2 on. The receive FIFO interrupts at 8 bytes.

All four settings are on the win98rw settings page of the control panel
(group "Advanced", [SETTINGS.md](SETTINGS.md)).

## Flow control

`W98RW_COMFLOW` sets RTS/CTS:

- `AUTO` (default): the kernel sends while CTS is up, but only once it
  has seen CTS up. Before that it sends regardless, so a cable without
  the RTS and CTS wires, or a far end that never raises RTS, still gets
  every byte.
- `ON`: it always waits for CTS.
- `OFF`: it never does.

Unless the setting is `OFF`, the kernel drops its own RTS while its
receive buffer (16 KiB) is three quarters full and raises it again when
a program has read it down to half.

On the other computer, open the port with RTS/CTS handshaking (PuTTY:
Connection, Serial, Flow control "RTS/CTS"), or at least with RTS on.

## Interrupts and the timer

The port's IRQ is the kernel's when no VxD and no VM owns the line
(`vpicd_kernel_line`, as for the disks' IRQ 14 and 15). Each interrupt
empties the receive FIFO into a ring, reads the line and modem status
and refills the transmit FIFO (16 bytes) from an 8 KiB buffer. The
handler reads the interrupt identification register until nothing is
pending, so the edge-triggered ISA line can rise again. The transmitter
interrupt is enabled only while there is something to send.

When the IRQ is taken, the timer tick does the same work, one FIFO per
tick (slow, but it still works). The tick also feeds the kernel log into
the transmit buffer.

## The kernel log

The kernel log (the ring of `console.c`) goes out of the port from the
timer tick, starting with what the ring still holds of the boot. Lines
end in CR LF, so a plain terminal shows them right. `W98RW_COMLOG=OFF`
keeps the log off the port. A program can stop and restart it with
vendor call 45Bh.

`panic()` sends the transmit buffer, the rest of the log (its last 2 KiB
while a program, such as the test agent, has stopped it) and the panic's
message by polling, with interrupts off, before it writes
`C:\W98RW.LOG` and the screen. If the panic comes before the kernel has
read its settings, it tries COM1 at 115200 baud.

## Restarts

A machine that is tested from another computer must come back by itself.

- **After a panic.** `W98RW_PANICREBOOT=n` (setting "Restart after a
  crash"): the panic's message stays on the screen with a count down for
  n seconds (it is already in `C:\W98RW.LOG` and out of the serial port),
  then the machine restarts. 0 (default): it stays stopped.
- **The watchdog.** A program arms it with vendor 45Bh EBX=5 and the
  number of seconds, and calls it again before they are up; when it does
  not, the timer interrupt restarts the machine. The test agent arms it
  with `W98RW_COMWATCHDOG=n` or `w98link watchdog n` and calls it every
  second ([W98LINK.md](W98LINK.md)). So a hung desktop, a dead agent or
  a DOS program that never gives the machine back ends in a restart. A
  DOS program that runs without the desktop ([VCPI.md](VCPI.md), the
  desktop's image put aside, [DOSRUN.md](DOSRUN.md)) stops the agent too:
  turn the watchdog off (0) before such a test.
- **Breaks.** Three breaks on the line within 3 seconds (the other
  computer holds its TX line at 0 for 300 ms, three times: `w98link
  reset`) restart the machine from the timer interrupt, also when no
  program runs any more. One break alone (a cable pulled out) does
  nothing. A break counts only with 200 ms of silence before and after it:
  a far end that sends at a lower speed than the port's makes breaks in
  the middle of its data. `W98RW_COMBREAK=OFF` turns it off.

A restart of the watchdog or of breaks logs its reason, sends the log out
of the serial ports and writes the end of `C:\W98RW.LOG` as a panic does;
other changes in the disk cache are lost, as with the reset button. The
reset itself: the keyboard controller's reset line (FEh to port 64h),
then the chipset's reset register (CF9h), then a triple fault.

None of this helps when the CPU runs with interrupts off forever: the
laptops have no hardware watchdog.

## DOS programs

The port's eight registers are trapped in every VM. The first DOS
program that touches one (a serial mouse driver, a null-modem game, a
terminal program) gets the port. The kernel logs
`com: VM n uses COMx`, stops using the port, gives its IRQ back and
stops trapping the registers. From then on the program drives the
hardware directly, until the next start.

Windows 98's own serial port stack (VCOMM, SERIAL.VXD) is not part of
win98rw. Win32 programs see no COM ports.

## Vendor API

INT 2Fh AX=168Ah with "W98RW" gives the vendor entry point (`dpmi.c`). Calls by EAX:

| EAX | In | Out |
|---|---|---|
| 458h | | EBX = the port's base (0: no port, or a DOS program has it), ECX = bytes received and not read, EDX = bits: 1 the kernel log goes out, 2 CTS is up, 4 by IRQ, 8 FIFO; ESI = baud, EDI = room in the transmit buffer |
| 459h | ESI = data, ECX = bytes | ECX = bytes taken (as many as the transmit buffer holds, no wait) |
| 45Ah | ESI = buffer, ECX = room | ECX = bytes read (no wait) |
| 45Bh | EBX = 0 / 1 | the kernel log stops going out / goes again from where it stopped |
| 45Bh | EBX = 2 | ECX = interrupts, EDX = line errors (overrun, parity, framing), ESI = bytes received, EDI = bytes sent |
| 45Bh | EBX = 3 | ECX = bytes lost because the receive buffer was full |
| 45Bh | EBX = 5, ECX = seconds | the watchdog armed for that long (0: off); each call starts it again ([Restarts](#restarts)) |
| 45Bh | EBX = 6 | a panic, for the tests (`W98RW /T` only) |
| 45Bh | EBX = 4, EDX = position (0: the oldest), ESI = buffer, ECX = room | the kernel log from there: ECX = bytes, EDX = the next position |
| 45Ch | ESI = scan codes (set 1, E0h prefixes included), ECX = bytes (at most 32) | typed through the keyboard controller (command D2h) as from the keyboard, a byte per timer tick, to the desktop or a DOS program; EAX = 8 when the queue has no room |
| 45Dh | EBX = dx, ECX = dy, EDX = buttons (1 left, 2 right, 4 middle), ESI = wheel | the mouse moves, as from a PS/2 mouse |

EAX = 0 on success, 21 (not ready) without a port, 87 for a bad call or
buffer.

## Tests

Use `make test-serial` to run the serial checks alone. The `serial` and
`main` groups in `scripts/test-qemu.sh` boot `serial.img` on the selected
486/20 MiB and Pentium III/64 MiB profiles compatible with the build.
The [quick PR check](STRUCTURE.md#ci) selects only Pentium MMX and skips
these tests. QEMU's COM1 connects to `scripts/serpeer.py` over a socket.

- `SERTEST /T` (`tests/sertest.c`): the port at 3F8h, by IRQ, with a
  FIFO. Before writing its own line the test waits up to five seconds for
  the transmit counter to cover the boot log, including CR LF conversion.
  It then stops the log and sends 32 KiB. The peer echoes them back and
  SERTEST compares them byte for byte, with no byte lost.
- `SERDOS /T` (`tests/serdos.asm`): a DOS program reads the line status
  and writes a line by polling. The kernel gives the port up.
- `SERTEST /T /G`: the kernel reports no port and refuses to send.
- Restarts, on copies of `serial.img` on the Pentium III profile, each
  of which must reset the machine with its reason in the log and out of
  COM1, although SERTEST has stopped the log there as the agent does:
  `SERTEST /T /W` arms the watchdog for 2 s and stops calling it,
  `SERTEST /T /P` makes a test panic (vendor 45Bh EBX=6, test mode only)
  with `W98RW_PANICREBOOT=1`, `SERTEST /T /B` waits while
  `scripts/serbreak.py` sends four telnet breaks with other bytes next to
  them, which must not count, and then three alone (QEMU's
  `-chardev socket,telnet=on`).

The script checks the debug console and what came out of COM1: the
kernel log from the boot on, SERTEST's line and SERDOS's line.

On real hardware, `W32RUN SERTEST` without `/T` reports the port.
