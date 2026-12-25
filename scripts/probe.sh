# Sourced by the scripts that measure one probe (wndgap.sh, flushgap.sh,
# loadgap.sh, cdpage.sh, diskbg.sh, dosrun-measure.sh), after guest.sh and
# with $b, the build: a copy of build/bench.img in $img ($m for mtools)
# whose desktop starts the probe instead of W32PROBE. $tmp goes at the end,
# with QEMU and the disk servers.
#
#   probe_disk [IMAGE]          the copy
#   $disk                       its -drive. The host does not write the copy out when the
#                               guest sends FLUSH CACHE: that took up to 0.3 s on a busy
#                               host (docs/BENCH.md, "The host behind a flush")
#   probe_room MIB              a new disk with its files and MIB MiB of free room
#   probe_in_shell COMMAND      what [Startup] of SHELL.INI runs
#   probe_autoexec ARGUMENTS [LINE...]  AUTOEXEC.BAT: the LINEs, SET="NAME=VALUE ..."
#                               (W98RW_ switches without the prefix), W98RW and the shell
#   probe_in_win_ini COMMAND    the same on a disk with Windows 98 SE: run= of WIN.INI
#   slow FILE SOCKET [ARG...]   serves FILE by scripts/faultdisk.py (SEEK KIBPS: as slow
#                               as an old drive); slow_drive SOCKET is its -drive
#   probe_lines NAME [PATTERN]  prints the probe's lines (-E, and PATTERN's), with
#                               KEEP=file saves the log; false without "NAME done",
#                               after a panic or the watchdog
export MTOOLS_SKIP_CHECK=1
tmp=$(mktemp -d) || exit 1
pid= servers=()
trap 'kill $pid "${servers[@]}" 2>/dev/null; wait 2>/dev/null; rm -rf "$tmp"' EXIT
img=$tmp/c.img m=$tmp/c.img@@32256 log=$tmp/debug.log
disk=$ide,cache=unsafe,file=$img
machine_cpu=${QCPU:-486} machine_ram=${RAM:-20}

probe_disk() { cp --sparse=always "${1:-$b/bench.img}" "$img" || exit 1; }
probe_room() {
    source "$root/scripts/disk.sh"
    mkdir "$tmp/c" && mcopy -s -n -i "$m" '::/*' "$tmp/c/" && mkdisk_from "$img" "$tmp/c" BENCH "$1" || exit 1
}
put() { mcopy -o -i "$m" "$@" || exit 1; }
probe_in_shell() {
    mtype -i "$m" ::/SHELL.INI | awk -v c="$1" '/^Probe=/ { print "Probe=" c "\r"; next } { print }' > "$tmp/SHELL.INI"
    grep -qF "Probe=$1" "$tmp/SHELL.INI" || { echo "No Probe= in SHELL.INI" >&2; exit 1; }
    put "$tmp/SHELL.INI" ::/
}
probe_autoexec() {
    local s args=$1
    shift
    {
        printf '%s\r\n' '@ECHO OFF' "$@"
        for s in ${SET:-}; do printf 'SET W98RW_%s\r\n' "$s"; done
        printf 'W98RW%s\r\nW32RUN SHELL\r\n' "${args:+ $args}"
    } > "$tmp/AUTOEXEC.BAT"
    put "$tmp/AUTOEXEC.BAT" ::/
}
probe_in_win_ini() {
    mtype -i "$m" ::/WINDOWS/WIN.INI | tr -d '\r' |
        awk -v c="${1//\\/\\\\}" '/^run=/ { next } { print $0 "\r" } /^\[windows\]/ { print "run=" c "\r" }' > "$tmp/WIN.INI"
    put "$tmp/WIN.INI" ::/WINDOWS/WIN.INI
}
slow() {
    local file=$1 socket=$2 server
    shift 2
    rm -f "$socket"
    python3 "$root/scripts/faultdisk.py" "$file" "$socket" "$@" & server=$!
    servers+=($server)
    until [[ -S $socket ]]; do sleep 0.1; kill -0 "$server" || exit 1; done
}
slow_drive() { echo "driver=raw,file.driver=nbd,file.server.type=unix,file.server.path=$1"; }
probe_lines() {
    grep -aE "^$1|watchdog|panic${2:+|$2}" "$log" | tr -d '\r'
    [[ -z ${KEEP:-} ]] || cat "$log" >> "$KEEP"
    grep -aq "^$1 done" "$log" && ! grep -aqE 'panic:|watchdog:' "$log"
}
