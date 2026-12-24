# Build and test scripts

`cpu.sh` maps CPU and output directory for the shell scripts. Keep `B=`
overrides working. `modules.mk` lists the files built by `mk/` for each
focused disk. `mkimages.sh` shares boot commands and registry setup with
`test-module.sh`, which stages exactly those files for a single suite.
Keep its commands, prerequisites and expected markers in sync with the full run in `runs/` (`test-qemu.sh`).
`guest.sh` holds the QEMU machine and the log checks (`boot`, `has`,
`times`, `report`): use them for a new run or script.
When adding a focused suite, include it in [Focused CI](../.github/workflows/focused.yml).
For changes to system disk contents, check `make -n system-only` and
`make -n images` against `mksystem.sh` and `mkimages.sh`.

Check changed Bash files with `bash -n` and inspect `make -n` for the
target. For a guest run check both the exit status and the log.
The [CI matrix](../docs/STRUCTURE.md#ci) lists profiles and groups.
