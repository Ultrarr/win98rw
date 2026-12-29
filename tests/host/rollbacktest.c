/* Exercise the DOS installer's selection and rollback code with a scripted
 * keyboard and an in-memory target disk. No real disk operations.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <strings.h>
#define stricmp strcasecmp
#endif

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned long u32;
#define __far
#define MAXDISK 8
enum { C_BACK, C_PICK, C_HIGH, C_WARN };
enum { K_UP, K_DOWN, K_ENTER, K_PGUP, K_PGDN };
static int more_disks;
struct disk { int number; };
static int disk_number(const struct disk *d) { return d->number; }
static int selection, row, shown, page_no, pages, next_key, skip;
static void trace(const char *fmt, ...) { (void)fmt; }

static void page(const char *name, const char *title, const char *keys)
{
    (void)name; (void)title; (void)keys;
    selection = -1;
    shown = page_no = pages = 0;
}

static void fill(int y, int n, u8 color)
{
    assert(y >= 7 && y + n <= 21 && color == C_BACK);
}

static void put(int x, int y, u8 color, const char *s)
{
    assert(x == 2 && y <= 6 && (color == C_HIGH || color == C_WARN) && *s);
}

static void lines(int y, u8 color, const char *s)
{
    assert(y == 22 && color == C_BACK && *s);
}

static void at(int x, int y, u8 color, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    if (y == 4) {
        assert(x == 64 && color == C_HIGH && !strcmp(fmt, "Page %d of %d"));
        page_no = va_arg(ap, int);
        pages = va_arg(ap, int);
    } else {
        int disk = va_arg(ap, int);
        int entry = va_arg(ap, int);
        int index = (disk - 1) * 4 + entry - 1;
        assert(x == 2 && y == 7 + shown && shown < 14);
        assert(index == (page_no - 1) * 14 + shown);
        if (color == C_PICK) {
            assert(selection == -1);
            selection = index;
            row = y;
        }
        shown++;
    }
    va_end(ap);
}

static u16 key(void)
{
    /* Down from entry 1 through three pages, then up and down at the
     * end. In the second run entries 14 through 31 are unavailable. */
    int last = skip ? 13 : 31;
    assert(next_key <= last + 3);
    int want = next_key < last ? next_key : next_key == last + 2 ? (skip ? 12 : 30) : 31;
    assert(pages == 3 && page_no == want / 14 + 1);
    assert(selection == want && row == 7 + want % 14);
    assert(shown == (page_no == 3 ? 4 : 14));
    next_key++;
    if (next_key == last + 2)
        return K_UP;
    return next_key == last + 4 ? K_ENTER : K_DOWN;
}

static void quit_key(u16 k) { (void)k; }
#include "../../tools/setup/choose.inc"

static void partitions(void)
{
    static struct disk disks[MAXDISK];
    nparts = MAXPART;
    assert(nparts == 32);
    for (int i = 0; i < nparts; i++) {
        parts[i].disk = &disks[i / 4];
        parts[i].disk->number = i / 4 + 1;
        parts[i].entry = i % 4;
        parts[i].letter = 'D';
    }
    for (skip = 0; skip < 2; skip++) {
        if (skip)
            for (int i = 13; i < 31; i++)
                parts[i].no = "NTFS";
        next_key = 0;
        target = NULL;
        choose();
        assert(target == &parts[31]);
    }
}

