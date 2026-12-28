/* SETUP.EXE - installs win98rw from the setup disc or stick on a partition
 * that exists and is formatted (docs/SETUP.md).
 *
 * The medium (scripts/mksetup.sh) starts FreeDOS and this program, without
 * the win98rw kernel, so every disk is reached through its BIOS:
 *   C:\SETUP\    this program, the boot sectors, SETUP.LST
 *   C:\FILES\    the files of the system disk, as they lie on C:
 * SETUP.LST has a line for each: "D dir", "F size crc32 file", and
 * "L dir" for a directory with a long name, which FreeDOS cannot make: the
 * first start of the new system does (SETUP /F, from its AUTOEXEC.BAT).
 *
 * Nothing on a disk changes before the user has seen what will change and
 * typed YES. A file in the way is moved to \W98RWOLD.nnn, never deleted,
 * and so are copies of the old boot sectors. The files go first and the
 * boot sectors last. When a file cannot be copied, Setup attempts to undo it.
 *
 * Usage: SETUP [/T]     install (/T: progress on port E9h for the tests)
 *        SETUP /F [/T]  the first start of the installed system
 * Built with Open Watcom for DOS (large model).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <bios.h>
#include <conio.h>
#include <direct.h>
#include <dos.h>
#include <errno.h>
#include <fcntl.h>
#include <io.h>
#include <process.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned long u32;

#ifndef MIN_CPU
#define MIN_CPU 4
#endif

#define MAXDISK 8
#define MAXPART (4 * MAXDISK)
#define FIRST_PATH "WINDOWS\\SETUP.1ST"
#define MAXFILE 24000U
#define COPYBUF 0x8000U
#define MARGIN_KB 2048UL        /* room that must stay free after the copy */

static int testmode;

/* ---------------------------------------------------------------- screen */

#define C_BACK 0x17             /* white on blue */
#define C_BAR 0x70
#define C_HIGH 0x1F
#define C_PICK 0x71
#define C_WARN 0x1E

static u16 __far *vram;
static u8 mono;

static u8 attr(u8 a)
{
    return mono ? (u8)(a == C_BAR || a == C_PICK ? 0x70 : a == C_BACK ? 0x07 : 0x0F) : a;
}

static void fill(int y, int n, u8 a)
{
    int i;
    for (i = 0; i < n * 80; i++)
        vram[y * 80 + i] = (u16)attr(a) << 8 | ' ';
}

static void put(int x, int y, u8 a, const char *s)
{
    while (*s && x < 80)
        vram[y * 80 + x++] = (u16)attr(a) << 8 | (u8)*s++;
}

static void at(int x, int y, u8 a, const char *fmt, ...)
{
    static char b[200];
    va_list v;
    va_start(v, fmt);
    _vsnprintf(b, sizeof b - 1, fmt, v);
    va_end(v);
    put(x, y, a, b);
}

static void cursor(int x, int y)
{
    union REGS r;
    r.h.ah = 2;
    r.h.bh = 0;
    r.h.dh = (u8)y;
    r.h.dl = (u8)x;
    int86(0x10, &r, &r);
}

static void screen_init(void)
{
    union REGS r;
    r.h.ah = 0x0F;
    int86(0x10, &r, &r);
    mono = r.h.al == 7;
    r.x.ax = mono ? 7 : 3;
    int86(0x10, &r, &r);
    vram = (u16 __far *)MK_FP(mono ? 0xB000 : 0xB800, 0);
}

static void trace(const char *fmt, ...)
{
    static char b[200];
    char *p;
    va_list v;
    if (!testmode)
        return;
    va_start(v, fmt);
    _vsnprintf(b, sizeof b - 1, fmt, v);
    va_end(v);
    for (p = b; *p; p++)
        outp(0xE9, *p);
    outp(0xE9, '\n');
}

static void page(const char *name, const char *title, const char *keys)
{
    fill(0, 25, C_BACK);
    put(2, 1, C_HIGH, "win98rw Setup");
    put(0, 2, C_BACK, "\xCD\xCD\xCD\xCD\xCD\xCD\xCD\xCD\xCD\xCD\xCD\xCD\xCD\xCD\xCD\xCD\xCD");
    put(2, 4, C_HIGH, title);
    fill(24, 1, C_BAR);
    put(2, 24, C_BAR, keys);
    cursor(0, 25);
    trace("SETUP: page %s", name);
}

/* several lines, separated by \n */
static int lines(int y, u8 a, const char *s)
{
    static char b[80];
    int n;
    for (;;) {
        for (n = 0; s[n] && s[n] != '\n' && n < 76; n++)
            b[n] = s[n];
        b[n] = 0;
        put(2, y++, a, b);
        if (!s[n])
            return y;
        s += n + 1;
    }
}

enum { K_ENTER = 13, K_ESC = 27, K_F3 = 0x3D00, K_UP = 0x4800, K_DOWN = 0x5000,
       K_PGUP = 0x4900, K_PGDN = 0x5100 };

static u16 key(void)
{
    u16 k = _bios_keybrd(_KEYBRD_READ);
    if ((k & 0xFF) == 0 || (k & 0xFF) == 0xE0)
        return k & 0xFF00;
    return k & 0xFF;
}

/* about 0.1 s without interrupts (a read of an ISA port takes 1 us or so) */
static void io_wait(void)
{
    u32 i;
    for (i = 0; i < 100000UL; i++)
        inp(0x61);
}

/* Restarts the computer. DOS must have written everything already: the setup
 * disc may be out by now, and with it C:. The reset register of a PCI chipset
 * goes first: after the keyboard controller's reset an Award BIOS (Soltek
 * SL-56A5 in 86Box) that had started from a CD stops with an invalid opcode. */
static void reboot(void)
{
    u32 i;
    union REGS r;
    r.x.ax = 0xB101;            /* the PCI BIOS: EDX = "PCI " */
    r.x.dx = 0;
    r.x.cflag = 1;
    int86(0x1A, &r, &r);
    trace("SETUP: restart");
    _disable();
    *(u16 __far *)MK_FP(0x40, 0x72) = 0x1234;
    outp(0x70, 0x0F);           /* the shutdown byte: a BIOS that finds another */
    outp(0x71, 0);              /* value there goes back to the program */
    if (!r.x.cflag && !r.h.ah && r.x.dx == 0x4350) {
        outp(0xCF9, 2);
        outp(0xCF9, 6);
        io_wait();
    }
    for (i = 0; i < 100000UL && (inp(0x64) & 2); i++)
        ;
    outp(0x64, 0xFE);           /* the keyboard controller's reset */
    io_wait();
    ((void (__far *)(void))MK_FP(0xFFFF, 0))();
}

