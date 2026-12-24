#!/usr/bin/env bash
# Boots the test disks (scripts/mkimages.sh) in QEMU and checks the logs.
# The runs are in scripts/runs/, one file for each group; what they share
# (the machine, the checks, PASS and FAIL) is in scripts/guest.sh.
#
# Each test powers QEMU off on failure, DONE.COM on success. The main run
# writes to a copy of its disk, which fsck.fat checks afterwards; most
# others boot their own disks with snapshot=on (their writes are dropped).
# scripts/qemu-input.py sends keys and mouse events for DOSPRMPT, SHELL and
# DITEST through the monitor; QEMU records what the sound cards play
# (logs/*.wav) and wavcheck.py looks for the tones in it.
#
# Profiles follow the core laptops: 486 with 20 MiB (Libretto 20CT),
# Pentium MMX with 32 MiB (Libretto 70CT), Pentium III class with 64 MiB.
# QEMU=path picks the emulator binary, LOGS=dir the log folder, REPEAT=n
# boots every profile of the main run n times (for rare hangs),
# PROFILES="486 pentium3" limits the profiles (of 486, pentium, pentium3);
# SUMMARY counts the passes. CPU=pmmx or CPU=p2 tests those builds (B=dir,
# scripts/cpu.sh): only on the profiles whose CPU can run them. A wrong
# value of these, or a "main" that no profile is left for, fails at once.
#
# TEST_GROUPS= picks groups of runs (default all): "main" the boot with all
# the tests on each profile, "sound" the other sound chips, the PC speaker,
# recording and native sound drivers, "video" the Cirrus and ATI chip
# drivers and the WDM layer on QEMU's edu device, "system" the system disk
# and a file system driver through IFSMgr, "usb" the USB stack. Parts of
# these alone: "serial", "wininit" and "fm" (of "main"), "setup" (of "system"),
# "sound-native" and "sound-ac97". CI runs the groups in parallel jobs.
set -uo pipefail
repeat=${REPEAT:-1}
groups=" ${TEST_GROUPS:-main sound video system usb} "
group() { [[ $groups == *" $1 "* ]]; }      # one of TEST_GROUPS
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source "$root/scripts/cpu.sh"
source "$root/scripts/disk.sh"
source "$root/scripts/guest.sh"

# What was asked for, before anything boots: a run of its own (WININIT, the
# loader's refusal) must not stand in for a main run that never started
wrong() { echo "FAIL: $*"; exit 1; }
[[ $repeat =~ ^[1-9][0-9]*$ ]] || wrong "REPEAT=$repeat is not a count of 1 or more"
read -ra names <<< "${groups//$'\n'/ }"
for name in "${names[@]}"; do
    [[ $name =~ ^(main|sound|video|system|usb|serial|wininit|fm|setup|sound-native|sound-ac97)$ ]] ||
        wrong "no group $name (TEST_GROUPS=$TEST_GROUPS)"
done
groups=" ${names[*]} "
read -ra names <<< "${profiles//$'\n'/ }"
for name in "${names[@]}"; do
    [[ $name =~ ^(486|pentium|pentium3)$ ]] || wrong "no profile $name (PROFILES=$PROFILES)"
done
profiles="${names[*]}"
main_machines=()
if group main; then
    mapfile -t main_machines < <(machines 486:20 pentium,mmx=on:32 pentium3:64)
    (( ${#main_machines[@]} )) || wrong "no main run: PROFILES=$PROFILES cannot run the $build_cpu build"
fi

"$qemu" --version | head -1
logs=${LOGS:-$b/logs}
mkdir -p "$logs"

# The partition at SECTOR of DISK, copied to PART, checked by fsck.fat
fat_clean() { # DISK SECTOR PART TEXT
    local out
    dd if="$1" of="$3" bs=512 skip="$2" conv=sparse status=none
    if out=$(fsck.fat -n "$3" 2>&1); then
        echo "fsck.fat: $4" >> "$log"
    else
        echo "$out" >> "$log"
        return 1
    fi
}
# The tones (Hz:ms at least) in a recording
tones() { python3 "$root/scripts/wavcheck.py" "$@" >> "$log" 2>&1 || miss "wrong tones in ${1##*/}"; }

for f in main sound video usb serial disks system; do source "$root/scripts/runs/$f.sh"; done
echo "SUMMARY: $summary"
# a group name that matches nothing (or a TEST_GROUPS that lost its value)
# must not pass with nothing run
[[ -z ${summary// /} ]] && { echo "FAIL: no runs (TEST_GROUPS=$groups)"; fail=1; }
# every machine of the main run must have its count, and of all its boots
for m in "${main_machines[@]}"; do
    use "$m"
    [[ "  $summary" == *"  $id "+([0-9])"/$repeat  "* ]] || { echo "FAIL: no result of the main run on $id"; fail=1; }
done
exit $fail
