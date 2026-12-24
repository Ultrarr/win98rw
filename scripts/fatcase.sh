# Sourced by fatvol.sh and volswap.sh, which take LOGDIR [CPU] [RAM] [CASE...].
#
# A CASE is FAT-DRIVER: 12, 16 or 32, and kfs (the kernel's own file
# system) or fsd (the FAT file system driver through IFSMgr and IOS).
# With VFAT=path/of/VFAT.VXD the fsd cases use Windows 98's driver, and
# with IOSUBSYS="files" the disk drivers named (docs/cleanroom/fatfsd.md).
# B is the build to test.
root=$(cd -- "$(dirname -- "$0")/.." && pwd)
source "$root/scripts/cpu.sh"
source "$root/scripts/guest.sh"
logs=$1 cpu=${2:-pentium,mmx=on} ram=${3:-32}
shift $(( $# < 3 ? $# : 3 ))
cases=("$@")
mkdir -p "$logs"

# The boot disk $c in $dir with the tests; $vxd is what W98RW loads for the case
case_disk() { # DRIVER FILE...
    c=$dir/boot.img vxd=
    cp "$b/usb.img" "$c"
    [[ $1 == fsd && -n ${VFAT:-} ]] && { mcopy -o -i "$c@@32256" "$VFAT" ::/VFAT.VXD; vxd=' VFAT.VXD'; }
    fsd=()
    [[ $1 == kfs ]] || fsd=('SET W98RW_FATFSD=D')
    shift
    mcopy -o -i "$c@@32256" "$@" ::/
    if [[ -n ${IOSUBSYS:-} ]]; then
        mmd -D s -i "$c@@32256" ::/SYSTEM ::/SYSTEM/IOSUBSYS < /dev/null || true
        # shellcheck disable=SC2086
        mcopy -o -i "$c@@32256" $IOSUBSYS ::/SYSTEM/IOSUBSYS/
    fi
}
case_autoexec() { # COMMAND...
    printf '%s\r\n' '@ECHO OFF' "${fsd[@]}" "W98RW /T$vxd" "$@" DONE > "$dir/AUTOEXEC.BAT"
    mcopy -o -i "$c@@32256" "$dir/AUTOEXEC.BAT" ::/
}

# run_case FAT DRIVER for each, in a folder $dir of its own, up to four at
# once. A line per case; false if one failed.
run_cases() { # NAME DEFAULT...
    local name=$1 pids=() bad=0 i
    shift
    (( ${#cases[@]} )) || cases=("$@")
    for i in "${!cases[@]}"; do
        (( i < 4 )) || wait "${pids[i - 4]}" || true
        (
            set -e
            dir=$(mktemp -d "$logs/$name.XXXXXX")
            trap 'rm -rf "$dir"' EXIT
            run_case "${cases[i]%-*}" "${cases[i]#*-}"
        ) &
        pids+=($!)
    done
    for i in "${!cases[@]}"; do
        if wait "${pids[i]}"; then
            echo "$name: FAT${cases[i]} passed"
        else
            echo "$name: FAT${cases[i]} FAILED"; bad=1
        fi
    done
    return $bad
}