static void flush_disks(void)
{
    union REGS r;
    r.h.ah = 0x0D;
    int86(0x21, &r, &r);
}

static void leave(void)
{
    union REGS r;
    r.x.ax = mono ? 7 : 3;
    int86(0x10, &r, &r);
    printf("Setup has ended. Type SETUP to start it again, or restart the computer.\n");
    trace("SETUP: left");
    exit(1);
}

/* an end without an install */
static void stop(const char *title, const char *text)
{
    page("stop", title, "Enter = Leave Setup");
    lines(6, C_BACK, text);
    trace("SETUP: stop: %s", title);
    while (key() != K_ENTER)
        ;
    leave();
}

static int quit_key(u16 k)
{
    if (k != K_F3 && k != K_ESC)
        return 0;
    leave();
    return 1;
}

/* ----------------------------------------------------------------- CRC-32 */

static u32 crc_tab[256];

static void crc_init(void)
{
    u32 c;
    int i, k;
    for (i = 0; i < 256; i++) {
        c = i;
        for (k = 0; k < 8; k++)
            c = c & 1 ? 0xEDB88320UL ^ (c >> 1) : c >> 1;
        crc_tab[i] = c;
    }
}

static u32 crc32(u32 c, const u8 __far *p, u16 n)
{
    c = ~c;
    while (n--)
        c = crc_tab[(u8)(c ^ *p++)] ^ (c >> 8);
    return ~c;
}

/* ------------------------------------------------------- the CPU's features */

#if MIN_CPU > 4
/* CPUID 1's EDX, 0 without CPUID (EFLAGS bit 21 does not change) */
extern u32 cpu_features(void);
#pragma aux cpu_features = \
    "pushfd" "pop eax" "mov ecx,eax" "xor eax,200000h" "push eax" "popfd" \
    "pushfd" "pop eax" "push ecx" "popfd" "xor eax,ecx" "xor edx,edx" \
    "test eax,200000h" "jz none" \
    "mov eax,1" "db 0Fh,0A2h" \
    "none: mov eax,edx" "shr edx,16" \
    value [dx ax] modify exact [ax bx cx dx] nomemory;
#endif

/* ----------------------------------------------------------- BIOS disks */

struct disk {
    u8 unit, ext;               /* INT 13h unit; it has the extensions */
    u16 spt, heads;
    u8 mbr[512];
};

static struct disk disks[MAXDISK];
static int ndisks, more_disks;

static u8 sector_room[1024];

/* a sector buffer that does not cross 64 KiB */
static u8 __far *sector_buf(void)
{
    u32 a = (u32)FP_SEG(sector_room) * 16 + FP_OFF(sector_room);
    return (a & 0xFFFF) > 0xFE00 ? (u8 __far *)sector_room + 512 : (u8 __far *)sector_room;
}

/* one sector: 0, or -1 */
static int bios_sector(const struct disk *d, u32 lba, void __far *data, int write)
{
    union REGS r;
    struct SREGS s;
    static u8 dap[16];
    u8 __far *b = sector_buf();
    int try;
    if (write)
        _fmemcpy(b, data, 512);
    for (try = 0; try < 4; try++) {
        segread(&s);
        if (d->ext) {
            memset(dap, 0, sizeof dap);
            dap[0] = 16;
            dap[2] = 1;
            *(u16 *)(dap + 4) = FP_OFF(b);
            *(u16 *)(dap + 6) = FP_SEG(b);
            *(u32 *)(dap + 8) = lba;
            r.x.ax = write ? 0x4300 : 0x4200;
            r.x.si = FP_OFF(dap);
            s.ds = FP_SEG(dap);
        } else {
            u32 track = lba / d->spt, cyl = track / d->heads;
            if (cyl > 1023)
                return -1;
            r.x.ax = write ? 0x0301 : 0x0201;
            r.h.ch = (u8)cyl;
            r.h.cl = (u8)(lba % d->spt + 1 | (cyl >> 2 & 0xC0));
            r.h.dh = (u8)(track % d->heads);
            r.x.bx = FP_OFF(b);
            s.es = FP_SEG(b);
        }
        r.h.dl = d->unit;
        int86x(0x13, &r, &r, &s);
        if (!r.x.cflag) {
            if (!write)
                _fmemcpy(data, b, 512);
            return 0;
        }
        r.h.ah = 0;
        r.h.dl = d->unit;
        int86(0x13, &r, &r);
    }
    return -1;
}

/* writes a sector and reads it back */
static int write_checked(const struct disk *d, u32 lba, const u8 *data)
{
    static u8 back[512];
    return bios_sector(d, lba, (void __far *)data, 1) || bios_sector(d, lba, back, 0) ||
           memcmp(back, data, 512) ? -1 : 0;
}

static void find_disks(void)
{
    union REGS r;
    struct SREGS s;
    int i, n;
    segread(&s);
    s.es = 0;
    r.h.ah = 8;
    r.h.dl = 0x80;
    r.x.di = 0;
    int86x(0x13, &r, &r, &s);
    n = r.x.cflag ? 0 : r.h.dl;
    for (i = 0; i < n && ndisks < MAXDISK; i++) {
        struct disk *d = &disks[ndisks];
        d->unit = (u8)(0x80 + i);
        segread(&s);
        s.es = 0;
        r.h.ah = 8;
        r.h.dl = d->unit;
        r.x.di = 0;
        int86x(0x13, &r, &r, &s);
        if (r.x.cflag || !(r.h.cl & 63))
            continue;
        d->spt = r.h.cl & 63;
        d->heads = (u16)(r.h.dh + 1);
        r.h.ah = 0x41;
        r.x.bx = 0x55AA;
        r.h.dl = d->unit;
        int86(0x13, &r, &r);
        d->ext = !r.x.cflag && r.x.bx == 0xAA55 && (r.x.cx & 1);
        if (!bios_sector(d, 0, d->mbr, 0))
            ndisks++;
    }
    more_disks = i < n;
}

/* ------------------------------------------------------------- partitions */

