# Part of "main" and "system" (scripts/test-qemu.sh): WININIT, FM, FAT on other
# disks, and file system drivers.

# WININIT.EXE from FDCONFIG.SYS (docs/cleanroom/wininit.md): a small disk
# whose WININIT.INI replaces, deletes and leaves files, started once; then
# the files are looked at from outside. It ends itself after the message
# about what could not be done has waited 10 s for a key.
wininit_run() (
    dir=$(mktemp -d "$logs/wininit.XXXXXX") || exit 1
    trap 'rm -rf "$dir"' EXIT
    log=$logs/wininit-pentium3.log ok=1
    t=$dir/disk/T img=$dir/disk.img i=$dir/disk.img@@32256
    mkdir -p "$dir/disk/WINDOWS" "$t/DIR" "$t/GONE/SUB"
    cp "$b/WININIT.EXE" "$b/W98RW.COM" "$b/W98RW.SYS" "$dir/disk/WINDOWS/"
    cp "$b/DONE.COM" "$dir/disk/"
    for f in A B C D E F G H I J K L; do echo "old $f" > "$t/$f.OLD"; echo "new $f" > "$t/$f.NEW"; done
    echo x > "$t/DIR/KEEP.TXT"; echo x > "$t/GONE/RO.TXT"; echo x > "$t/GONE/SUB/Long file name.txt"
    printf '%s\r\n' '; comment' '[other]' 'NUL=C:\T\L.OLD' '[ReName]' \
        'C:\T\A.OLD=C:\T\A.NEW' 'NUL=C:\T\B.OLD' 'NUL=C:\T\B.NEW' 'nul=c:\t\none.txt' \
        'C:\T\C.OLD=C:\T\MISSING.NEW' 'C:\T\DIR\D.TXT = C:\T\D.NEW' 'C:\T\E.OLD=C:\T\E.NEW' \
        'NUL=C:\T\F.OLD' 'C:\T\F.OLD=C:\T\F.NEW' 'NUL=C:\T\DIR' 'DIRNUL=C:\T\GONE' \
        'C:\T\NODIR\X.TXT=C:\T\G.NEW' 'C:\T\H.OLD=D:\H.NEW' ';NUL=C:\T\H.OLD' \
        'NUL=C:\T\LongFileName.txt' '' 'NUL=C:\T\I.OLD' '[rename]' 'NUL=C:\T\J.OLD' > "$dir/disk/WINDOWS/WININIT.INI"
    echo long > "$t/LongFileName.txt"
    echo old > "$dir/disk/WINDOWS/WININIT.BAK"
    printf 'FILES=20\r\nLASTDRIVE=Z\r\nINSTALL=C:\\WINDOWS\\WININIT.EXE\r\nINSTALL=C:\\WINDOWS\\W98RW.COM\r\nSHELL=C:\\COMMAND.COM C:\\ /E:512 /P=C:\\AUTOEXEC.BAT\r\n' > "$dir/disk/FDCONFIG.SYS"
    # the system disk's AUTOEXEC.BAT without a desktop, and the files that
    # InstallShield 5 leaves for its folders
    sed 's/^C:.*SHELL\.EXE$/C:\\DONE/; s/$/\r/' "$root/scripts/autoexec.bat" > "$dir/disk/AUTOEXEC.BAT"
    mkdir -p "$t/_ISTMP1.DIR/_ISTMP0.DIR"
    printf '%s\r\n' '@C:\WINDOWS\tmpcpyis.bat' > "$dir/disk/WINDOWS/WINSTART.BAT"
    printf '%s\r\n' '@rd C:\T\_ISTMP1.DIR\_ISTMP0.DIR' '@rd C:\T\_ISTMP1.DIR' \
        '@if exist C:\WINDOWS\winstart.bat del C:\WINDOWS\winstart.bat ' '@C:\WINDOWS\tmpdelis.bat' > "$dir/disk/WINDOWS/TMPCPYIS.BAT"
    printf '%s\r\n' '@if exist C:\WINDOWS\tmpcpyis.bat del C:\WINDOWS\tmpcpyis.bat' \
        '@if exist C:\WINDOWS\winstart.bat C:\WINDOWS\winstart.bat' > "$dir/disk/WINDOWS/TMPDELIS.BAT"
    mkdisk_from "$img" "$dir/disk" WININIT >/dev/null || exit 1
    mattrib +r +h +s -i "$i" ::/T/E.OLD ::/T/GONE/RO.TXT
    boot 90 pentium3 64 "$log" -drive "$ide,file=$img"
    rc=$?
    [[ $rc -eq 1 ]] || miss "qemu exit $rc"
    is() { [[ $(mtype -i "$i" "::/$1" 2>/dev/null) == "$2" ]] || miss "$1 is not '$2'"; }
    gone() { for f; do ! mdir -b -i "$i" "::/$f" >/dev/null 2>&1 || miss "$f is still there"; done; }
    is T/A.OLD 'new A'; is T/C.OLD 'old C'; is T/DIR/D.TXT 'new D'; is T/E.OLD 'new E'; is T/F.OLD 'new F'
    is T/G.NEW 'new G'; is T/H.OLD 'old H'; is T/J.OLD 'old J'; is T/L.OLD 'old L'; is T/DIR/KEEP.TXT x
    is T/LongFileName.txt long
    gone T/A.NEW T/B.OLD T/B.NEW T/D.NEW T/E.NEW T/F.NEW T/I.OLD T/GONE WINDOWS/WININIT.INI \
        T/_ISTMP1.DIR WINDOWS/WINSTART.BAT WINDOWS/TMPCPYIS.BAT
    mtype -i "$i" ::/WINDOWS/WININIT.BAK | cmp -s - "$dir/disk/WINDOWS/WININIT.INI" || miss 'WININIT.BAK is not the file'
    (( ok ))
)
if group main || group wininit; then
    wininit_run; result wininit-pentium3 $(( ! $? ))
