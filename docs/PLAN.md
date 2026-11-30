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
- [x] Virtual timer (VTD) and DMA (VDMAD)
- [x] Several VMs, scheduler, DOS boxes (`NEWVM`, Ctrl+Alt+F1..F8)
- [x] DPMI 0.9 host for DOS extenders (single client; an Open Watcom DOS/4GW program runs)
- [ ] VCPI, several DPMI clients, DPMI in VMs other than VM 1 (needs IOPL 0
      clients so their port I/O can be virtualised)
- [ ] Graphics-mode VMs in the background (full VGA state save, VDD)
