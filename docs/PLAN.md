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

## Step 1 progress

- [x] Container toolchain, Makefile, CI with image artifacts
- [x] Pinned FreeDOS base from freedos-libretto
- [x] Stage 0 loader: CPU detection, A20, protected mode round trip
- [x] 86Box profiles for the core laptops (`86box/`)
- [ ] Baseline measurements on the reference Windows 98 image
