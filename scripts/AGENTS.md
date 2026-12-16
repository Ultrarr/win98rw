# Build and test scripts

`cpu.sh` maps CPU and output directory for the shell scripts. Keep `B=`
overrides working. `modules.mk` groups existing Makefile outputs.
`mkimages.sh` stages the guest files and sources `test-module.sh` for
a single suite. Keep its commands, prerequisites and expected markers
in sync with the full run in `test-qemu.sh`.

Check changed Bash files with `bash -n` and inspect `make -n` for the
target. For a guest run check both the exit status and the log.
The [CI matrix](../docs/STRUCTURE.md#ci) lists profiles and groups.
