# Windows programs started from DOS programs

In a Windows 95 or 98 DOS box, a DOS program may run a Windows program:
the user types its name at the prompt, a batch file names it, or a DOS
setup program runs a Windows helper (Dune Runner's installer runs
`IHLP.EXE` to make its Start menu shortcuts). The program does not run
its DOS stub ("This program cannot be run in DOS mode"): it starts on
the desktop, next to the DOS box. The `START` command does the same for a
program or document by name, and with `/W` waits until it ends. Without the desktop it runs through `W32RUN.COM`. Code:
`kernel/winexec.c`, the window's side in `apps/dosprmpt/dosprmpt.c`,
`START.COM` in `tools/start/start.asm`.

Sources, all public: Ralf Brown's Interrupt List (INT 21h AX=4B00h, the
EXEC parameter block, INT 2Fh AX=1680h), the Windows 95/98 user
documentation of the `START` command (`START /?`: `/M`, `/MAX`, `/R`,
`/W`), the PE and NE file format descriptions (the MZ header's offset of
the new header at 3Ch; "PE\0\0"; the NE header's target operating system
byte at 36h). Points marked "our choice" are not specified there.

## Which programs

- An executable whose MZ header points (doubleword at 3Ch) at a new
  header that is a PE header ("PE\0\0"), or an NE header whose target
  system byte (36h) is 2 (Windows), 4 (Windows/386) or 0 (not given: the
  first Windows programs). An NE file for OS/2 (1) runs its DOS part, as
  on Windows 9x: Borland's 16-bit DPMI programs are such files, with a
  stub that loads `RTM.EXE`. LE/LX files (VxDs, OS/2) run their DOS part.
- In a DOS window of the desktop (a VM the GUI shows) it starts on the
  desktop, as below.
- In VM 1 without the desktop (no protected-mode client there: the DOS
  prompt before the shell starts or after `Shut Down`, MS-DOS mode) it
  runs through `W32RUN.COM`, as if the user had typed `W32RUN` before
  its name (see "Without the desktop"). Windows 98's MS-DOS mode runs the
  DOS stub there (our choice: to run the program is more useful).
- In VM 1 while the desktop is its client (a DOS program the desktop
  started there and waits for) the DOS stub runs (our choice: the desktop
  waits for that program and cannot start another).
- The file is read where the kernel serves the drive (its FAT volumes, a
  file system driver's drive such as a CD-ROM). On a drive DOS serves
  (for example, a [diskette](disk.md#11-diskettes) with `W98RW_FLOPPY=OFF`)
  the program runs as DOS sees it (our choice).

## INT 21h AX=4B00h (load and execute)

DS:DX is the program's path (ASCIZ, relative to the current drive and
folder), ES:BX the parameter block: environment segment (word), command
tail (far pointer: a length byte, the characters, CR), two FCBs.

- The program starts on the desktop with the tail as its arguments (the
  leading blanks dropped) and the DOS program's current folder as its
  current folder.
- The call returns once the program has started: CF clear. Windows 9x
  does not wait for a Windows program a DOS program executes; `START /W`
  is the way to wait. So a batch file that names two Windows programs has
  both running at once, on SE as here (27 December 2026, programs that
  live 15 s). SE lets about 4 s pass between the two starts (2 s for a
  program without a window), win98rw 0.05 s.
  If it cannot start: CF set, AX a DOS error (2 file not found, 3 path not found, 5 access denied, 8 not enough memory, 0Bh
  invalid format).
- A later AH=4Dh (the child's return code) tells nothing about it (our
  choice: DOS keeps its last child's code).
- The same holds for the call made from protected mode by a DPMI client
  (its INT 21h, translated by the host for a 16-bit client, or INT 31h
  AX=0300h), since the call reaches DOS in real mode with real-mode
  pointers.

## Without the desktop

Our design; nothing in Windows 98 does this.

- The EXEC becomes an EXEC of `W32RUN.COM` in the folder of `W98RW.SYS`
  (the Windows folder), with the command tail `program arguments`. A
  16-bit Windows program gets `W16RUN.EXE "program" arguments` (from the
  same folder), as `CreateProcess` runs it. The environment and the FCBs
  are the caller's.
- DOS runs `W32RUN` as any child, so the call returns when the program
  has ended, and AH=4Dh gives its exit code (`W32RUN`'s own codes,
  250-255, when it could not start it). A batch file's next line runs
  after the program, and `ERRORLEVEL` is its exit code.
- The new path, parameter block and tail are put on the caller's stack
  below its stack pointer for the time of the call (with 64 bytes left
  below them); the kernel's V86 stub makes the INT 21h and then gives the
  caller back its DS, DX, ES, BX, stack pointer and flags (CF and AX are
  EXEC's).
- The DOS stub runs instead when `W32RUN.COM` (or `W16RUN.EXE`) is not
  there, when the program's path has a blank, when the tail would be
  longer than 126 characters, or when the caller's stack has no room.

## START

    START [/M | /MAX | /R] [/W] program-or-document [arguments]

The program is found as the desktop's Run box finds it (the current
folder, the PATH, an extension added); a document opens with the program
registered for it. `/M`, `/MAX`, `/R`: the window starts minimized,
maximized, or as it normally is. `/W`: START returns when the program
ends; the program's exit code becomes START's (ERRORLEVEL) (our choice;
Windows 98's START leaves it unspecified). Without `/W`, START returns
when it has started. An error prints a message and ends with code 1.

## How it is done (our design)

The kernel cannot make a Win32 process; the DOS window's program
(DOSPRMPT, in the desktop's Win32 world) does it for the VM it shows.

- The VM asks and waits outside the scheduler, as a VM whose program asks
  for VCPI does: its screen header (INT 2Fh AX=D906h) gets flag 80h. The
  window reads the request (AX=D910h), starts the program
  (`CreateProcess` with the path and tail, or `ShellExecuteEx` for START)
  and answers (AX=D911h: 0 or a DOS error, and the exit code). A VM that
  waited for the program is answered when the process ends.
- An INT 21h instruction of V86 code waits at the instruction, which is
  made again when the VM next runs, and then returns the answer.
- A call that reaches DOS's INT 21h entry with an IRET frame (from a DPMI
  client) has the frame taken off; the VM goes on at a kernel stub that
  makes the INT 21h again (and so waits as above) and then returns where
  the frame pointed.
- START.COM asks with INT 2Fh AX=D912h (DS:SI the command line, CX bit 0
  wait, bits 4-5 the window: 1 minimized, 2 maximized, 3 restored) and
  polls AX=D913h, which fails with AX=8 until the answer is there; it
  waits with INT 2Fh AX=1680h meanwhile.
- A full-screen text-mode VM goes back into its window when it starts a
  Windows program, so the program is seen.

## Not done

- Running a Windows program from a DOS program the desktop runs in VM 1
  (`W98RW_DOSRUN`), or from a DOS VM without a window.
- The `START` options `/D` and `/I` of later Windows versions; `START`
  with no program (a new DOS window).
- INT 2Fh AX=17xxh (the clipboard) is in [dosclip.md](dosclip.md), the
  window title (168Eh) and critical sections
  (1681h/1682h) are described in
  [../DOSRUN.md](../DOSRUN.md#16-bit-clients-and-windows-ms-dos-extensions).