fi

# FM's and SHFileOperation's copy and move between C: and a second disk
# (tests/fmtest.c, tests/shftest.c): D: by the
# kernel's file system and by the FAT file system driver. A small disk of its
# own; fsck.fat checks both afterwards. fault: D: is served by faultdisk.py,
# which fails every write while files are replaced; the old ones must be left.
fm_run() ( # kfs|fsd|fault
    dir=$(mktemp -d "$logs/fm.XXXXXX") || exit 1
    trap 'rm -rf "$dir"' EXIT
    log=$logs/fm-$1.log ok=1 set=() arg=
    d=file=$dir/d.img
    mkdir "$dir/disk"
    for f in W98RW.COM W98RW.SYS W32RUN.COM DONE.COM KERNEL32.DLL ADVAPI32.DLL USER32.DLL GDI32.DLL \
        SYS1251.FON SYS1252.FON OEM866.FON OEM437.FON SYSTEM.DAT USER.DAT FMTEST.EXE SHFTEST.EXE; do
        cp "$b/$f" "$dir/disk/" || exit 1
    done
    [[ $1 != fsd ]] || set=('SET W98RW_FATFSD=D')
    [[ $1 != fault ]] || arg=' FAULT'
    printf '%s\r\n' 'FILES=40' 'LASTDRIVE=Z' 'SHELL=C:\COMMAND.COM C:\ /E:512 /P=C:\AUTOEXEC.BAT' > "$dir/disk/FDCONFIG.SYS"
    printf '%s\r\n' '@ECHO OFF' "${set[@]}" 'W98RW /T' "W32RUN FMTEST D:$arg" "W32RUN SHFTEST D:$arg" DONE > "$dir/disk/AUTOEXEC.BAT"
    mkdisk_from "$dir/c.img" "$dir/disk" FMTEST && mkdisk "$dir/d.img" 16 FMDATA || exit 1
    if [[ $1 == fault ]]; then
        python3 "$root/scripts/faultdisk.py" "$dir/d.img" "$dir/nbd" > "$logs/fm-fault-disk.log" & server=$!
        trap 'kill $server 2>/dev/null; rm -rf "$dir"' EXIT
        until [[ -S $dir/nbd ]]; do sleep 0.1; kill -0 $server || exit 1; done
        d=file.driver=nbd,file.server.type=unix,file.server.path=$dir/nbd,werror=report
    fi
    boot 90 pentium3 64 "$log" -drive "$ide,file=$dir/c.img,index=0" -drive "$ide,$d,index=1"
    rc=$?
    [[ $rc -eq 1 ]] || miss "qemu exit $rc"
    has 'FMTEST: PASS' 'SHFTEST: PASS' 'ALL TESTS DONE'
    [[ $1 != fsd ]] || has 'fatfsd: D: FAT16 through IOS'
    [[ $1 != fault ]] || grep -q '^fault: write of' "$logs/fm-fault-disk.log" || miss 'no write failed'
    fat_clean "$dir/c.img" 63 "$dir/part.img" 'C: is clean' || miss 'fsck.fat: C: has errors'
    fat_clean "$dir/d.img" 63 "$dir/part.img" 'D: is clean' || miss 'fsck.fat: D: has errors'
    (( ok ))
)
if group main || group fm; then
    for m in kfs fsd fault; do
        fm_run $m; result "fm-$m" $(( ! $? )) || indent "$logs/fm-$m.log"
    done
