/* SPDX-License-Identifier: GPL-2.0-or-later
 * What DOS programs ask about the kernel's drives past the redirector:
 * INT 21h drive queries, volume locks, sectors by INT 13h, 25h and 26h. */
#include "kernel.h"
#include "kfs.h"
#include "kfsint.h"
#include "ifs.h"

/* ------------------------------------------------- volume locks: DOS takes over */

/* A DOS program that needs a volume to itself (a disk checker, a
 * defragmenter) locks it, as under Windows 98: INT 21h AX=440Dh, CX=084Ah
 * (logical volume, BL drive) or 084Bh (physical disk, BL = 80h + unit),
 * 48xxh the same; 086Ah/086Bh unlock. The first lock is refused while a
 * file of the volume is open. Otherwise everything is written out and
 * the drive goes back to DOS: its CDS stops naming us, its DPB is marked
 * for a fresh look (DOS then reads the boot sector and forgets its
 * buffers of the drive), and sector writes to it pass. DOS reaches the
 * disk through INT 13h, which this cache serves, so the two stay one copy.
 * At the last unlock the kernel takes the volume back once no VM is inside
 * DOS and DOS has no file of the drive open: DOS's changed buffers of the
 * drive go into the cache, all its buffers of the drive are dropped, and
 * the volume is mounted again from its boot sector. */
u32 remounts;                       /* volumes waiting for DOS to let go */

/* DOS's memory, the HMA included whatever the A20 state is */
static u8 *dbyte(u32 lin)
{
    u8 *p = lin >= 0x100000 ? xms_hma_ptr(lin) : NULL;
    return p ? p : (u8 *)V(lin & 0xFFFFF);
}

u32 dget(u32 lin, u32 n)
{
    u32 x = 0;
    for (u32 i = 0; i < n; i++)
        x |= (u32)*dbyte(lin + i) << (8 * i);
    return x;
}

static void dput8(u32 lin, u8 x) { *dbyte(lin) = x; }

u32 lol(void) { return LIN(boot.lol_seg, boot.lol_off); }

/* The first drive parameter block of DOS's chain (the list of lists begins
 * with its address), linear; 0 without DOS */
u32 kfs_dos_dpb(void)
{
    if (!boot.lol_seg)
        return 0;
    u32 p = peek32(V(lol()));
    return LIN(p >> 16, p);
}

void cds_flag(u32 d, int ours)
{
    if (cds_lin && d < ncds)
        vm_inst_mod16(cds_lin + d * 0x58 + 0x43, ours ? 0 : 0x8000, ours ? 0x8000 : 0);
}

/* DOS has a file of drive d open (a local SFT entry in use) */
static int dos_files_open(u32 d)
{
    u32 l = lol(), t = LIN(dget(l + 6, 2), dget(l + 4, 2)), guard = 64;
    while (guard-- && (t & 0xFFFF) != 0xFFFF && t) {
        u32 n = dget(t + 4, 2);
        for (u32 i = 0; i < n && i < 255; i++) {
            u32 e = t + 6 + i * 0x3B, cnt = dget(e, 2), fl = dget(e + 5, 2);
            if (cnt && !(fl & 0x8080) && (fl & 0x3F) == d)
                return 1;
        }
        u32 off = dget(t, 2), seg = dget(t + 2, 2);
        if (off == 0xFFFF)
            break;
        t = LIN(seg, off);
    }
    return 0;
}

/* DOS's buffers of drive d (the chain at 47h of the list of lists, near
 * links in one segment): changed ones into the cache, then all dropped */
static void dos_buffers_out(struct vol *v, u32 d)
{
    static u8 sec[512];
    u32 l = lol(), seg = dget(l + 0x49, 2), first = dget(l + 0x47, 2), off = first, guard = 1024;
    if (!seg && !off)
        return;
    do {
        u32 b = LIN(seg, off);
        if (dget(b + 4, 1) == d) {
            u32 fl = dget(b + 5, 1);
            if ((fl & 0x60) == 0x60) {
                u32 blk = dget(b + 6, 4), copies = 1, step = 0;
                if (fl & 0x02) {
                    copies = dget(b + 10, 1);
                    step = dget(b + 11, 2);
                    if (!step)
                        step = v->fatsz;
                    if (!copies || copies > 2)
                        copies = 1;
                }
                for (u32 i = 0; i < 512; i++)
                    sec[i] = *dbyte(b + 20 + i);
                for (u32 c = 0; c < copies; c++)
                    if (blk + c * step < v->sectors)
                        bc_write(v->dev, v->start + blk + c * step, 1, sec);
            }
            dput8(b + 5, 0);
        }
        off = dget(b, 2);
    } while (off != first && --guard);
}

