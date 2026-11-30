# Clean-room rules

win98rw is compatible with Windows 98 drivers and programs, but it must
not contain anything copied or derived from Microsoft code.

## What is allowed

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
  The fault address may be logged, but the code around it may not be read.

## What is not allowed

- Disassembling, decompiling or hex-dumping any Microsoft executable code
  (VxDs, VMM32.VXD, IO.SYS, DLLs, EXEs), even a few bytes around a crash.
- Reading tables or data structures out of Microsoft binaries that are not
  in the published documentation.
- Committing Microsoft binaries, or extracts of them, to this repository.
- Writing offsets, constants or behaviour into the code that could only
  have been learned from the above.

## When something is tainted

If code or comments were written by someone (a person or a Claude
session) who had looked at disassembled Microsoft code for that area:

1. Remove that code and every comment, constant and workaround derived
   from it. Delete any local disassembly, dumps and extracted files.
2. A **describer** writes a specification in plain words, from the
   allowed sources only: what the services do, their inputs, outputs and
   errors, the order of calls, what the drivers expect. No code, no
   addresses or offsets inside Microsoft binaries, nothing from
   disassembly. The describer does not copy from the removed code. The
   specification goes into `docs/cleanroom/`.
3. A separate **implementer**, who has not seen the removed code, its
   history or the discussion around it, writes the new code from the
   specification and the current tree only. Questions go back to the
   describer through the specification, not through the old code.
4. The pull request says which specification the code follows.

## History

- 2026-11-30: the first VXDLDR, V86MMGR, semaphore, _GetPhysPageInfo,
  temporary V86 data and INT 2Fh AX=1690h code (PR #12), and the notes on
  what IOS.VXD reads from IO.SYS, were removed: the session that wrote
  them had disassembled small parts of IOS.VXD and VCACHE.VXD while
  debugging. Rewritten from `docs/cleanroom/vxd-services.md`.
