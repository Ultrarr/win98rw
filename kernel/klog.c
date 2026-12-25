/* SPDX-License-Identifier: GPL-2.0-or-later
 * The kernel's log in a file: C:\W98RW.LOG (docs/TESTING.md, "The kernel
 * log"). On a laptop without a serial port or a USB serial adapter the
 * log is otherwise lost; this file is read after the machine stops, on
 * the machine itself or with the CF/SD card in another computer.
 *
 * The file is made when the kernel starts (after kfs_init), 256 KiB
 * long, its clusters allocated at once and filled with spaces, read-only
 * (no program writes to it or cuts it short) and open for good (nobody
 * deletes or renames it; a volume lock is not held up by it, as by the
 * swap file). The log of the previous start becomes C:\W98RW.OLD, so a
 * crash's log is still there after the machine is started again.
 *
 * What goes in: the kernel's log ring (console.c) from its start, lines
 * ending in CR LF, followed by a line "----- end of log -----" and the
 * spaces of the rest of the file. When the file is full the log goes on
 * from a quarter of it (the start of the boot stays): the newest line
 * is then the one before the end marker, and what follows the marker is
 * older.
 *
 * When it is written:
 *  - every LOG_MS (2 s) when there is something new, through the disk
 *    cache, by the timer (vm_irq0, where the file system may be used); the
 *    cache writes it out a second later (kfs_timer), so a program that
 *    reads the file sees the same text. Interrupts are off there, so a long
 *    piece of new text goes in parts, one a tick: 6 KiB at once took 5 ms
 *    of a 486, 90 samples of the PC speaker;
 *  - when the desktop ends (dpmi.c, before the file system's last flush)
 *    and before a restart (the vendor API's 456h, from ExitWindowsEx);
 *  - on a panic: the sectors written last (KEEP of them), which the disk
 *    may not have yet, from the disk cache, and the end with the panic's
 *    message, by programmed I/O with interrupts off (ata_panic_write).
 *
 * Only on C: of one of the kernel's ATA disks. SET W98RW_LOGFILE=OFF
 * (or the switch "Kernel log file" in the control panel's win98rw
 * settings) turns it off. */
#include "kernel.h"
#include "kfs.h"
#include "ifs.h"
#include "../common/vendor/serial.h"

u32 con_ring_copy(u32 *pos, char *buf, u32 n);  /* console.c */
u32 con_ring_end(void);

#define LOG_PATH "C:\\W98RW.LOG"
#define OLD_PATH "C:\\W98RW.OLD"
#define LOG_BYTES (256 * 1024)      /* our choice: a boot is 10 to 30 KiB */
#define NSEC (LOG_BYTES / 512)
#define WRAP (NSEC / 4)             /* where a full file goes on */
#define KEEP 32                     /* sectors (16 KiB) that a panic looks for in the cache */
#define LOG_MS 2000
#define LOG_MUCH 8192               /* half the ring (RING_KEPT): so much new text does not wait for LOG_MS */
#define PART 512                    /* bytes of new text a tick, and a 16th of what waits */
#define MAX_EXT 64

static const char end_mark[] = "\r\n----- end of log -----\r\n";

static int on, in_panic;
static u32 dev, vol;
static struct swext ext[MAX_EXT];
static u32 next;
static u32 rpos;                    /* the ring's position read up to */
static u32 sec;                     /* the file sector being filled */
static u8 cur[512];
static u32 fill;
static u32 kept[KEEP];              /* the last full sectors, + 1; 0: none */
static u32 last_ms;
static u8 more;                     /* the timer has not written all of it yet */

static u32 lba_of(u32 fsec)
{
    const struct swext *e = swext_at(ext, next, fsec);
    return fsec - e->fsec < e->n ? e->lba + (fsec - e->fsec) : 0;
}

static void put_sector(u32 fsec, const u8 *data, int panic)
{
    u32 lba = lba_of(fsec);
    if (!lba)
        return;
    if (panic)
        ata_panic_write(dev, lba, 1, data);
    else
        bc_write(dev, lba, 1, data);
}

static void put(char c, int panic)
{
    cur[fill++] = (u8)c;
    if (fill < sizeof cur)
        return;
    kept[sec % KEEP] = panic ? 0 : sec + 1;
    put_sector(sec, cur, panic);
    fill = 0;
    if (++sec == NSEC)
        sec = WRAP;
}

static void puts_(const char *s, int panic)
{
    for (; *s; s++)
        put(*s, panic);
}

static void put_num(u32 v, int panic)
{
    char d[12];
    int i = 0;
    do d[i++] = (char)('0' + v % 10); while ((v /= 10) != 0);
    while (i)
        put(d[--i], panic);
}

/* the ring's new text, about `most` bytes of it, into the file's sectors
 * (full ones written) */
static void take(int panic, u32 most)
{
    char buf[256];
    for (u32 end = rpos + most; (int)(end - rpos) > 0;) {
        u32 was = rpos, n = con_ring_copy(&rpos, buf, sizeof buf);
        if (rpos - n != was) {
            puts_("\r\n[", panic);
            put_num(rpos - n - was, panic);
            puts_(" bytes of the log lost]\r\n", panic);
        }
        if (!n)
            break;
        for (u32 i = 0; i < n; i++) {
            if (buf[i] == '\n' && !(fill ? cur[fill - 1] == '\r' : 0))
                put('\r', panic);
            put(buf[i], panic);
        }
    }
}