struct part {
    struct disk *disk;
    u8 entry, type, active;     /* place in the partition table */
    u32 start, count;
    char letter;                /* 0: DOS does not have it */
    u8 fat;                     /* 16 or 32 */
    u32 total_kb, free_kb, cluster;
    char label[12];
    char has[24];               /* the system on it */
    const char *no;             /* why Setup cannot use it */
};

static struct part parts[MAXPART];
static int nparts;
static char medium;             /* the setup medium's drive letter */
static u8 medium_unit;

/* FreeDOS's drive data table (INT 2Fh AX=0803h, hdr/device.h of the kernel
 * the medium boots): next, BIOS unit, drive, ..., the partition's start */
#define DDT_UNIT 4
#define DDT_DRIVE 5
#define DDT_START 132

static u8 __far *first_ddt(void)
{
    union REGS r;
    struct SREGS s;
    segread(&s);
    r.x.ax = 0x0803;
    int86x(0x2F, &r, &r, &s);
    return (u8 __far *)MK_FP(s.ds, r.x.di);
}

static u8 __far *next_ddt(u8 __far *p)
{
    u8 __far *n = *(u8 __far * __far *)p;
    return FP_OFF(n) == 0xFFFF ? 0 : n;
}

static int exists(const char *path)
{
    unsigned a;
    return !_dos_getfileattr(path, &a);
}

static int on(const struct part *p, const char *name)
{
    char b[40];
    sprintf(b, "%c:\\%s", p->letter, name);
    return exists(b);
}

static int is_fat_type(u8 t)
{
    return t == 0x04 || t == 0x06 || t == 0x0E || t == 0x0B || t == 0x0C;
}

static void look_at(struct part *p)
{
    static u8 bs[512];
    struct diskfree_t f;
    struct find_t ff;
    char b[16];
    int i;
    if (bios_sector(p->disk, p->start, bs, 0) || bs[510] != 0x55 || bs[511] != 0xAA) {
        p->no = "not formatted";
        return;
    }
    if (*(u16 *)(bs + 11) != 512) {
        p->no = "not a FAT16 or FAT32 volume";
        return;
    }
    if (!memcmp(bs + 0x36, "FAT16   ", 8))
        p->fat = 16;
    else if (!*(u16 *)(bs + 0x16) && !memcmp(bs + 0x52, "FAT32   ", 8))
        p->fat = 32;
    else {
        p->no = "not a FAT16 or FAT32 volume";
        return;
    }
    if (!p->letter || _dos_getdiskfree(p->letter - 'A' + 1, &f)) {
        p->no = "DOS cannot read it";
        return;
    }
    p->cluster = (u32)f.sectors_per_cluster * f.bytes_per_sector;
    p->total_kb = f.total_clusters * (p->cluster / 512) / 2;
    p->free_kb = f.avail_clusters * (p->cluster / 512) / 2;
    sprintf(b, "%c:\\*.*", p->letter);
    if (!_dos_findfirst(b, _A_VOLID, &ff)) {
        for (i = 0; ff.name[i] && i < 12; i++)
            ;
        ff.name[i] = 0;
        for (i = 0; ff.name[i] && strlen(p->label) < 11; i++)
            if (ff.name[i] != '.') {
                size_t n = strlen(p->label);
                p->label[n] = ff.name[i];
                p->label[n + 1] = 0;
            }
    }
    if (on(p, "WINDOWS\\W98RW.SYS"))
        strcpy(p->has, "win98rw");
    else if (on(p, "WINDOWS"))
        strcpy(p->has, "Windows");
    else if (on(p, "NTLDR") || on(p, "BOOTMGR"))
        strcpy(p->has, "Windows NT/2000/XP");
    else if (on(p, "IO.SYS") || on(p, "IBMBIO.COM"))
        strcpy(p->has, "DOS");
    else if (on(p, "KERNEL.SYS"))
        strcpy(p->has, "FreeDOS");
    if (!strcmp(p->has, "Windows"))
        p->no = "has a WINDOWS folder of its own";
}

static void find_parts(void)
{
    int d, i;
    u8 __far *t;
    for (t = first_ddt(); t; t = next_ddt(t))
        if (t[DDT_DRIVE] == medium - 'A')
            medium_unit = t[DDT_UNIT];
    for (d = 0; d < ndisks; d++) {
        if (disks[d].unit == medium_unit || disks[d].mbr[510] != 0x55 || disks[d].mbr[511] != 0xAA)
            continue;
        for (i = 0; i < 4 && nparts < MAXPART; i++) {
            const u8 *e = disks[d].mbr + 446 + i * 16;
            struct part *p = &parts[nparts];
            if (!e[4])
                continue;
            nparts++;
            p->disk = &disks[d];
            p->entry = (u8)i;
            p->active = e[0] == 0x80;
            p->type = e[4];
            p->start = *(const u32 *)(e + 8);
            p->count = *(const u32 *)(e + 12);
            p->total_kb = p->count / 2;
            if (e[4] == 5 || e[4] == 0x0F || e[4] == 0x85) {
                p->no = "extended: a BIOS cannot start it";
                continue;
            }
            if (!is_fat_type(e[4])) {
                p->no = "another file system";
                continue;
            }
            for (t = first_ddt(); t; t = next_ddt(t))
                if (t[DDT_UNIT] == p->disk->unit && *(u32 __far *)(t + DDT_START) == p->start)
                    p->letter = (char)('A' + t[DDT_DRIVE]);
            look_at(p);
            trace("SETUP: partition %d of disk %d: %c: FAT%d, %lu KiB free, %s", i + 1, d,
                  p->letter ? p->letter : '-', p->fat, p->free_kb, p->no ? p->no : "usable");
        }
    }
}

/* the first disk the BIOS has when the medium is gone */
static struct disk *boot_disk(void)
{
    return disks[0].unit == medium_unit && ndisks > 1 ? &disks[1] : &disks[0];
}

static int disk_number(const struct disk *d)
{
    int i, n = 0;
    for (i = 0; i < ndisks; i++) {
        n += disks[i].unit != medium_unit;
        if (&disks[i] == d)
            break;
    }
    return n;
}

/* --------------------------------------------------------- the file list */

enum { NEW, SAME, REPLACE };

struct item {
    char kind;
    u32 size, crc;
    char path[80];
};

static FILE *list;
static int marker_pending;
static u8 __far status[MAXFILE + 1];
static u16 nfiles, nnew, nsame, nreplace;
static u32 all_kb, need_kb;
static u8 __far *buf;
static struct part *target;
static char old_dir[16];        /* W98RWOLD.nnn */