static void try_remount(void)
{
    if (vm_any_in_dos())
        return;
    for (u32 i = 0; i < nvols; i++) {
        struct vol *v = &vols[i];
        if (!v->remount || dos_files_open(v->drive))
            continue;
        if (disk_is_fd(v->dev)) {   /* perhaps formatted: looked at anew when it is used */
            v->remount = 0;
            remounts--;
            fdc_back(1);
            cds_flag(v->drive, 1);
            continue;
        }
        dos_buffers_out(v, v->drive);
        bc_flush(-1);
        kio_drop_all();
        struct vol keep = *v;
        if (fat_mount(keep.dev, keep.start, keep.sectors, v)) {
            *v = keep;              /* not a FAT volume now: DOS keeps it */
            v->remount = 0;
            remounts--;
            kprintf("kfs: %c: changed under DOS, left with DOS\n", 'A' + keep.drive);
            continue;
        }
        v->drive = keep.drive;
        cds_flag(v->drive, 1);
        remounts--;
    }
}

static void vol_lock(struct vol *v)
{
    if (disk_is_fd(v->dev))
        kfs_fd_leave();
    if (v->locked) {
        if (v->locked < 255)
            v->locked++;
        return;
    }
    if (v->remount) {               /* not taken back yet: DOS has it as it was */
        v->remount = 0;
        remounts--;
        v->locked = 1;
        return;
    }
    flush_all();
    kio_drop_all();                 /* DOS writes the disk past the kernel now */
    v->locked = 1;
    cds_flag(v->drive, 0);
    if (cds_lin && v->drive < ncds) {
        u32 c = cds_lin + v->drive * 0x58;
        u32 dpb = LIN(peek16(V(c + 0x47)), peek16(V(c + 0x45)));
        if (dpb)
            dput8(dpb + 0x18, 0xFF);    /* the media changed: build the DPB again */
    }
}

static void vol_unlock(struct vol *v)
{
    if (!v->locked || --v->locked)
        return;
    v->remount = 1;
    remounts++;
    try_remount();
}

static int vol_busy(const struct vol *v)
{
    if (v->locked || v->remount)
        return 0;
    for (u32 i = 0; i < MAX_NODES; i++)
        if (nodes[i].used && nodes[i].vol == (u32)(v - vols) && !(nodes[i].flags & F_SWAP) &&
            nodes[i].refs > ((nodes[i].flags & F_MAPPED) ? 1 : 0))
            return 1;               /* open: only pages of running programs (fmap.c) do not count */
    return 0;
}

/* 440Dh CX=084A/084B/086A/086B (and 48xxh) for our volumes; 0 if not ours */
static int lock_call(struct regs *r)
{
    u32 cx = r->ecx & 0xBFFF, bl = r->ebx & 0xFF;
    if (cx != 0x084A && cx != 0x084B && cx != 0x086A && cx != 0x086B)
        return 0;
    int lock = (cx & 0xF0) == 0x40, phys = cx & 1, n = 0, busy = 0;
    u32 drive = bl ? bl - 1 : peek8(V(sda() + 0x16));
    struct vol *hit[FAT_MAX_VOL];
    u32 devs = 0;                   /* the disks the kernel would hand over */
    for (u32 i = 0; i < nvols; i++) {
        struct vol *v = &vols[i];
        if (v->drive == 0xFF || !drv_vol[v->drive])
            continue;
        if (phys ? disk_bios(v->dev) != bl : v->drive != drive)
            continue;
        busy |= vol_busy(v);
        if (!v->locked && !v->remount)
            devs |= 1u << v->dev;
        hit[n++] = v;
    }
    if (!n)
        return 0;
    r->eip = (u16)(r->eip + 2);
    /* What cannot be written now must not go out later, over what DOS
     * writes past the kernel: no lock then. */
    if (lock && !busy && (flush_all() & devs))
        busy = 1;
    if (lock && busy) {             /* all or nothing */
        r->eflags |= EFL_CF;
        SET16(r->eax, E_ACC);
        return 1;
    }
    for (int i = 0; i < n; i++) {
        if (lock)
            vol_lock(hit[i]);
        else
            vol_unlock(hit[i]);
    }
    r->eflags &= ~EFL_CF;
    SET16(r->eax, 0);
    return 1;
}