enum { _A_NORMAL = 0, _A_RDONLY = 1, _A_HIDDEN = 2, _A_SYSTEM = 4, _A_ARCH = 32 };
enum { MISSING, ORIGINAL, COPIED };
struct file { const char *name; int contents; unsigned attr; };
static struct file disk[] = {
    { "D:\\KEEP", ORIGINAL, 0 },
    { "D:\\NEWFILE", COPIED, 0 },
    { "D:\\WINDOWS\\OLD", COPIED, 0 },
    { "D:\\W98RWOLD.007\\WINDOWS\\OLD", ORIGINAL, _A_RDONLY },
    { "D:\\WINDOWS\\SETUP.1ST", COPIED, 0 },
    { "D:\\W98RWOLD.007\\WINDOWS\\SETUP.1ST", ORIGINAL, _A_HIDDEN },
    { "D:\\W98RWOLD.007\\BOOT.BIN", ORIGINAL, 0 },
    { "D:\\W98RWOLD.007\\MBR.BIN", ORIGINAL, 0 }
};
static struct file *blocked;
static int flushed;
static char message[600];

static struct file *lookup(const char *name)
{
    for (size_t i = 0; i < sizeof disk / sizeof disk[0]; i++)
        if (!strcmp(disk[i].name, name))
            return &disk[i];
    abort();
}
static int get_attr(const char *path, unsigned *v) { *v = lookup(path)->attr; return 0; }
static int set_attr(const char *path, unsigned v) { lookup(path)->attr = v; return 0; }
static int remove_file(const char *path)
{
    struct file *f = lookup(path);
    assert(f->contents == COPIED && !f->attr);
    if (f == blocked)
        return -1;
    f->contents = MISSING;
    return 0;
}
static int move_file(const char *from, const char *to)
{
    struct file *a = lookup(from), *b = lookup(to);
    assert(a->contents == ORIGINAL && !a->attr);
    if (b->contents != MISSING)
        return -1;
    b->contents = a->contents;
    a->contents = MISSING;
    return 0;
}
static void stop(const char *title, const char *text)
{
    assert(!strcmp(title, "win98rw is not installed") && flushed);
    assert(strlen(text) < sizeof message);
    strcpy(message, text);
}
static void flush_disks(void) { flushed++; }

#define _dos_getfileattr get_attr
#define _dos_setfileattr set_attr
#define mkdir(path) abort()
#define unlink remove_file
#define rename move_file
#include "../../tools/setup/files.inc"

static void rollback(void)
{
    strcpy(old_dir, "W98RWOLD.007");
    strcpy(why, "Injected failure");
    list = fopen("tests/host/setup.lst", "r");
    assert(list);
    status[0] = SAME;
    status[1] = NEW | CREATED;
    status[2] = status[3] = REPLACE | CREATED;
    struct file initial[sizeof disk / sizeof disk[0]];
    memcpy(initial, disk, sizeof disk);
    for (int i = 0; i <= 2; i++) {
        memcpy(disk, initial, sizeof disk);
        blocked = i ? &disk[i] : NULL;
        flushed = 0;
        message[0] = 0;
        failed(4, i == 2 ? BAD_BOOT | BAD_MBR : 0);
        assert(flushed && strstr(message, why) && strstr(message, "Backup folder: \\W98RWOLD.007"));
        assert(!!strstr(message, "File rollback incomplete") == !!i);
        assert(!!strstr(message, "replaced files restored") == !i);
        assert(!!strstr(message, "boot sector could not be restored") == (i == 2));
        assert(!!strstr(message, "master boot record could not be restored") == (i == 2));
        assert(disk[0].contents == ORIGINAL);
        assert(disk[1].contents == (i == 1 ? COPIED : MISSING));
        assert(disk[2].contents == (i == 2 ? COPIED : ORIGINAL));
        assert(disk[3].contents == (i == 2 ? ORIGINAL : MISSING));
        assert(disk[i == 2 ? 3 : 2].attr == _A_RDONLY);
        assert(disk[4].contents == ORIGINAL && disk[4].attr == _A_HIDDEN && !disk[5].contents);
        assert(disk[6].contents == ORIGINAL && disk[7].contents == ORIGINAL);
    }
    fclose(list);
}

int main(void)
{
    partitions();
    rollback();
    puts("rollbacktest: 32 partitions, failed deletes and backup recovery: PASS");
    return 0;
}