static void list_open(void)
{
    marker_pending = 1;
    if (list)
        rewind(list);
    else
        list = fopen("\\SETUP\\SETUP.LST", "r");
    if (!list)
        stop("The setup medium is damaged", "SETUP.LST cannot be read.");
}

static int list_next(struct item *it)
{
    static char b[120];
    char *p;
    if (!fgets(b, sizeof b, list))
        return 0;
    p = strpbrk(b, "\r\n");
    if (p)
        *p = 0;
    it->kind = b[0];
    p = b + 2;
    if (b[0] == 'F') {
        it->size = strtoul(p, &p, 10);
        it->crc = strtoul(p, &p, 16);
        p++;
    }
    if (strlen(p) >= sizeof it->path)
        return 0;
    strcpy(it->path, p);
    return 1;
}

/* Treat the generated first-start file like a final entry on the medium.
 * It takes part in the preview, backup and undo even on a second install. */
static int install_next(struct item *it)
{
    if (list_next(it)) {
        if (it->kind == 'M' || !stricmp(it->path, FIRST_PATH))
            return 0;                    /* reserved for the generated file */
        return 1;
    }
    if (!marker_pending || !feof(list) || ferror(list))
        return 0;
    marker_pending = 0;
    it->kind = 'M';
    it->size = 0;
    strcpy(it->path, FIRST_PATH);
    return 1;
}

static void target_path(char *b, const char *path)
{
    sprintf(b, "%c:\\%s", target->letter, path);
}

/* the CRC-32 of a file; -1 when it cannot be read */
static int file_crc(const char *path, u32 *crc)
{
    int h;
    unsigned n;
    int rc = -1;
    *crc = 0;
    if (_dos_open(path, O_RDONLY, &h))
        return -1;
    while (!_dos_read(h, buf, COPYBUF, &n)) {
        if (!n) {
            rc = 0;
            break;
        }
        *crc = crc32(*crc, buf, n);
    }
    _dos_close(h);
    return rc;
}

static void bar(u32 done, u32 total)
{
    static char b[61];
    int n = total ? (int)(done * 60 / total) : 60, i;
    for (i = 0; i < 60; i++)
        b[i] = i < n ? (char)0xDB : (char)0xB0;
    put(2, 10, C_HIGH, b);
    at(64, 10, C_HIGH, "%3d%%", total ? (int)(done * 100 / total) : 100);
}

static u32 item_kb(const struct item *it)
{
    return (it->size + 1023) / 1024;
}

/* What each file would do: new, already there, or in place of another.
 * Returns 0, or 1 when a directory of ours is a file there or the other way
 * round (its name in clash). */
static int plan(char *clash)
{
    static struct item it;
    static char p[100];
    struct find_t f;
    u32 crc, done = 0;
    nfiles = nnew = nsame = nreplace = 0;
    need_kb = 0;
    page("check", "Looking at what is on the partition", "Please wait");
    list_open();
    while (install_next(&it)) {
        int there;
        target_path(p, it.path);
        there = !_dos_findfirst(p, _A_HIDDEN | _A_SYSTEM | _A_SUBDIR, &f);
        if (there && it.kind != 'L' && (it.kind == 'D') != !!(f.attrib & _A_SUBDIR)) {
            strcpy(clash, it.path);
            return 1;
        }
        if (it.kind != 'F' && it.kind != 'M')
            continue;
        if (it.kind == 'F' && nfiles >= MAXFILE)
            stop("Too many files on the setup medium", "SETUP.LST is longer than this Setup can hold.");
        if (!there) {
            status[nfiles] = NEW;
            nnew++;
        } else if (it.kind == 'F' && f.size == it.size && !file_crc(p, &crc) && crc == it.crc) {
            status[nfiles] = SAME;
            nsame++;
        } else {
            status[nfiles] = REPLACE;
            nreplace++;
        }
        if (status[nfiles] != SAME)
            need_kb += (it.size + target->cluster - 1) / target->cluster * (target->cluster / 512) / 2;
        nfiles++;
        done += item_kb(&it);
        if (!(nfiles & 15))
            bar(done, all_kb);
    }
    if (marker_pending)
        stop("The setup medium is damaged", "SETUP.LST cannot be read.");
    trace("SETUP: plan: %u new, %u same, %u replaced, %lu KiB needed", nnew, nsame, nreplace, need_kb);
    return 0;
}

/* ------------------------------------------------------------- the pages */

static void welcome(void)
{
    u16 k;
    page("welcome", "Welcome", "Enter = Continue   F3 = Leave Setup");
    lines(6, C_BACK,
          "This program installs win98rw on a hard disk or a memory card.\n"
          "\n"
          "It uses a partition that is already there and formatted with FAT16\n"
          "or FAT32. It does not create, resize or format partitions, and your\n"
          "own files on the partition stay where they are.\n"
          "\n"
          "Nothing is written before Setup has shown what will change and you\n"
          "have agreed to it.");
    lines(16, C_WARN, "If the disk holds anything you cannot replace, make a copy of it first.");
    do {
        k = key();
        quit_key(k);
    } while (k != K_ENTER);
}