fi

# A second FAT16 disk. C: must stay on kfs even when requested.
fatfsd_run() (
    set -e
    dir=$(mktemp -d "$logs/fatfsd.XXXXXX")
    trap 'rm -rf "$dir"' EXIT
    c=$dir/boot.img d=$dir/data.img ok=1
    cp "$b/usb.img" "$c"             # LASTDRIVE=Z
    mkdisk "$d" 64 FATFSD
    mcopy -i "$c@@32256" "$b/FATDOS.COM" "$b/FATW32.EXE" ::/
    printf 'DOS\r\nWin32\r\n' > "$dir/want"
    python3 -c 'import sys; sys.stdout.buffer.write(bytes(65 + i % 23 for i in range(70000)))' > "$dir/big"
    for mode in write read; do
        tests=('FATDOS /T' 'W32RUN FATW32 /T' 'FATDOS /T R')
        [[ $mode == write ]] || tests=('FATDOS /T R' 'W32RUN FATW32 /T R')
        printf '%s\r\n' '@ECHO OFF' 'SET W98RW_FATFSD=Cd' 'W98RW /T' "${tests[@]}" DONE > "$dir/AUTOEXEC.BAT"
        mcopy -o -i "$c@@32256" "$dir/AUTOEXEC.BAT" ::/
        log=$logs/fatfsd-${cpu%%,*}-$mode.log
        rc=0
        boot 60 "$cpu" "$ram" "$log" -drive "$snap,file=$c,index=0" -drive "$ide,file=$d,index=1" || rc=$?
        [[ $rc == 1 ]] || miss "qemu exit $rc"
        has 'kfs: C: is FAT' 'kfs: D: FAT16 on ata1 at sector 63 is left to a file system driver' \
            'ios: D: is the partition of type 6 at sector 63 of disk 1' 'ALL TESTS DONE' 'fatfsd: D: FAT16 through IOS' 'FATDOS: PASS'
        if [[ $mode == write ]]; then has 'FATDOS: CREATED' 'FATW32: PASS'; else has 'FATW32: REMOUNT PASS'; fi
        # Inspect the partition without repairing it or writing through another mount.
        fat_clean "$d" 63 "$dir/part.img" 'D: is clean' || miss 'fsck.fat: D: has errors'
        mdir -i "$dir/part.img" '::/Long Folder' > "$dir/list"
        grep -Fq 'Shared report.txt' "$dir/list"
        grep -Fq 'Shared result.txt' "$dir/list"
        mtype -i "$dir/part.img" '::/Long Folder/Shared report.txt' | cmp - "$dir/want"
        mtype -i "$dir/part.img" ::/LONGFO~1/SHARED~2.TXT | cmp - "$dir/want"
        mtype -i "$dir/part.img" '::/Long Folder/Several clusters.bin' | cmp - "$dir/big"
    done
    (( ok ))
)
second=()
group main && second+=(pentium,mmx=on:32)
group system && second+=(486:20 pentium3:64)
for m in $(machines "${second[@]}"); do
    use "$m"
    key=${cpu%%,*}
    fatfsd_run; result "fatfsd-$key" $(( ! $? )) || cat "$logs/fatfsd-$key-"*.log
    # FAT12 and FAT32 on a second disk, by the kernel's file system and by the
    # FSD: names, aliases, times, a full disk, a second boot, fsck.fat; then
    # the disk of a removable drive changed, with and without open files
    for t in fatvol volswap; do
        B=$b QEMU=$qemu "$root/scripts/$t.sh" "$logs" "$cpu" "$ram"
        result "$t-$key" $(( ! $? )) || tail -n 60 "$logs/$t-$key-"*.log
    done