/* INT 21h AX=7303h, the free space of FAT32's DOS interface, in real
 * clusters. DOS takes a redirected drive's space in sectors (INT 2Fh
 * AX=11A3h) and would call each sector a cluster. */
/* -------------------------------------- INT 21h from V86: drive queries */

/* Queries DOS answers differently for a redirected drive, for ours: IOCTL
 * 4408h (removable?), 4409h (remote?), 440Dh/0866h and 6900h (serial
 * number), 32h (drive parameters). r is the trapped INT 21h; 1 if done. */
static int space32(struct regs *r)
{
    u32 s = LIN(r->v86_ds, r->edx), out = LIN(r->v86_es, r->edi), size = r->ecx & 0xFFFF;
    u32 d = peek8(V(sda() + 0x16)), spc, bps = 512, total, fr;
    if (peek8(V(s)) && peek8(V(s + 1)) == ':')
        d = (peek8(V(s)) | 0x20u) - 'a';
    struct vol *v = d < 26 ? kfs_vol(d) : NULL;
    if (v && v->none)
        return 0;                   /* DOS asks the redirector, which has the error */
    if (size < 0x2C || (!v && !ifs_drive(d)))
        return 0;
    if (v)
        op_space(v, &spc, &total, &fr);
    else if (ifs_space(d, &spc, &bps, &total, &fr))
        return 0;
    u32 w[11] = { 0x2C, spc, bps, fr, total, fr * spc, total * spc, fr, total, 0, 0 };
    for (u32 i = 0; i < 11; i++)
        poke32(V(out + i * 4), w[i]);
    r->eip = (u16)(r->eip + 2);
    r->eflags &= ~EFL_CF;
    return 1;
}

/* A generic IOCTL call for a diskette drive (its parameters, a track read,
 * written or formatted), or AH=32h: DOS answers it itself, as of a drive of
 * its own, through the BIOS. The drive is ours again at the next call.
 * -1: so it goes; 1: refused, a file is open and the call writes; 0: not a
 * diskette of ours. */
static int fd_ioctl(struct regs *r, u32 drive)
{
    struct vol *v = kfs_vol_as_is(drive);
    if (!v || !disk_is_fd(v->dev) || subst_is(drive))
        return 0;
    u32 cl = r->ecx & 0xFF;
    if ((r->eax >> 8 & 0xFF) == 0x44 && (cl == 0x40 || cl == 0x41 || cl == 0x42) && vol_busy(v)) {
        r->eip = (u16)(r->eip + 2);
        r->eflags |= EFL_CF;
        SET16(r->eax, E_ACC);
        return 1;
    }
    if (!v->remount) {
        vol_lock(v);
        v->locked = 0;
        v->remount = 1;
        remounts++;
    }
    return -1;
}