static void choose(void)
{
    int sel = -1, i, usable = 0, top = 0;
    u16 k;
    for (i = 0; i < nparts; i++)
        if (!parts[i].no) {
            usable++;
            if (sel < 0)
                sel = i;
        }
    for (;;) {
        int rows = usable ? 14 : 10;
        if (usable)
            top = sel / rows * rows;
        page("partition", "Where to install win98rw",
             usable ? "\x18\x19 = Choose   Enter = Continue   F3 = Leave Setup" : "PgUp PgDn = Turn pages   F3 = Leave Setup");
        put(2, 6, C_HIGH, "Disk  Part.  Drive  Label         Size MB   Free MB  Now on it");
        if (more_disks)
            put(2, 5, C_WARN, "Only the first eight readable disks were scanned.");
        if (nparts > rows)
            at(64, 4, C_HIGH, "Page %d of %d", top / rows + 1, (nparts + rows - 1) / rows);
        for (i = top; i < nparts && i < top + rows; i++) {
            const struct part *p = &parts[i];
            u8 a = i == sel ? C_PICK : C_BACK;
            char d[4];
            sprintf(d, p->letter ? "%c:" : "-", p->letter);
            fill(7 + i - top, 1, C_BACK);
            if (p->no)
                at(2, 7 + i - top, a, "%3d %5d    %-5s %-11s %9lu         -  %s", disk_number(p->disk), p->entry + 1, d,
                   p->label, p->total_kb / 1024, p->no);
            else
                at(2, 7 + i - top, a, "%3d %5d    %-5s %-11s %9lu %9lu  %-20s", disk_number(p->disk), p->entry + 1, d,
                   p->label, p->total_kb / 1024, p->free_kb / 1024, p->has);
        }
        if (!usable)
            lines(18, C_WARN,
                  "No partition here can be used. win98rw needs a primary partition\n"
                  "formatted with FAT16 or FAT32 that has no other Windows on it.\n"
                  "Make one with FDISK and FORMAT from a DOS or Windows 98 startup\n"
                  "disk, then start Setup again.");
        else
            lines(22, C_BACK, "Drive letters are those of this Setup. The installed system calls\nits own partition C:.");
        k = key();
        quit_key(k);
        if (!usable) {
            if (k == K_PGDN && top + rows < nparts)
                top += rows;
            if (k == K_PGUP && top)
                top -= rows;
            continue;
        }
        if (k == K_ENTER)
            break;
        i = sel;
        if (k == K_UP)
            while (--i >= 0 && parts[i].no)
                ;
        if (k == K_DOWN)
            while (++i < nparts && parts[i].no)
                ;
        if (i >= 0 && i < nparts)
            sel = i;
    }
    target = &parts[sel];
    trace("SETUP: chosen %c:", target->letter);
}

/* the files that will be moved away */
static void show_replaced(void)
{
    static struct item it;
    u16 top = 0, n, i, k;
    for (;;) {
        page("replaced", "Files that will be replaced", "PgUp PgDn = Turn pages   Esc = Back");
        list_open();
        for (n = 0, i = 0; install_next(&it);) {
            if ((it.kind != 'F' && it.kind != 'M') || status[i++] != REPLACE)
                continue;
            if (n >= top && n < top + 17)
                at(2, 6 + n - top, C_BACK, "\\%s", it.path);
            n++;
        }
        k = key();
        if (k == K_ESC || k == K_ENTER)
            return;
        if (k == K_PGDN && top + 17 < nreplace)
            top += 17;
        if (k == K_PGUP && top)
            top -= 17;
    }
}

static void show_files(void)
{
    int y;
    u16 k;
    for (;;) {
        page("files", "What will change: files",
             nreplace ? "Enter = Continue   L = List the replaced files   F3 = Leave Setup"
                      : "Enter = Continue   F3 = Leave Setup");
        at(2, 6, C_BACK, "Partition %d of disk %d (%c: in this Setup), FAT%d, label %s", target->entry + 1,
           disk_number(target->disk), target->letter, target->fat, target->label[0] ? target->label : "none");
        at(2, 8, C_BACK, "%6u files are new", nnew);
        at(2, 9, C_BACK, "%6u files are there already and stay as they are", nsame);
        at(2, 10, nreplace ? C_WARN : C_BACK, "%6u files are there with other contents and will be replaced", nreplace);
        at(2, 11, C_BACK, "%6lu MB of %lu MB free are needed", (need_kb + 1023) / 1024, target->free_kb / 1024);
        y = 13;
        if (nreplace) {
            at(2, y, C_BACK, "The old copies of replaced files are kept in the folder \\%s.", old_dir);
            y += 2;
        }
        if (!strcmp(target->has, "win98rw"))
            y = lines(y, C_WARN,
                      "win98rw is on this partition already. Its registry and settings will\n"
                      "be those of a new system: programs and drivers have to be installed\n"
                      "again.") + 1;
        lines(y, C_BACK, "All other files on the partition stay untouched.");
        k = key();
        quit_key(k);
        if (k == K_ENTER)
            return;
        if (nreplace && (k | 0x20) == 'l')
            show_replaced();
    }
}

/* ---- boot sectors ---- */

static u8 our_mbr[512], new_boot[512], old_boot[512];
static int mbr_has_code, mbr_ours, write_mbr, change_active;

static void load_sector(const char *name, u8 *to)
{
    static char p[40];
    int h;
    unsigned n = 0;
    sprintf(p, "\\SETUP\\%s", name);
    if (!_dos_open(p, O_RDONLY, &h)) {
        _dos_read(h, to, 512, &n);
        _dos_close(h);
    }
    if (n != 512 || to[510] != 0x55 || to[511] != 0xAA)
        stop("The setup medium is damaged", "A boot sector cannot be read.");
}

static int contains(const u8 *b, const char *s)
{
    int i, n = (int)strlen(s);
    for (i = 0; i + n <= 512; i++)
        if (!memcmp(b + i, s, n))
            return 1;
    return 0;
}

static const char *mbr_name(const u8 *m)
{
    if (mbr_ours)
        return "win98rw's";
    if (!mbr_has_code)
        return "empty (the disk cannot start)";
    if (contains(m, "GRUB"))
        return "the GRUB boot manager";
    if (contains(m, "LILO"))
        return "the LILO boot manager";
    if (contains(m, "Invalid partition table"))
        return "the usual one of DOS or Windows";
    return "of an unknown kind";
}

static const char *boot_name(const u8 *b)
{
    if (contains(b, "KERNEL  SYS"))
        return "FreeDOS or win98rw";
    if (contains(b, "NTLDR") || contains(b, "BOOTMGR"))
        return "Windows NT, 2000, XP or later";
    if (contains(b, "IO      SYS") || contains(b, "WINBOOT SYS"))
        return "MS-DOS or Windows 95/98";
    if (contains(b, "This is not a bootable disk") || contains(b, "Non-System disk"))
        return "a disk without a system";
    return "of an unknown kind";
}

static void prepare_boot(void)
{
    struct disk *d = target->disk;
    int i, bpb = target->fat == 32 ? 0x5A : 0x3E;
    load_sector("MBR.BIN", our_mbr);
    load_sector(target->fat == 16 ? "FAT16.BIN" : d->ext ? "FAT32LBA.BIN" : "FAT32CHS.BIN", new_boot);
    if (bios_sector(d, target->start, old_boot, 0))
        stop("The partition cannot be read", "Its boot sector gives a read error.");
    /* FreeDOS's code around the volume's own BPB. The geometry and the
     * partition's start are what the boot sector reads by on a BIOS
     * without the INT 13h extensions. */
    memcpy(new_boot + 3, old_boot + 3, bpb - 3);
    *(u16 *)(new_boot + 0x18) = d->spt;
    *(u16 *)(new_boot + 0x1A) = d->heads;
    *(u32 *)(new_boot + 0x1C) = target->start;
    for (i = 0, mbr_has_code = 0; i < 0x1B8; i++)
        mbr_has_code |= d->mbr[i];
    mbr_ours = !memcmp(d->mbr, our_mbr, 0x1B8);
    write_mbr = !mbr_has_code;
    change_active = !target->active;
    for (i = 0; i < 4; i++)
        if (i != target->entry && d->mbr[446 + i * 16])
            change_active = 1;
}

