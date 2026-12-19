# win98rw

A clean-room Windows 95/98-compatible OS for 486 through Pentium III.
Run commands from this repository's root. Start with the closest module
guide, the affected symbol and its test. Search with `git grep` or `rg`
in those paths. Expand to callers and shared headers when needed.

- Boot starts in `loader/` and enters `kernel/`. `w32/w32run.asm` starts
  KERNEL32. `w32/` holds the Win32 DLLs, `w16/` the Win16 host and `ntkern/`
  the WDM layer. The desktop and programs live in `shell/`, `apps/` and `tools/`.
- Choose work in [PLAN.md](docs/PLAN.md#work-order). Open the linked
  task and its evidence. Keep the ID stable and update the task in the
  same PR when the result changes.
- Use the [short index](docs/README.md) for subsystem maps, specifications
  and [tests](docs/structure/tests.md). Follow the [clean-room rules](docs/CLEANROOM.md).
  Write code from specifications, public documentation and observable
  behaviour. Keep Microsoft code and binaries out of the repository.
- Preserve the 486 baseline, calling conventions and fixed DLL bases.
  Keep code comments and commit messages in English. Preserve localised
  resources. Update [documentation at its source](docs/README.md#keeping-the-documentation-current)
  in English, except for the Russian comparison.
- In the [toolchain environment](README.md#building-and-testing), `make help`
  lists focused targets. `make build-NAME` compiles, `make check-NAME` runs
  host checks and `make test-NAME` boots a selected suite. Use `make test`
  for integration. See [CPU and test options](docs/BUILD.md#focused-builds-and-tests).
- For a game, application or hardware check, look for the task ID and
  profile in the optional private [win98helpers lab](docs/TESTING.md#reusing-win98helpers)
  before writing a launcher or preparing another disk. Use `make system-only`
  when just the system disk is needed. Run the smallest matching scenario
  with the current build on a disposable copy.
- Keep generated output in `build/`. Report what ran, which CPU was
  targeted, and any checks that could only be compiled or simulated.
