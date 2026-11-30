# Plan

The original Windows 98 stands on two layers: the VMM32 kernel with its VxD
drivers, and real-mode DOS underneath. win98rw replaces VMM32 first, so real
drivers and games can be used as compatibility tests early.

1. **Test bench and baseline.** Reproducible build in a container and in CI,
   automatic QEMU boot tests, 86Box configurations close to the test laptops.
   Baseline measurements on the reference Windows 98 image (Win98 QuickInstall
   micro + DirectX 8.1, run locally only): boot time, free RAM, game FPS.
2. **VMM32 replacement.** Boot through FreeDOS, protected mode, memory
   manager, scheduler, V86 for DOS tasks, LE loader for VxD and the VMM
   services they call. Goal: DOS games in a DOS box under our kernel, sound
   through the original Sound Blaster VxDs.
3. **Win32/Win16 layer.** Debug against original system DLLs from a local,
   licensed install first, then replace them one by one with code based on
   Wine/ReactOS, slimmed down for the 486. Goal: DirectX 5 to 7 games.
4. **Real hardware and speed.** Bring-up on the laptops, hardware-specific
   drivers, profiling and comparison with the step 1 baseline.

## Progress

### Step 1

- [x] Container toolchain, Makefile, CI with image artifacts
- [x] Pinned FreeDOS base from freedos-libretto
- [x] Stage 0 loader: CPU detection, A20, protected mode round trip
- [x] 86Box profiles for the core laptops (`86box/`)
- [x] Baseline measurements on the reference Windows 98 image (`docs/BASELINE.md`)

### Step 2

- [x] Loader reads `W98RW.SYS` and starts it at 1 MiB (like WIN.COM and VMM32)
- [x] Higher-half kernel at 0xC0100000, GDT/TSS/IDT, PIC remap, frame allocator, paging
- [x] DOS continues in VM 1 (V86 mode): INT n and hardware IRQs reflected through the IVT
- [x] Calls from V86 code into the kernel (ARPL stubs in the resident loader)
- [x] Virtual PIC: DOS may move the IRQ vector base; the real PIC stays put
- [x] XMS 3.0 driver in the kernel (EMB alloc/move/lock, HMA, virtual A20)
- [x] Virtual timer (VTD) and DMA (VDMAD); every VM's timer runs in real
      time (a VM that is not running collects its ticks), and each VM's BIOS
      tick count is its own
- [x] Several VMs, scheduler, DOS boxes (`NEWVM`, Ctrl+Alt+F1..F8)
- [x] DPMI 0.9 host for DOS extenders (single client; an Open Watcom DOS/4GW program runs)
- [ ] VCPI, several DPMI clients, DPMI in VMs other than VM 1 (needs IOPL 0
      clients so their port I/O can be virtualised)
- [ ] Graphics-mode VMs in the background (full VGA state save, VDD)

### Step 3

- [x] PICs at vector 50h as in 9x (INT 20h is the VxD call), interrupt frame
      laid out as the VMM's Client_Reg_Struc
- [x] LE loader for VxDs (internal fixups, entry table, DDB), loaded by
      `W98RW file.VXD`; `tools/mkvxd.py` builds our own VxDs from ELF
- [x] INT 20h dynalinks (VMMCall/VxDCall/VxDJmp patched in place), VMM
      service table with the Windows 98 numbering; unknown services are
      logged by name and return CF set
- [x] VM control blocks with High_Linear and Client_Pointer, init and VM
      messages (Sys_Critical_Init .. Sys_VM_Init, Create_VM .. Destroy_VM),
      Hook_V86_Int_Chain, Install_IO_Handler, heap, _PageAllocate, V86 API
      (INT 2Fh AX=1684h); TESTVXD/VXDTEST in CI
- [x] Nested V86 execution (Begin/End_Nest_Exec, Exec_Int, Resume_Exec,
      Save/Restore_Client_State), Exec_VxD_Int with flat pointers for the
      INT 21h file functions, V86 callbacks, lists, mutexes, thread handles,
      system time, paths, environment, an empty registry; LE files with
      512-byte pages
- [x] `scripts/vxd-survey.sh DIR`: boots each VxD of a local Windows 98
      install on its own. With the 71 VxDs of the reference image: 48 run,
      13 need other VxDs, 9 crash (CONFIGMG, IFSMGR, NTKERN, VCACHE, VPICD,
      VMCPD, VMOUSE, QEMMFIX, VRTWD)
- [x] VPICD (device 3) and VDMAD (device 4) built into the kernel, on top
      of vpic.c/vdmad.c: Virtualize_IRQ with Hw_Int/Virt_Int/EOI/Mask_Change/
      IRET procs, Set/Clear_Int_Request, Phys_EOI, auto and forced masking,
      virtual EOIs from the VM; Virtualize_Channel with a callback on mask
      changes, virtual and physical state, Lock_DMA_Region, a 64 KiB buffer
      below 16 MiB. The Windows 98 VPICD.VXD/VDMAD.VXD are not loaded.
      Tested with IRQ 8 (RTC) in VXDTEST.
- [x] V86 breakpoints, PM callbacks (host stubs), Get/Set_PM_Int_Vector,
      Hook_Device_Service, thread data slots, fault hook stubs: VMOUSE, VMCPD
      and QEMMFIX now start. Survey: 51 run, 14 fail init, 5 crash
      (CONFIGMG, IFSMGR, NTKERN, VCACHE, VRTWD)
- [ ] Real drivers on top of them (Sound Blaster first); VxD sets loaded
      together
- [ ] Rare VMTEST hang on Pentium III (about 1 in 50 boots): a VM loops
      inside SeaBIOS's stack switch (F000:D3D2, IF=0)
- [ ] Profile (SYSTEM.INI), events, semaphores, timeouts, real-mode init,
      a larger global V86 data pool (NDIS2SUP and RMM want 4-8 KiB)
- [ ] Selectors as in 9x (flat code 28h, flat data 30h) if VxDs depend on them
- [ ] PM API entry points and Client_Reg_Struc segments for DPMI clients