static void show_boot(void)
{
    struct disk *d = target->disk;
    int y, i, was = -1;
    u16 k;
    for (i = 0; i < 4; i++)
        if (d->mbr[446 + i * 16] == 0x80)
            was = i;
    for (;;) {
        page("boot", "What will change: starting the computer",
             mbr_has_code && !mbr_ours ? "Enter = Continue   M = Keep/replace the boot record   F3 = Leave Setup"
                                       : "Enter = Continue   F3 = Leave Setup");
        at(2, 6, C_HIGH, "Boot sector of partition %d (disk %d)", target->entry + 1, disk_number(d));
        at(4, 7, C_BACK, "now: %s", boot_name(old_boot));
        put(4, 8, C_WARN, "will be replaced: the partition then starts win98rw");
        at(2, 10, C_HIGH, "Active partition of disk %d", disk_number(d));
        if (was < 0)
            put(4, 11, C_BACK, "now: none");
        else
            at(4, 11, C_BACK, "now: partition %d", was + 1);
        if (change_active)
            at(4, 12, C_WARN, "will be partition %d", target->entry + 1);
        else
            put(4, 12, C_BACK, "stays");
        at(2, 14, C_HIGH, "Master boot record of disk %d", disk_number(d));
        at(4, 15, C_BACK, "now: %s", mbr_name(d->mbr));
        if (write_mbr)
            put(4, 16, C_WARN, "its code will be replaced; the partition table stays");
        else
            put(4, 16, C_BACK, "stays");
        y = 18;
        if (target->has[0] && strcmp(target->has, "win98rw")) {
            at(2, y++, C_WARN, "%s on this partition will not start any more.", target->has);
        }
        if (d != boot_disk())
            y = lines(y, C_WARN,
                      "This is not the first disk: choose it in the BIOS as the one to\n"
                      "start the computer from.");
        at(2, y, C_BACK, "Copies of the old sectors are kept in \\%s.", old_dir);
        k = key();
        quit_key(k);
        if (k == K_ENTER)
            return;
        if (mbr_has_code && !mbr_ours && (k | 0x20) == 'm')
            write_mbr = !write_mbr;
    }
}

static int want_drivers;

static void ask_drivers(void)
{
    u16 k;
    if (!exists("\\FILES\\DRIVERS\\DRVINDEX.TXT"))
        return;
    page("drivers", "Drivers", "Y = Yes   N = No   F3 = Leave Setup");
    lines(6, C_BACK,
          "This setup medium has a collection of Windows 98 drivers. At its first\n"
          "start win98rw can look which of them fit this computer, install them\n"
          "and restart once.\n"
          "\n"
          "You can also do that later: Control Panel, Drivers, Find drivers.");
    put(2, 12, C_HIGH, "Find and install drivers at the first start?");
    do {
        k = key();
        quit_key(k);
        k |= 0x20;
    } while (k != 'y' && k != 'n');
    want_drivers = k == 'y';
}

static void confirm(void)
{
    static const char yes[] = "YES";
    int n = 0;
    u16 k;
    page("confirm", "Ready to install", "Esc or F3 = Leave Setup, nothing changed");
    at(2, 6, C_BACK, "win98rw will be installed on partition %d of disk %d (%lu MB, label %s).", target->entry + 1,
       disk_number(target->disk), target->total_kb / 1024, target->label[0] ? target->label : "none");
    at(2, 8, C_BACK, "Files replaced: %u", nreplace);
    at(2, 9, C_BACK, "Boot sector of the partition: replaced");
    at(2, 10, C_BACK, "Active partition: %s", change_active ? "changed" : "stays");
    at(2, 11, C_BACK, "Master boot record: %s", write_mbr ? "code replaced" : "stays");
    put(2, 14, C_HIGH, "Type YES to start:");
    while (yes[n]) {
        cursor(21 + n, 14);
        k = key();
        quit_key(k);
        if (k == 8 && n) {
            put(21 + --n, 14, C_HIGH, " ");
            continue;
        }
        if ((k & ~0x20) == (u16)yes[n]) {
            char c[2];
            c[0] = yes[n];
            c[1] = 0;
            put(21 + n++, 14, C_HIGH, c);
        }
    }
    cursor(0, 25);
}

/* ------------------------------------------------------------- the install */

static char why[200];

/* the directories above a file or directory in the target's "path" */
static void make_parents(char *path)
{
    char *p;
    for (p = path + 3; (p = strchr(p, '\\')) != 0; p++) {
        *p = 0;
        mkdir(path);
        *p = '\\';
    }
}

/* path (from the root) to the folder of old files, or back */
static int move_old(const char *path, int back)
{
    static char a[100], b[100];
    unsigned at = 0;
    int rc;
    target_path(a, path);
    sprintf(b, "%c:\\%s\\%s", target->letter, old_dir, path);
    if (!back)
        make_parents(b);
    /* DOS does not rename a read-only file everywhere; it gets its
     * attributes again afterwards */
    _dos_getfileattr(back ? b : a, &at);
    _dos_setfileattr(back ? b : a, _A_NORMAL);
    rc = back ? rename(b, a) : rename(a, b);
    _dos_setfileattr(rc ? (back ? b : a) : (back ? a : b), at & (_A_RDONLY | _A_HIDDEN | _A_SYSTEM | _A_ARCH));
    return rc;
}

