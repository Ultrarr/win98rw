# Kernel

- Follow `entry.asm` → `main.c` for boot and `isr.asm` → `cpu.c` for traps.
  Check register and descriptor layouts against `kernel.h` and the assembly.
- `dpmi.c` owns the DPMI host and trap dispatcher. Its private `dpmi/*.inc`
  files share static state. Start with `int31.inc` for INT 31h, `v86.inc`
  for client frames, `memory.inc` for blocks, `threads.inc` for scheduling,
  `vendor.inc` for process calls and `faults.inc` for exceptions.
- Keep vendor register contracts in sync with KERNEL32. See the
  [kernel map](../docs/structure/kernel.md) and [address space](../docs/STRUCTURE.md#address-space).
- `make build-kernel build-dpmi`, `make check-kernel`. Boot `make test-kernel`
  or `make test-dpmi`. For process or thread changes also run `make test-kernel32`.
  Use `make test-serial` for the [serial port and restarts](../docs/SERIAL.md#tests)
  and `make test TEST_GROUPS=usb` for USB.
- Mark what only runs until VM 1 starts `INIT`, rare code `COLD` and big tables
  that many machines do not use `LAZY`: see [Memory](../docs/structure/kernel.md#memory).
  The build stops when code that stays uses something that is freed.