done

# A file system driver through IFSMgr (ifs.img): IFSTEST.VXD mounts the
# partition of type 7Fh on the second IDE disk (ifs-disk.img), checks
# ring-0 file calls there and on C: (ifs.img) and VCACHE; IFSDOS and IFSW32
# read its files from DOS and Win32. The CD-ROM drive holds cd.iso: the
# kernel's ATAPI driver and ISO 9660 serve it to CDDOS and CDW32; LFNDOS
# uses long file names from DOS (INT 21h AX=71xxh) on C: and the CD, and
# TIMEPRBD the times of open files (AH=57h) on C:
group system && for m in $(machines 486:20 pentium3:64); do
    use "$m"
    # shared: the CD-ROM drive is the system disk's slave, and the partition's
    # disk goes to the other channel
    for layout in '' shared; do
        disk2=1 cdrom=2
        [[ -z $layout ]] || disk2=2 cdrom=1
        log=$logs/ifs-$id$layout.log ok=1
        boot 90 "$cpu" "$ram" "$log" -drive "$snap,file=$b/ifs.img,index=0" -drive "$snap,file=$b/ifs-disk.img,index=$disk2" \
            -drive "$ide,file=$b/cd.iso,index=$cdrom,media=cdrom,readonly=on" -drive "file=$b/floppy.img,format=raw,if=floppy,snapshot=on"
        rc=$?
        has 'is the partition of type 7f' 'IFSTEST: mounted on drive' 'ifs: [D-H]: mounted by the FSD' \
            'vcache: FSD 1 registered' 'IFSTEST: PASS' 'IFSDOS: PASS' 'IFSW32: PASS' 'IFSDOS: ALL RELEASED' \
            'is CD-ROM drive 0' 'isofs: [D-H]: ISO 9660 + Joliet' 'CDDOS: PASS' 'CDW32: PASS' 'LFNDOS: PASS' 'FDDOS: PASS' 'TIMEPROB: PASS' 'ALL TESTS DONE'
        report "ifs-$id$layout" '^(ifs|isofs|IFSTEST|IFSDOS|IFSW32|CDDOS|CDW32|LFNDOS|FDDOS|TIMEPROB): '
    done
done

# The disk and the CD-ROM drive on one channel, both at work at once: every
# file is looked at from outside too, and a drive that does not answer
group system && {
    parts=(slave master silent dos)
    pids=()
    for p in "${parts[@]}"; do B=$b QEMU=$qemu KEEP=$logs "$root/scripts/cdshare.sh" "$p" > "$logs/cdshare-$p.txt" 2>&1 & pids+=($!); done
    for i in "${!parts[@]}"; do
        wait "${pids[i]}"; result "cdshare-${parts[i]}" $(( ! $? )) || cat "$logs/cdshare-${parts[i]}.txt"
    done
}