int kfs_int21(struct regs *r)
{
    if (((r->eax & 0xFF00) == 0x7100 || (r->eax & 0xFF00) == 0x5700) && boot.sda_seg)
        return lfn_int21(r);
    if (!kfs_on)
        return 0;
    if (((r->eax & 0xFF00) == 0x6000 || (r->eax & 0xFF00) == 0x5600) && lfn_int21_subst(r))
        return 1;
    if (remounts)
        try_remount();
    u32 ax = r->eax & 0xFFFF;
    if (ax == 0x440D && lock_call(r))
        return 1;
    if (ax == 0x7303)
        return space32(r);
    u32 bl = r->ebx & 0xFF;
    u32 drive;
    if (ax == 0x4408 || ax == 0x4409 || ax == 0x440D || ax == 0x6900 || ax == 0x6901) {
        if (!bl)
            drive = peek8(V(sda() + 0x16));
        else
            drive = bl - 1;
        if (ax == 0x440D && (r->ecx & 0xFFFF) != 0x0866)
            return fd_ioctl(r, drive) > 0;
    } else if ((ax == 0x440E || ax == 0x440F) && subst_is(bl ? bl - 1 : peek8(V(sda() + 0x16)))) {
        r->eip = (u16)(r->eip + 2);     /* one letter to the device */
        r->eflags &= ~EFL_CF;
        r->eax &= ~0xFFu;
        return 1;
    } else if ((ax >> 8) == 0x32) {
        u32 dl = r->edx & 0xFF;
        drive = dl ? dl - 1 : peek8(V(sda() + 0x16));
    } else
        return 0;
    struct vol *v = ax == 0x4408 || ax == 0x4409 ? kfs_vol_as_is(drive) : kfs_vol(drive);
    if (!v)
        return 0;
    if ((ax >> 8) == 0x32 && fd_ioctl(r, drive) < 0)
        return 0;                   /* DOS's own answer */
    r->eip = (u16)(r->eip + 2);
    r->eflags &= ~EFL_CF;
    if (ax == 0x4408) {
        SET16(r->eax, v->rm ? 0 : 1);   /* 0: the medium can be changed, 1: fixed */
    } else if (ax == 0x4409) {
        /* a local block device (generic IOCTL, 32-bit sectors); bit 15: SUBST */
        SET16(r->edx, subst_is(drive) ? 0x8840 : 0x0802);
    } else if ((ax >> 8) == 0x32) {
        if (!cds_lin || drive >= ncds || subst_is(drive) || v->dev >= DISK_USB0 ||
            ata[v->dev].card) {         /* no DPB: a USB disk, a card, SUBST */
            r->eax = (r->eax & ~0xFFu) | 0xFF;
            return 1;
        }
        u32 c = cds_lin + v->drive * 0x58;
        r->v86_ds = peek16(V(c + 0x47));
        SET16(r->ebx, peek16(V(c + 0x45)));
        r->eax &= ~0xFFu;
    } else if (ax == 0x6901) {
        r->eflags |= EFL_CF;        /* the serial number stays */
        SET16(r->eax, 5);
    } else if (v->none) {
        r->eflags |= EFL_CF;
        SET16(r->eax, kfs_none_err(v));
    } else {
        /* serial number, label and type at DS:DX (6900h, 440Dh/0866h) */
        u32 b = LIN(r->v86_ds, r->edx);
        u8 vl[11];
        fat_label(v, vl);
        poke16(V(b), 0);
        poke32(V(b + 2), v->serial);
        for (u32 i = 0; i < 11; i++)
            poke8(V(b + 6 + i), vl[i]);
        const char *t = v->type == 12 ? "FAT12   " : v->type == 16 ? "FAT16   " : "FAT32   ";
        for (u32 i = 0; i < 8; i++)
            poke8(V(b + 17 + i), (u8)t[i]);
    }
    return 1;
}

/* ------------------------------------------------- INT 13h, INT 25h, 26h */

static struct hook { u16 off, seg; } old13, old25, old26;   /* who served them before */

static int owned_unit(u32 unit)
{
    for (u32 i = 0; i < DISK_MAX; i++)
        if ((i < ata_count || i >= DISK_USB0) && disk_bios(i) == unit)
            return (int)i;
    return -1;
}

static const struct biosdisk *bios_geom(u32 unit)
{
    for (u32 i = 0; i < boot.nbios && i < 4; i++)
        if (boot.bdisk[i].unit == unit)
            return &boot.bdisk[i];
    return NULL;
}

/* writing these sectors would go behind a mounted file system's back */
static int in_volume(u32 dev, u32 lba, u32 n)
{
    for (u32 i = 0; i < nvols; i++)
        if (vols[i].dev == dev && vols[i].drive != 0xFF && !vols[i].locked &&
            lba < vols[i].start + vols[i].sectors &&
            lba + n > vols[i].start)
            return 1;
    return 0;
}

static int sector_io(u32 dev, u32 lba, u32 n, u32 lin, int write)
{
    if (!n || lba + n > disk_sectors(dev))
        return 0x04;                /* sector not found */
    if (write && in_volume(dev, lba, n))
        return 0x03;                /* write protected */
    int k = write ? bc_write(dev, lba, n, (void *)V(lin)) : bc_read(dev, lba, n, (void *)V(lin));
    return k ? 0x20 : 0;            /* controller failure */
}

static void iret_cf(struct regs *r, int cf)
{
    u32 st = LIN(r->ss, r->esp);
    u16 f = peek16(V(st + 4));
    poke16(V(st + 4), (u16)(cf ? f | 1 : f & ~1));
    v86_iret(r);
}

static void int13_ret(struct regs *r, u32 ah)
{
    r->eax = (r->eax & ~0xFF00u) | (ah & 0xFF) << 8;
    poke8(V(0x474), (u8)ah);        /* the BIOS's last status */
    iret_cf(r, ah != 0);
}

/* INT 13h for a diskette drive of ours goes to the BIOS (formatting, copy
 * protection, other formats than FAT): what the kernel has to write goes
 * out first, and the controller is the BIOS's until the call returns, to
 * fd_ret. One call at a time: a second VM's waits for the first (vm.c lets
 * one VM into the BIOS's disk code no more than into DOS), so a call inside
 * another's is one of the BIOS's own. */