/* a file of the medium: 0, or -1 with the reason in why */
static int copy(const struct item *it, int *created)
{
    static char from[100], to[100];
    int in, out, rc = -1;
    unsigned n, w, date, time;
    u32 crc = 0, size = 0;
    sprintf(from, "\\FILES\\%s", it->path);
    target_path(to, it->path);
    if (_dos_open(from, O_RDONLY, &in)) {
        sprintf(why, "%s is missing on the setup medium.", it->path);
        return -1;
    }
    if (_dos_creat(to, _A_NORMAL, &out)) {
        _dos_close(in);
        sprintf(why, "\\%s cannot be created.", it->path);
        return -1;
    }
    *created = 1;
    for (;;) {
        if (_dos_read(in, buf, COPYBUF, &n)) {
            sprintf(why, "%s cannot be read from the setup medium.", it->path);
            break;
        }
        if (!n) {
            if (size == it->size && crc == it->crc)
                rc = 0;
            else
                sprintf(why, "%s is damaged on the setup medium.", it->path);
            break;
        }
        crc = crc32(crc, buf, n);
        size += n;
        if (_dos_write(out, buf, n, &w) || w != n) {
            sprintf(why, "\\%s cannot be written.", it->path);
            break;
        }
    }
    if (!_dos_getftime(in, &date, &time))
        _dos_setftime(out, date, time);
    _dos_close(in);
    if (_dos_close(out) && !rc) {
        sprintf(why, "\\%s cannot be written.", it->path);
        rc = -1;
    }
    return rc;
}

static int save_file(const char *name, const void *data, unsigned len)
{
    static char p[60];
    int h;
    unsigned n = 0;
    target_path(p, name);
    make_parents(p);
    if (_dos_creat(p, _A_NORMAL, &h))
        return -1;
    _dos_write(h, data, len, &n);
    return _dos_close(h) || n != len ? -1 : 0;
}

/* Only remove files we actually created. A failed open may have left
 * the destination untouched. Keep sector failures separate from files. */
enum { BAD_FILES = 1, BAD_BOOT = 2, BAD_MBR = 4, CREATED = 8 };

static int undo(u16 n)
{
    static struct item it;
    static char p[100];
    u16 i = 0;
    int bad = 0;
    page("undo", "Putting back what was changed", "Please wait");
    list_open();
    while (i < n && install_next(&it)) {
        if (it.kind != 'F' && it.kind != 'M')
            continue;
        if (status[i] & CREATED) {
            target_path(p, it.path);
            if (_dos_setfileattr(p, _A_NORMAL))
                bad |= BAD_FILES;
            if (unlink(p))
                bad |= BAD_FILES;
        }
        if ((status[i] & ~CREATED) == REPLACE && move_old(it.path, 1))
            bad |= BAD_FILES;
        i++;
    }
    return i == n ? bad : bad | BAD_FILES;
}

static void failed(u16 n, int bad)
{
    static char t[600];
    bad |= undo(n);
    sprintf(t, "%s\n\n%s\n%s\n%s\n\nBackup folder: \\%s", why,
            bad & BAD_FILES ? "File rollback incomplete. Check the old files before restarting."
                            : "Copied files removed and replaced files restored.",
            bad & BAD_BOOT ? "WARNING: the partition boot sector could not be restored." : "",
            bad & BAD_MBR ? "WARNING: the master boot record could not be restored." : "", old_dir);
    flush_disks();
    trace("SETUP: rollback files=%d boot=%d mbr=%d", !!(bad & BAD_FILES), !!(bad & BAD_BOOT), !!(bad & BAD_MBR));
    trace("SETUP: failed: %s", why);
    stop("win98rw is not installed", t);
}

/* C:\WINDOWS\SETUP.1ST tells the first start what to do */
static int write_first(int *created)
{
    static struct item it;
    static char p[60];
    FILE *f;
    target_path(p, FIRST_PATH);
    f = fopen(p, "wb");
    if (!f)
        return -1;
    *created = 1;
    if (want_drivers)
        fprintf(f, "DRIVERS\r\n");
    list_open();
    while (list_next(&it))
        if (it.kind == 'L')
            fprintf(f, "L %s\r\n", it.path);
    if (ferror(f) || ferror(list) || !feof(list)) {
        fclose(f);
        return -1;
    }
    return fclose(f);
}

static void copy_files(void)
{
    static struct item it;
    static char p[100];
    u16 i = 0;
    u32 done = 0;
    page("copy", "Copying files", "Please wait, do not switch the computer off");
    list_open();
    while (install_next(&it)) {
        int created = 0, rc;
        if (it.kind == 'D') {
            target_path(p, it.path);
            mkdir(p);
        }
        if (it.kind != 'F' && it.kind != 'M')
            continue;
        fill(8, 1, C_BACK);
        at(2, 8, C_BACK, "\\%s", it.path);
        if (i >= nfiles || (it.kind == 'M') != (i + 1 == nfiles)) {
            strcpy(why, "SETUP.LST has changed.");
            failed(i, 0);
        }
        if (status[i] == REPLACE && move_old(it.path, 0)) {
            sprintf(why, "\\%s cannot be moved away.", it.path);
            failed(i, 0);
        }
        if (status[i] != SAME) {
            rc = it.kind == 'M' ? write_first(&created) : copy(&it, &created);
            if (created)
                status[i] |= CREATED;
            if (rc) {
                if (it.kind == 'M')
                    strcpy(why, "\\WINDOWS\\SETUP.1ST cannot be written.");
                failed((u16)(i + 1), 0);
            }
        }
        i++;
        if (it.kind == 'M')
            return;                 /* write_first reread the list */
        done += item_kb(&it);
        bar(done, all_kb);
    }
    strcpy(why, "SETUP.LST cannot be read.");
    failed(i, 0);
}

static void write_boot(void)
{
    static char p[40];
    struct disk *d = target->disk;
    int i, rc;
    page("bootwrite", "Making the partition start win98rw", "Please wait, do not switch the computer off");
    sprintf(p, "%s\\MBR.BIN", old_dir);
    rc = save_file(p, d->mbr, 512);
    sprintf(p, "%s\\BOOT.BIN", old_dir);
    rc |= save_file(p, old_boot, 512);
    if (rc) {
        strcpy(why, "The old boot sectors cannot be saved.");
        failed(nfiles, 0);
    }
    flush_disks();              /* the files are on the disk before it starts from them */
    if (write_checked(d, target->start, new_boot)) {
        rc = write_checked(d, target->start, old_boot) ? BAD_BOOT : 0;
        strcpy(why, "The boot sector cannot be written. If the BIOS has a \"virus warning\" or\n"
                    "\"boot sector protection\", turn it off.");
        failed(nfiles, rc);
    }
    if (write_mbr || change_active) {
        static u8 m[512];
        memcpy(m, d->mbr, 512);
        if (write_mbr)          /* the disk's signature and the table stay */
            memcpy(m, our_mbr, 0x1B8);
        for (i = 0; i < 4; i++)
            m[446 + i * 16] = i == target->entry ? 0x80 : 0;
        if (write_checked(d, 0, m)) {
            rc = write_checked(d, 0, d->mbr) ? BAD_MBR : 0;
            if (write_checked(d, target->start, old_boot))
                rc |= BAD_BOOT;
            strcpy(why, "The master boot record cannot be written. If the BIOS has a \"virus\n"
                        "warning\" or \"boot sector protection\", turn it off.");
            failed(nfiles, rc);
        }
    }
}

