/* SPDX-License-Identifier: GPL-2.0-or-later */
#define MAXPART (4 * MAXDISK)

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
static struct part *target;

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