static struct { u16 seg, off, ip, cs; u8 fn, on; struct vm *vm; } fdcall;

/* the BIOS returned: its flags and registers are the program's */
static void fd_ret(struct regs *r)
{
    u32 ah = r->eax >> 8 & 0xFF;
    r->cs = fdcall.cs;
    r->eip = fdcall.ip;
    fdcall.on = 0;
    /* A disk written to is looked at again, and one that the BIOS found
     * changed: it may have taken the change line's news */
    fdc_back(fdcall.fn == 0x03 || (fdcall.fn >= 0x05 && fdcall.fn != 0x08 && fdcall.fn != 0x15) ||
             (r->eflags & EFL_CF && ah != 0x01));
}

static void fd_call(struct regs *r, u32 unit, u32 fn)
{
    u32 st = LIN(r->ss, r->esp);
    r->cs = old13.seg;              /* the INT frame stays */
    r->eip = old13.off;
    if (!(fdc_drives >> unit & 1) || fn == 0x01 || fn == 0x08 || fn == 0x15 ||
        (fdcall.on && vm_alive(fdcall.vm) && fdc_lent()))
        return;
    kfs_fd_leave();
    if (fdc_lend(unit) && fn == 0x16) {     /* "changed?", and the kernel saw it first */
        fdc_back(0);
        int13_ret(r, 0x06);
        return;
    }
    fdcall.ip = peek16(V(st));
    fdcall.cs = peek16(V(st + 2));
    fdcall.fn = (u8)fn;
    fdcall.vm = vm_cur;
    fdcall.on = 1;
    poke16(V(st), fdcall.off);
    poke16(V(st + 2), fdcall.seg);
}

static void int13_hook(struct regs *r)
{
    u32 unit = r->edx & 0xFF, fn = (r->eax >> 8) & 0xFF;
    if (unit < FDD_MAX && kfs_on) {
        fd_call(r, unit, fn);
        return;
    }
    int dev = kfs_on ? owned_unit(unit) : -1;
    const struct biosdisk *g = bios_geom(unit);
    if (dev < 0 || !g) {
        r->cs = old13.seg;          /* not ours: the BIOS, the INT frame stays */
        r->eip = old13.off;
        return;
    }
    u32 cyl = (r->ecx >> 8 & 0xFF) | (r->ecx & 0xC0) << 2, sec = r->ecx & 0x3F, head = (r->edx >> 8) & 0xFF;
    u32 count = r->eax & 0xFF;
    switch (fn) {
    case 0x00: case 0x0C: case 0x0D: case 0x10: case 0x11: case 0x04:
        if (fn == 0x04)
            r->eax &= ~0xFFu, r->eax |= count;
        int13_ret(r, 0);
        return;
    case 0x01:
        int13_ret(r, 0);
        return;
    case 0x02: case 0x03: {
        if (!sec || sec > g->spt || head >= g->heads || cyl >= g->cyls) {
            int13_ret(r, 0x04);
            return;
        }
        u32 lba = (cyl * g->heads + head) * g->spt + sec - 1;
        u32 e = sector_io((u32)dev, lba, count, LIN(r->v86_es, r->ebx), fn == 3);
        r->eax = (r->eax & ~0xFFu) | (e ? 0 : count);
        int13_ret(r, e);
        return;
    }
    case 0x08: {
        u32 c = g->cyls - 1;
        SET16(r->ecx, (c & 0xFF) << 8 | (c >> 2 & 0xC0) | g->spt);
        SET16(r->edx, (u32)(g->heads - 1) << 8 | peek8(V(0x475)));
        r->eax &= ~0xFFu;
        int13_ret(r, 0);
        return;
    }
    case 0x15: {
        u32 n = (u32)g->cyls * g->heads * g->spt;
        SET16(r->ecx, n >> 16);
        SET16(r->edx, n);
        r->eax = (r->eax & ~0xFF00u) | 0x0300;
        iret_cf(r, 0);
        return;
    }
    case 0x41:
        if ((r->ebx & 0xFFFF) != 0x55AA)
            break;
        SET16(r->ebx, 0xAA55);
        SET16(r->ecx, 1);           /* the extended read/write calls */
        r->eax = (r->eax & ~0xFF00u) | 0x0100;
        iret_cf(r, 0);
        return;
    case 0x42: case 0x43: {
        u32 pk = LIN(r->v86_ds, r->esi);
        u32 n = peek16(V(pk + 2)), buf = LIN(peek16(V(pk + 6)), peek16(V(pk + 4)));
        u32 lo = peek32(V(pk + 8)), hi = peek32(V(pk + 12));
        u32 e = hi ? 0x04 : sector_io((u32)dev, lo, n, buf, fn == 0x43);
        if (e)
            poke16(V(pk + 2), 0);
        int13_ret(r, e);
        return;
    }
    case 0x48: {
        u32 b = LIN(r->v86_ds, r->esi);
        if (peek16(V(b)) < 0x1A)
            break;
        poke16(V(b), 0x1A);
        poke16(V(b + 2), 2);        /* the geometry is valid */
        poke32(V(b + 4), g->cyls);
        poke32(V(b + 8), g->heads);
        poke32(V(b + 12), g->spt);
        poke32(V(b + 16), (u32)disk_sectors((u32)dev));
        poke32(V(b + 20), (u32)(disk_sectors((u32)dev) >> 32));
        poke16(V(b + 24), 512);
        int13_ret(r, 0);
        return;
    }
    }
    int13_ret(r, 0x01);             /* bad command */
}

