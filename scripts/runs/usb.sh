# Group "usb" (scripts/test-qemu.sh): the USB stack (docs/USB.md, usb.img).
# QEMU's UHCI (PIIX3) or OHCI controller with a USB mouse, keyboard, flash
# drive and FTDI serial adapter (QEMU puts a hub in front of them when the
# root ports run out). The flash drive is made here: an MBR and a FAT16
# partition with HELLO.TXT; the BIOS gives it a unit and DOS a drive letter,
# which the kernel keeps when it takes the controller. scripts/qemu-input.py
# moves the USB mouse, types on the USB keyboard and pulls the flash drive
# out and puts it back (device_del, device_add: hence -blockdev); the serial
# adapter's far end is scripts/usbser-peer.py (the kernel log comes out of
# it, "PING" goes in). Afterwards fsck.fat checks the flash drive and the
# files USBTEST and DOS wrote are looked for on it.
usb_run() { # NAME CONTROLLER
    local base=${logs:?}/$1 input peer
    local mon=$base.mon sock=$base.ser stick=$base-stick.img ser=$base-serial.txt part=$base-stick-p.img hello=$base-hello.txt
    log=$base.log ok=1
    rm -f "$log" "$mon" "$sock" "$ser" "$stick"
    truncate -s 32M "$stick"
    python3 -c '
import struct, sys
with open(sys.argv[1], "r+b") as f:
    f.seek(446); f.write(struct.pack("<BBBBBBBBII", 0, 0, 0, 0, 6, 0, 0, 0, 2048, 32 * 2048 - 2048))
    f.seek(510); f.write(b"\x55\xaa")' "$stick"
    mkfs.fat -F 16 -n USBSTICK --offset 2048 "$stick" > /dev/null
    printf 'hello from the stick\n' > "$hello"
    mcopy -i "$stick@@1048576" "$hello" ::/HELLO.TXT
    python3 "$root/scripts/qemu-input.py" "$log" "$mon" & input=$!
    python3 "$root/scripts/usbser-peer.py" "$sock" "$ser" & peer=$!
    boot 150 "$cpu" "$ram" "$log" -monitor "unix:$mon,server,nowait" \
        -device "$2,id=hc" -device usb-mouse -device usb-kbd \
        -blockdev "driver=file,filename=$stick,node-name=stickf" -blockdev driver=raw,file=stickf,node-name=st \
        -device usb-storage,drive=st,id=stick \
        -chardev "socket,id=ser,path=$sock,server=on,wait=off" -device usb-serial,chardev=ser -drive "$snap,file=$b/usb.img"
    rc=$?
    wait "$input" "$peer"
    has 'USBTEST: PASS' 'USBTEST: DOS on the flash drive: PASS' 'USBTEST: the stick came back as' \
        'kfs: USB disk 4 is BIOS disk 81' 'ALL TESTS DONE'
    log=$ser has 'usbser: FTDI serial port, the kernel log goes out of it' 'USBTEST: out of the USB serial port'
    fat_clean "$stick" 2048 "$part" 'the flash drive is clean' && mdir -i "$part" ::/DOSDIR/DONE.COM > /dev/null 2>&1 &&
        [[ $(mtype -i "$part" ::/USBTEST.DAT | wc -c) -eq 307200 ]] ||
        miss 'the flash drive has errors or misses USBTEST.DAT or DOSDIR\DONE.COM'
    rm -f "$mon" "$sock" "$stick" "$part" "$hello"
    report "$1" '^(usb|usbhid|usbmsd|usbser): |USBTEST: '
}
if group usb; then
    for m in $(machines 486:20 pentium3:64); do use "$m"; usb_run "usb-uhci-$id" piix3-usb-uhci; done
    for m in $(machines pentium3:64); do use "$m"; usb_run "usb-ohci-$id" pci-ohci; done
fi