static void finish(void)
{
    page("done", "win98rw is installed", "Enter = Restart the computer");
    lines(6, C_BACK,
          "Take the setup disc or stick out before the computer starts again.\n"
          "\n"
          "The first start sets a few things up; the desktop follows.");
    if (want_drivers)
        lines(10, C_BACK, "It also looks for drivers and then restarts once.");
    at(2, 13, C_BACK, "The old boot sectors%s are in \\%s.", nreplace ? " and replaced files" : "", old_dir);
    while (key() != K_ENTER)
        ;
    reboot();
}

static int __far hard_error(unsigned deverr, unsigned err, unsigned __far *hdr)
{
    (void)deverr, (void)err, (void)hdr;
    return _HARDERR_FAIL;
}

static void install(void)
{
    static struct item it;
    static char clash[80], text[200];
    unsigned drive;
    int i;
    screen_init();
#if MIN_CPU > 4
    {
        u32 need = MIN_CPU == 5 ? 1UL << 23 : 1UL << 23 | 1UL << 15 | 1;
        if ((cpu_features() & need) != need)
            stop("This build is for a newer processor",
                 MIN_CPU == 5 ? "It needs MMX (Pentium MMX, K6 or newer). Use the setup medium of the\n486 build."
                              : "It needs MMX and CMOV (Pentium II/III, Crusoe). Use the setup medium of\n"
                                "the Pentium MMX or the 486 build.");
    }
#endif
    _dos_getdrive(&drive);
    medium = (char)('A' + drive - 1);
    crc_init();
    if (_dos_allocmem(COPYBUF >> 4, &drive))
        stop("Not enough memory", "Setup needs 640 KB of conventional memory.");
    buf = (u8 __far *)MK_FP(drive, 0);
    list_open();
    while (list_next(&it))
        if (it.kind == 'F')
            all_kb += item_kb(&it);
    welcome();
    find_disks();
    find_parts();
    choose();
    for (i = 0; i < 1000; i++) {
        sprintf(old_dir, "W98RWOLD.%03d", i);
        if (!on(target, old_dir))
            break;
    }
    if (i == 1000)
        stop("The partition cannot be used", "It has a thousand W98RWOLD folders: delete old ones.");
    if (plan(clash)) {
        sprintf(text, "\\%s is a file where Setup needs a folder, or a folder where it\nneeds a file. Rename it first.",
                clash);
        stop("Something is in the way", text);
    }
    if (need_kb + MARGIN_KB > target->free_kb) {
        sprintf(text, "%lu MB are needed and %lu MB are free. Nothing was changed.", (need_kb + MARGIN_KB + 1023) / 1024,
                target->free_kb / 1024);
        stop("Not enough room on the partition", text);
    }
    prepare_boot();
    show_files();
    show_boot();
    ask_drivers();
    confirm();
    copy_files();
    write_boot();
    trace("SETUP: installed");
    finish();
}

/* --------------------------------------------------------- the first start */

#define FIRST "C:\\" FIRST_PATH

/* INT 21h AX=7139h, from the kernel: makes a directory with a long name */
static int long_mkdir(const char *path)
{
    union REGS r;
    struct SREGS s;
    segread(&s);
    r.x.ax = 0x7139;
    r.x.dx = FP_OFF(path);
    s.ds = FP_SEG(path);
    r.x.cflag = 1;
    int86x(0x21, &r, &r, &s);
    return r.x.cflag ? r.x.ax : 0;
}

static void first_start(void)
{
    static char b[120], path[120];
    union REGS r;
    FILE *f;
    int drivers = 0, rc;
    r.x.ax = 0xD900;            /* the kernel's installation check (loader/w98rw.asm) */
    r.x.bx = 0;
    int86(0x2F, &r, &r);
    if (r.x.bx != 0x5739)
        return;                 /* it did not start: at another start then */
    f = fopen(FIRST, "r");
    if (!f)
        return;
    printf("Setting up win98rw...\n");
    while (fgets(b, sizeof b, f)) {
        char *e = strpbrk(b, "\r\n");
        if (e)
            *e = 0;
        if (!strcmp(b, "DRIVERS"))
            drivers = 1;
        if (b[0] == 'L') {
            sprintf(path, "C:\\%s", b + 2);
            rc = long_mkdir(path);
            trace("SETUP: folder %s: %d", path, rc);
        }
    }
    fclose(f);
    unlink(FIRST);              /* before the drivers: a hang there must not come back */
    if (!drivers) {
        trace("SETUP: first start done");
        return;
    }
    printf("Looking for drivers for this computer...\n\n");
    fflush(stdout);
    rc = spawnl(P_WAIT, "C:\\WINDOWS\\W32RUN.COM", "W32RUN", "C:\\WINDOWS\\DRVINST.EXE", "/F", "/A", NULL);
    trace("SETUP: DRVINST: %d", rc);
    if (rc)
        printf("\nNot every driver could be installed. See Control Panel, Drivers.\n");
    printf("\nThe computer restarts in 10 seconds (press a key to restart now).\n");
    {
        volatile u32 __far *clock = (u32 __far *)MK_FP(0x40, 0x6C);
        u32 t = *clock;
        while (*clock - t < 182 && !kbhit())
            ;
    }
    flush_disks();
    reboot();
}

int main(int argc, char **argv)
{
    int i, first = 0;
    for (i = 1; i < argc; i++) {
        if (!stricmp(argv[i], "/T"))
            testmode = 1;
        else if (!stricmp(argv[i], "/F"))
            first = 1;
        else {
            printf("SETUP [/T] installs win98rw (docs/SETUP.md)\n");
            return 1;
        }
    }
    _harderr(hard_error);
    if (first)
        first_start();
    else
        install();
    return 0;
}