/* INT 25h/26h return with the flags still on the stack (RETF) */
static void abs_ret(struct regs *r, u32 ax, int err)
{
    u32 st = LIN(r->ss, r->esp);
    r->eip = peek16(V(st));
    r->cs = peek16(V(st + 2));
    SET16(r->esp, r->esp + 4);
    SET16(r->eax, ax);
    if (err)
        r->eflags |= EFL_CF;
    else
        r->eflags &= ~EFL_CF;
}

static void abs_io(struct regs *r, int write)
{
    u32 drive = r->eax & 0xFF;
    struct vol *v = kfs_on ? kfs_vol(drive) : NULL;
    if (!v) {
        r->cs = write ? old26.seg : old25.seg;
        r->eip = write ? old26.off : old25.off;
        return;
    }
    u32 lba, n, buf;
    if ((r->ecx & 0xFFFF) == 0xFFFF) {
        u32 pk = LIN(r->v86_ds, r->ebx);
        lba = peek32(V(pk));
        n = peek16(V(pk + 4));
        buf = LIN(peek16(V(pk + 8)), peek16(V(pk + 6)));
    } else {
        lba = r->edx & 0xFFFF;
        n = r->ecx & 0xFFFF;
        buf = LIN(r->v86_ds, r->ebx);
    }
    int floppy = disk_is_fd(v->dev);
    if (v->none == VOL_NOMEDIA) {
        abs_ret(r, 0x8002, 1);      /* not ready */
        return;
    }
    u32 size = floppy ? (u32)disk_sectors(v->dev) : v->sectors;     /* any disk that can be read */
    if (write && (!floppy || fdc_protected(v->dev - DISK_FD0) || vol_busy(v))) {
        abs_ret(r, 0x0300, 1);      /* write protected */
        return;
    }
    if (write) {                    /* a diskette without open files: a copier, SYS */
        if (lba >= size || n > size - lba || bc_write(v->dev, lba, n, (void *)V(buf)) || bc_flush((int)v->dev))
            abs_ret(r, 0x0408, 1);
        else
            abs_ret(r, 0, 0);
        fdc_back(1);                /* what is on it now is looked at again */
        return;
    }
    if (lba >= size || n > size - lba || bc_read(v->dev, v->start + lba, n, (void *)V(buf)))
        abs_ret(r, 0x0408, 1);      /* sector not found */
    else
        abs_ret(r, 0, 0);
}

static void int25_hook(struct regs *r) { abs_io(r, 0); }
static void int26_hook(struct regs *r) { abs_io(r, 1); }

static INIT void hook(u32 n, void (*fn)(struct regs *), struct hook *old)
{
    u16 s, o;
    v86_callback_alloc(fn, &s, &o);
    old->off = peek16(V(n * 4));
    old->seg = peek16(V(n * 4 + 2));
    poke16(V(n * 4), o);
    poke16(V(n * 4 + 2), s);
}

INIT void kfs_disk_hooks(void)
{
    hook(0x13, int13_hook, &old13);
    if (fdc_drives)
        v86_callback_alloc(fd_ret, &fdcall.seg, &fdcall.off);
    hook(0x25, int25_hook, &old25);
    hook(0x26, int26_hook, &old26);
}
