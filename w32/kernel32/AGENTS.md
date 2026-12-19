# KERNEL32

`pe.c` loads images. Check `proc.c` and `thread.c` for lifetime and
scheduling, `mem.c` and `mapping.c` for allocations, `exc.c` for exceptions
and `thunk16.c` for Win16 transitions. Vendor calls use the kernel's
`dpmi.c` and `dpmi/vendor.inc`. Check `kernel32.def` for names and ordinals.
Regenerate `stubtab.c` with `tools/w32stubs.py`.

Use `make build-kernel32` and `make test-kernel32` (W32TEST, CONTEST and DBGTEST).
For address-space changes see the [manual checks](../../docs/testing/win32.md)
and run `make test-dpmi` too.
