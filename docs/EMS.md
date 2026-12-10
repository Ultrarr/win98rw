# Expanded and upper memory for DOS programs

Windows 98 gives every DOS window expanded memory (EMS) and upper memory
blocks (UMBs, for `LOADHIGH`). win98rw does the same in the kernel
(`kernel/ems.c`, interfaces in [cleanroom/ems.md](cleanroom/ems.md)),
without EMM386: the machine is in protected mode with paging, so any page
of the upper memory area can get RAM of our own in each VM's page table.

## Where it goes

The upper memory area is C0000h–EFFFFh. At start (`ems_init`) the kernel
picks the 4 KiB pages it may use:

- `W98RW_UMB` empty or `AUTO` (default): every page no option ROM covers
  (55AAh signature and its length) and whose bytes all read FFh (nothing
  answers there) or all read 00h (unused RAM: QEMU's SeaBIOS leaves
  CC000h–E6FFFh so, as do boards that keep shadow RAM on there);
- `W98RW_UMB=OFF`: none (no UMBs, and no EMS, which needs a page frame);
- `W98RW_UMB=D000-E6FF,C800-CBFF`: exactly those segment ranges (whole
  pages), for a machine where something sits in a page that reads FFh
  or 00h.

Of those pages the EMS page frame takes 64 KiB, the highest free window on
a 64 KiB boundary, else on a 16 KiB one (`W98RW_EMS=OFF`: no EMS, the
pages go to UMBs). The rest become UMBs. A page frame or UMB page holds
RAM of the VM's own; the physical address behind it is never touched.

**Risk on hardware.** A device that maps memory there only later (a PC
Card window opened by card services, a network card's shared memory
enabled by its DOS driver) reads FFh or 00h at start and would be covered: its
DOS driver then sees our RAM. `W98RW_UMB` with ranges that leave the
device out, or `OFF`, is the way around.

## UMBs

The kernel links the UMBs into DOS's memory chain itself, as `DOS=UMB`
would have done with a UMB provider in `CONFIG.SYS` (the kernel starts
after `CONFIG.SYS`): the last conventional block gives its last paragraph
to a link block that spans the hole up to the first UMB, a link block
spans each hole between runs, and the chain stays unlinked. So `LH`,
`MEM`, INT 21h AX=5801h/5803h and AH=48h work as under DOS. When DOS
already has UMBs (a provider loaded in `CONFIG.SYS`), ours are not added.
XMS function 10h still answers "no UMB": DOS owns them all, as with
HIMEM, EMM386 and `DOS=UMB`.

Each VM has its own: a new VM (`vm_fork`) gets a copy of its parent's
upper memory in frames of its own, so a TSR loaded high in one DOS window
is not in the others, and the link flag (List of Lists + 63h) and the
allocation strategy are instance data, per VM. Code running in a UMB or
the page frame is not "in the BIOS" for the scheduler (`in_bios` in
`kernel/vm.c`): a VM there can be switched out.

## EMS

EMS 4.0 (`INT 67h`, [cleanroom/ems.md](cleanroom/ems.md#functions)): every
VM has its own 64 handles and its own mapping of the four 16 KiB pages of
the page frame. A logical page is four frames taken when it is allocated
(not contiguous: the frame is mapped through the VM's page table), so EMS
comes from the same free memory as XMS and DPMI, keeping 512 KiB back for
the kernel, at most 32 MiB per VM. All of a VM's EMS is freed when it ends
(`ems_vm_gone`, logged); the system VM's lasts as long as win98rw. The
functions for an operating system (59h, 5Bh, 5Dh) answer A4h as under
Windows. VCPI (DEh) is there only for a DOS program that has the machine
to itself, as in MS-DOS mode ([VCPI.md](VCPI.md)); in DOS windows, as under
Windows 98, it is not, so DOS extenders use DPMI there.

Programs find the manager both ways: the `EMMXXXX0` device header at
INT 67h's segment (64 bytes the loader keeps resident, `emm_dev` in
`loader/w98rw.asm`) and the same header in DOS's device chain.

## Tests

`EMSTEST.COM` (`tests/emstest.asm`, main run, also in `C:\TESTS`): the
driver both ways, allocate, map, map several, save and restore, the whole
and the partial map, reallocate, names, move and exchange across pages,
the mappable pages, a UMB through DOS, then a second VM
(INT 2Fh AX=D901h) that must see no handles of ours, its own page frame
mapping and its own copy of the UMB; at the end the pages are free again.
