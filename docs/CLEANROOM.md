# Clean-room rules

win98rw is compatible with Windows 98 drivers and programs, but it must
not contain anything copied or derived from Microsoft code.

The work is split in two. A **specification** says in plain words how a
Windows component behaves; whoever writes it may read anything. The
**code** is written from specifications and public documentation only,
and nobody who writes code disassembles the original.

## Writing code

Code may be written from:

- The specifications in `docs/cleanroom/`.
- Microsoft's published documentation: the Windows 95/98 DDK and SDK
  (manuals, headers such as `vmm.inc` and `vxdldr.inc`, samples), MSDN
  articles, Knowledge Base articles.
- Other public documentation: Ralf Brown's Interrupt List, books such as
  "Systems Programming for Windows 95" and "Writing Windows VxDs and
  Device Drivers", open source projects under a compatible license.
- Observed behaviour: running a Windows 98 driver or program under our
  kernel or in an emulator and looking at what it does from the outside:
  which services it links to (`W98RW_TRACE`-style logs), what it calls,
  with which arguments, what it returns, what it prints, where it faults.
- Formats of data files: a file that Windows or a program writes as data
  (the registry hives `SYSTEM.DAT`/`USER.DAT`, `.INI`, `.REG`, `.INF`,
  fonts, resources) may be examined, and our reader and writer may be
  checked against real files. The format should be cited from a public
  description where one exists. The files themselves are not committed.

Not allowed when writing code:

- Disassembling or decompiling any Microsoft executable code (VxDs,
  VMM32.VXD, IO.SYS, DLLs, EXEs), or dumping it to study it.
- Writing offsets, constants or behaviour into the code that could only
  have been learned that way.
- Committing Microsoft binaries, or extracts of them, to this repository.

## Fault reports

When a program or driver faults, the kernel prints the usual fault
report: the registers, the top of the stack and the few code bytes at
the fault address. This is the standard behaviour of a fault handler,
not disassembly, and it stays on for every module, Microsoft's included.
The report is used to see where and why something faulted; the code
bytes in it are not decoded to learn how a Microsoft component works.

## When the behaviour of the original is needed

Sometimes the documentation does not say enough and we need to know how a
Windows component behaves. Then the work is split between two people (or
two Claude sessions):

1. A **describer** writes a specification in plain words: what the
   services do, their inputs, outputs and errors, the order of calls,
   what the drivers expect. The describer may use any material:
   documentation, copyrighted source code, headers, observation,
   anything else. The specification itself contains no code copied from
   the original. It goes into `docs/cleanroom/` and names its sources.
2. A separate **implementer** writes the code from the specification and
   the current tree only, without the original and without the
   describer's material. Questions go back to the describer through the
   specification.
3. Behaviour that no source prescribes, and that we decide ourselves, is
   marked "our choice" in the specification.
4. The pull request says which specification the code follows.
