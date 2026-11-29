# win98rw

An open, compilable operating system aiming at binary compatibility with
Windows 95/98 applications and drivers (including VxD), while using less CPU
and RAM than the original. Targets: 486 to Pentium III class PCs (Intel, AMD,
Transmeta), tested on a collection of retro laptops.

Status: **step 2, kernel boots and runs DOS in V86 mode.** `W98RW.COM`
starts from DOS like WIN.COM, loads the kernel `W98RW.SYS` to 1 MiB and
jumps to it. The kernel sets up paging (kernel at 0xC0100000, as in 9x),
interrupts and memory management, then lets DOS continue inside VM 1 in
virtual 8086 mode, reflecting software interrupts and hardware IRQs. The
kernel also provides XMS 3.0 (no HIMEM.SYS needed) and a virtual PIC.
Windows 98 reference measurements: [docs/BASELINE.md](docs/BASELINE.md).

## Build and test

Nothing needs to be installed on your own computer except Docker:

    docker build -t win98rw-tools .
    docker run --rm -v "$PWD:/src" -w /src win98rw-tools make test

`make test` builds the pinned FreeDOS kernel from
[freedos-libretto](https://github.com/RabbitRu/freedos-libretto), assembles
the loader and the kernel, makes two boot floppies in `build/` and boots `test.img` in QEMU as
a 486/20 MiB, Pentium MMX/32 MiB and Pentium III/64 MiB machine.

GitHub Actions does the same on every push and uploads the images as the
`win98rw-images` artifact. See [docs/TESTING.md](docs/TESTING.md) for manual
testing in 86Box and on real hardware.

## Layout

| Path | Contents |
| --- | --- |
| `loader/` | DOS loader (`W98RW.COM`), NASM |
| `kernel/` | Kernel (`W98RW.SYS`): C and NASM, GCC for i486 |
| `tests/` | DOS test programs run in QEMU (V86, XMS, PIC) |
| `tools/w32probe/` | Win32 probe for memory and boot measurements |
| `scripts/` | FreeDOS base, image creation, QEMU tests, host packages |
| `docs/PLAN.md` | Project plan and progress |
| `docs/BASELINE.md` | Windows 98 reference measurements |
| `docs/HARDWARE.md` | Test laptops and target tiers |
| `docs/TESTING.md` | Manual test guide |

## License

GPL-2.0-or-later (see `LICENSE`). Code reused from FreeDOS, Wine or ReactOS
keeps its original notices. No Microsoft files are stored in this repository
or published in CI artifacts; a Windows 98 installation is used only locally,
as a reference for measurements.