/* A snapshot ends with the complete marker, even when it crosses a
 * sector boundary. Keep the live cursor and the panic history on the
 * text so the next write replaces the marker. */
static void write_tail(int panic)
{
    static u8 out[1024];
    u32 n = fill, size = 512;
    const char *m = end_mark;
    if (n + sizeof end_mark - 1 > 512) {
        if (sec + 1 < NSEC)
            size = 1024;             /* reserve the leading CR LF even if this line just ended */
        else
            n = 512 - (sizeof end_mark - 1);  /* shorten only this snapshot at the physical end */
    }
    if (!n || cur[n - 1] == '\n')
        m += 2;
    memcpy(out, cur, n);
    while (*m)
        out[n++] = (u8)*m++;
    memset(out + n, ' ', size - n);
    put_sector(sec, out, panic);
    if (size > 512)
        put_sector(sec + 1, out + 512, panic);   /* may be in another extent */
}

#define ALL 0x40000000u             /* more than the ring holds */

static void write_now(u32 most)
{
    take(0, most);
    write_tail(0);
    more = rpos != con_ring_end();
    last_ms = vtd_ms();
}

INIT void klog_init(void)
{
    if (setting_off_or_zero(vmm_getenv("W98RW_LOGFILE"))) {
        kprintf("klog: no log file (W98RW_LOGFILE)\n");
        return;
    }
    if (!kfs_ata_drive(2)) {
        kprintf("klog: C: is not on a kernel ATA disk: no log file\n");
        return;
    }
    u32 t0 = vtd_ms();
    /* the previous start's log is kept once */
    kfs_lfn_setattr(OLD_PATH, A_ARC);
    kfs_lfn_delete(OLD_PATH);
    if (!kfs_lfn_setattr(LOG_PATH, A_ARC))
        kfs_lfn_rename(LOG_PATH, OLD_PATH, NULL);
    kfs_lfn_delete(LOG_PATH);       /* when it could not be renamed */
    int k = kfs_fixedfile(LOG_PATH, A_RO | A_ARC, LOG_BYTES, &dev, &vol, ext, MAX_EXT, &next);
    if (k) {
        kprintf("klog: %s cannot be made (error %u)\n", LOG_PATH, k);
        return;
    }
    /* spaces in all of it: what the clusters held before is not shown */
    static u8 blank[KEEP * 512] INITBSS;
    memset(blank, ' ', sizeof blank);
    for (u32 i = 0; i < next; i++)
        for (u32 s = 0; s < ext[i].n; s += KEEP) {
            u32 n = ext[i].n - s < KEEP ? ext[i].n - s : KEEP;
            if (ata_rw(dev, ext[i].lba + s, n, blank, 1)) {
                kprintf("klog: %s cannot be written\n", LOG_PATH);
                return;
            }
        }
    on = 1;
    puts_("----- win98rw kernel log -----\r\n", 0);
    write_now(ALL);
    kprintf("klog: %s, %u KiB in %u pieces, %u ms\n", LOG_PATH, LOG_BYTES / 1024, next, vtd_ms() - t0);
}

/* vm_irq0: what is new, every LOG_MS, in parts */
void klog_timer(void)
{
    if (!on || (!more && vtd_ms_seen() - last_ms < LOG_MS && con_ring_end() - rpos < LOG_MUCH) || rpos == con_ring_end() ||
        !kfs_vol_ours(vol) || bc_busy())
        return;
    write_now(PART + (con_ring_end() - rpos) / 16);
}

/* the desktop ends, or the machine restarts: all of it now (the caller
 * then writes the cache out) */
void klog_sync(void)
{
    if (on && kfs_vol_ours(vol) && !bc_busy())
        write_now(ALL);
}

/* the file has the log so far, the console's ring need not */
int klog_on(void) { return on; }

/* panic(): interrupts are off, the disk may be in the middle of anything */
void klog_panic(void)
{
    if (!on || in_panic || !kfs_vol_ours(vol))
        return;
    in_panic = 1;
    for (u32 i = 0; i < KEEP; i++) {        /* oldest first */
        u32 s = kept[(sec + i) % KEEP], lba = s ? lba_of(s - 1) : 0;
        const u8 *data = lba ? bc_panic_find(dev, lba) : NULL;
        if (data)
            ata_panic_write(dev, lba, 1, data);
    }
    take(1, ALL);
    write_tail(1);
}

/* the vendor API's 456h (USER32's ExitWindowsEx before a restart) and
 * 457h (a program's trace line, KERNEL32 with W98RW_TRACE=2) */
void klog_vendor_call(struct regs *r)
{
    if (r->eax == W98RW_KLOG_WRITE) {
        char b[256];
        u32 n = r->ecx < sizeof b - 1 ? r->ecx : sizeof b - 1;
        r->eax = 1;
        if (!mm_user_ok(r->ebx, n, 0))
            return;
        memcpy(b, (const void *)r->ebx, n);
        while (n && (b[n - 1] == '\n' || b[n - 1] == '\r'))
            n--;
        b[n] = 0;
        kprintf("w32: %s\n", b);
        r->eax = 0;
        return;
    }
    klog_sync();
    ifs_flush();
    kfs_flush();
    r->eax = 0;
}
