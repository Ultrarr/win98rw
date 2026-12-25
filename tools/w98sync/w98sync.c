/* W98SYNC.EXE - takes changed files over the serial port before win98rw
 * starts (docs/W98LINK.md, "Updating the disk"). FDCONFIG.SYS runs it
 * (INSTALL=) before W98RW.COM, so even the kernel can be replaced.
 *
 * It listens on COM1 for a moment (1 s). When the other computer
 * (w98link "sync") calls, it answers the requests of the serial test
 * link's protocol (the same frames with CRC-32 as W98AGENT): HELLO, READ
 * of the list of what it has ("?LIST"), MKDIR, WRITE (LZ4), CRC, REPLACE,
 * DEL and QUIT. A file is sent as W98LINK.TMP next to its place and takes
 * it by REPLACE, so a transfer that breaks off leaves the old one.
 * It keeps C:\W98SYNC.LST: each file whose CRC-32 it has computed, with
 * size, date and time. At the start an entry counts only while the file
 * still has that size, date and time, so a file changed some other way
 * is sent again. The other computer sends only the files whose CRC
 * differs from the list, checks each with CRC (which puts it on the
 * list) and says QUIT; the list is written and DOS goes on to W98RW.
 *
 * It takes the line speed at which the other computer calls: it listens at
 * 115200 baud for half of the time and at 57600 for the other half.
 *
 * Usage: W98SYNC [/P:port] [/B:baud] [/W:ms]   (3F8h, both speeds, 1000)
 * Polled UART, no interrupts: the protocol is one request, one answer.
 * Built with Open Watcom for DOS (large model).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <conio.h>
#include <dos.h>
#include <direct.h>
#include <io.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned long u32;

#define MAXP 1100
#define CHUNK 1024
#define MAXF 800
#define PART "W98LINK.TMP"          /* the clients' name for a file on its way */
#define LIST_PATH "C:\\W98SYNC.LST"
#define HALF_MS 300                 /* a frame's bytes do not come further apart */
#define HELLO_MS 5000               /* a caller who does not read the list wants no sync */
#define AWAY_MS 60000UL             /* the link broke: the clients try for less */

enum { T_HELLO = 1, T_READ = 4, T_WRITE = 5, T_DEL = 6, T_MKDIR = 7, T_CRC = 9, T_REPLACE = 10,
       T_QUIT = 0x16, T_ERROR = 0xFF };

static u16 base = 0x3F8;

/* ---------------------------------------------------------------- time */

static u32 ticks(void) { return *(volatile u32 __far *)MK_FP(0x40, 0x6C); }
static u32 ms_ticks(u32 ms) { return (ms * 182 + 9999) / 10000; }

/* ------------------------------------------------------------ the UART */

static int present(void)
{
    u8 old;
    int ok;
    if (inp(base + 5) == 0xFF)
        return 0;
    old = (u8)inp(base + 4);
    outp(base + 4, 0x1A);
    ok = (inp(base + 6) & 0xF0) == 0x90;
    outp(base + 4, 0x15);
    ok = ok && (inp(base + 6) & 0xF0) == 0x60;
    outp(base + 4, old);
    return ok;
}

static void setup(u32 baud)
{
    u16 div = (u16)(115200UL / baud);
    outp(base + 1, 0);
    outp(base + 3, 0x80);
    outp(base + 0, div & 0xFF);
    outp(base + 1, div >> 8);
    outp(base + 3, 0x03);
    outp(base + 2, 0x07);           /* FIFOs on, emptied */
    outp(base + 4, 0x03);           /* DTR, RTS */
    (void)inp(base + 5);
    (void)inp(base + 0);
}

static int getc_(void)
{
    if (!(inp(base + 5) & 1))
        return -1;
    return inp(base + 0);
}

static void putc_(u8 c)
{
    u16 i;
    for (i = 0; i < 60000U && !(inp(base + 5) & 0x20); i++)
        ;
    outp(base + 0, c);
}

/* -------------------------------------------------------------- CRC-32 */

static u32 crc_tab[256];

static void crc_init(void)
{
    u32 i, c;
    int k;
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

static u32 rd32(const u8 __far *p) { return p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
static void wr32(u8 __far *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24); }

/* ---------------------------------------------------------------- LZ4 */

/* exactly out bytes from n packed ones: 0, or -1 if damaged */
static int lz4_unpack(const u8 __far *s, u16 n, u8 __far *d, u16 out)
{
    u16 i = 0, o = 0, lit, m, off;
    u8 t, b;
    for (;;) {
        if (i >= n)
            return -1;
        t = s[i++];
        lit = t >> 4;
        if (lit == 15)
            do {
                if (i >= n)
                    return -1;
                b = s[i++];
                lit += b;
            } while (b == 255);
        if (lit > n - i || lit > out - o)
            return -1;
        _fmemcpy(d + o, s + i, lit);
        i += lit;
        o += lit;
        if (i == n)
            return o == out ? 0 : -1;
        if (n - i < 2)
            return -1;
        off = s[i] | s[i + 1] << 8;
        i += 2;
        if (!off || off > o)
            return -1;
        m = (t & 15) + 4;
        if ((t & 15) == 15)
            do {
                if (i >= n)
                    return -1;
                b = s[i++];
                m += b;
            } while (b == 255);
        if (m > out - o)
            return -1;
        while (m--) {
            d[o] = d[o - off];
            o++;
        }
    }
}

/* ------------------------------------------------------------ the list */

struct ent { char path[68]; u32 size, crc; u16 date, time; };
static struct ent __far *ents;
static int nents;

static void upper(char *s)
{
    for (; *s; s++)
        if (*s >= 'a' && *s <= 'z')
            *s -= 32;
}

/* the file's size, date and time now: 0 if it is not there */
static int stamp(const char *path, u32 *size, u16 *date, u16 *time)
{
    struct find_t f;
    if (_dos_findfirst(path, _A_NORMAL | _A_RDONLY | _A_HIDDEN | _A_SYSTEM | _A_ARCH, &f))
        return 0;
    *size = f.size;
    *date = f.wr_date;
    *time = f.wr_time;
    return 1;
}

static int find(const char *path)
{
    int i;
    for (i = 0; i < nents; i++)
        if (!_fstrcmp(ents[i].path, path))
            return i;
    return -1;
}

/* path's name, after its folder */
static char *base_of(char *path)
{
    char *s = strrchr(path, '\\');
    return s ? s + 1 : path[0] && path[1] == ':' ? path + 2 : path;
}

static struct ent part;             /* what CRC found out about a file on its way */

static void set_ent(struct ent __far *e, u32 size, u32 crc, u16 date, u16 time)
{
    e->size = size;
    e->crc = crc;
    e->date = date;
    e->time = time;
}

static void put_ent(char *path, u32 size, u32 crc, u16 date, u16 time)
{
    int i;
    if (!strcmp(base_of(path), PART)) {
        strcpy(part.path, path);    /* on the list once it has its own name */
        set_ent(&part, size, crc, date, time);
        return;
    }
    i = find(path);
    if (i < 0) {
        if (nents == MAXF)
            return;
        i = nents++;
        _fstrcpy(ents[i].path, path);
    }
    set_ent(&ents[i], size, crc, date, time);
}

static void load_list(void)
{
    char line[128], path[68];
    u32 size, crc, s2;
    unsigned date, time;
    u16 d2, t2;
    FILE *f = fopen(LIST_PATH, "r");
    if (!f)
        return;
    while (fgets(line, sizeof line, f))
        if (sscanf(line, "%67s %lu %lx %u %u", path, &size, &crc, &date, &time) == 5 &&
            stamp(path, &s2, &d2, &t2) && s2 == size && d2 == date && t2 == time)
            put_ent(path, size, crc, (u16)date, (u16)time);
    fclose(f);
}

static void save_list(void)
{
    int i;
    FILE *f = fopen(LIST_PATH, "w");
    if (!f)
        return;
    for (i = 0; i < nents; i++)
        fprintf(f, "%s %lu %08lX %u %u\n", ents[i].path, ents[i].size, ents[i].crc, ents[i].date, ents[i].time);
    fclose(f);
}

/* ------------------------------------------------------------ frames */

static u8 __far *out;               /* the answer: kept for a request that comes again */
static u16 out_n;
static u8 __far *pay;
static u8 __far *rx;
static u8 __far *raw;
static u8 __far *fbuf;

static void reply(u8 type, u8 seq, u16 len)
{
    u16 i;
    out[0] = 0xA5;
    out[1] = 0x5A;
    out[2] = type;
    out[3] = seq;
    out[4] = (u8)len;
    out[5] = (u8)(len >> 8);
    wr32(out + 6 + len, crc32(0, out + 2, 4 + len));
    out_n = 6 + len + 4;
    for (i = 0; i < out_n; i++)
        putc_(out[i]);
}

static void fail(u8 seq, u32 err)
{
    wr32(pay, err ? err : 31);
    reply(T_ERROR, seq, 4);
}

static const char *str_at(const u8 __far *p, u16 n, u16 at, char *buf, u16 cap)
{
    u16 i;
    for (i = at; i < n && i - at < cap; i++)
        if (!(buf[i - at] = (char)p[i]))
            return buf;
    return NULL;
}

static void hello(u8 seq)
{
    char t[96];
    wr32(pay, 2);                   /* the protocol: with REPLACE */
    wr32(pay + 4, MAXP);
    wr32(pay + 8, CHUNK);
    sprintf(t, "win98rw sync loader, %d files on its list", nents);
    _fstrcpy((char __far *)pay + 12, t);
    reply(T_HELLO | 0x80, seq, 12 + (u16)strlen(t) + 1);
}

/* READ of "?LIST": the list as text, "path size crc" lines */
static u8 __far *listtxt;
static u16 listtxt_n;

static void make_list(void)
{
    int i;
    char l[100];
    listtxt_n = 0;
    for (i = 0; i < nents; i++) {
        u16 k;
        sprintf(l, "%s %lu %08lX\n", ents[i].path, ents[i].size, ents[i].crc);
        k = (u16)strlen(l);
        if (listtxt_n + k > 65000U)
            break;
        _fmemcpy(listtxt + listtxt_n, l, k);
        listtxt_n += k;
    }
}

static void do_read(u8 seq, const u8 __far *p, u16 n)
{
    char path[80];
    u32 off, len;
    if (!str_at(p, n, 8, path, sizeof path))
        { fail(seq, 87); return; }
    off = rd32(p);
    len = rd32(p + 4);
    if (len > CHUNK)
        len = CHUNK;
    if (strcmp(path, "?LIST"))
        { fail(seq, 2); return; }        /* only the list: files go the other way */
    if (!off)
        make_list();
    if (off > listtxt_n)
        off = listtxt_n;
    if (len > listtxt_n - off)
        len = listtxt_n - off;
    wr32(pay, listtxt_n);
    _fmemcpy(pay + 4, listtxt + (u16)off, (u16)len);
    reply(T_READ | 0x80, seq, 4 + (u16)len);
}

static void do_write(u8 seq, const u8 __far *p, u16 n)
{
    char path[80];
    u32 off, flags;
    u16 pl, dn;
    const u8 __far *data;
    int h;
    unsigned w;
    if (n < 10)
        { fail(seq, 87); return; }
    off = rd32(p);
    flags = rd32(p + 4);
    pl = p[8] | p[9] << 8;
    if (10 + pl > n || !pl || pl > sizeof path || !str_at(p, 10 + pl, 10, path, sizeof path))
        { fail(seq, 87); return; }
    upper(path);
    data = p + 10 + pl;
    dn = n - 10 - pl;
    if (flags & 2) {
        u32 rn;
        if (dn < 4)
            { fail(seq, 87); return; }
        rn = rd32(data);
        if (rn > 4096 || lz4_unpack(data + 4, dn - 4, raw, (u16)rn))
            { fail(seq, 13); return; }
        data = raw;
        dn = (u16)rn;
    }
    if (flags & 1) {
        _dos_setfileattr(path, _A_NORMAL);
        if (_dos_creat(path, _A_NORMAL, &h))
            { fail(seq, 5); return; }
    } else if (_dos_open(path, 2, &h))
        { fail(seq, 2); return; }
    if (lseek(h, (long)off, SEEK_SET) != (long)off || (dn && (_dos_write(h, (void __far *)data, dn, &w) || w != dn))) {
        _dos_close(h);
        { fail(seq, 112); return; }      /* disk full */
    }
    if (_dos_close(h))
        { fail(seq, 29); return; }
    wr32(pay, dn);
    reply(T_WRITE | 0x80, seq, 4);
}

static void do_mkdir(u8 seq, const u8 __far *p, u16 n)
{
    char path[80];
    if (!str_at(p, n, 0, path, sizeof path))
        { fail(seq, 87); return; }
    if (mkdir(path)) {
        struct find_t f;            /* there already is one: fine */
        if (_dos_findfirst(path, _A_SUBDIR, &f) || !(f.attrib & _A_SUBDIR))
            { fail(seq, 3); return; }
    }
    reply(T_MKDIR | 0x80, seq, 0);
}

static int there(const char *path)
{
    struct find_t f;
    return !_dos_findfirst(path, _A_NORMAL | _A_RDONLY | _A_HIDDEN | _A_SYSTEM | _A_ARCH, &f);
}

/* the file's data and its directory entry out of the DOS buffers: 0 or the error */
static unsigned commit(const char *path)
{
    int h;
    unsigned e = _dos_open(path, 0, &h);
    if (e)
        return e;
    e = _dos_commit(h);
    _dos_close(h);
    return e;
}

/* The file at the first path takes the place of the second in the same
 * folder. The old one steps aside as W98LINK.000 (or the next free number:
 * one that is there may be all that is left of a file after a power
 * failure) and goes when the new one is on the disk. */
static void do_replace(u8 seq, const u8 __far *p, u16 n)
{
    char from[80], to[80], old[96];
    unsigned i, e, had;
    if (!str_at(p, n, 0, from, sizeof from) || !str_at(p, n, (u16)strlen(from) + 1, to, sizeof to))
        { fail(seq, 87); return; }
    upper(from);
    upper(to);
    had = there(to);
    if (had) {
        strcpy(old, to);
        for (i = 0; i < 1000; i++) {
            sprintf(base_of(old), "W98LINK.%03u", i);
            if (!there(old))
                break;
        }
        _dos_setfileattr(to, _A_NORMAL);
        if (rename(to, old))
            { fail(seq, 5); return; }
    }
    e = rename(from, to) ? 5 : 0;
    if (!e && (e = commit(to)) != 0)
        unlink(to);
    if (e) {
        if (had)
            rename(old, to);
        { fail(seq, e); return; }
    }
    if (had)
        unlink(old);
    if (!strcmp(part.path, from) && strlen(to) < sizeof part.path)
        put_ent(to, part.size, part.crc, part.date, part.time);
    part.path[0] = 0;
    reply(T_REPLACE | 0x80, seq, 0);
}

static void do_del(u8 seq, const u8 __far *p, u16 n)
{
    char path[80];
    if (!str_at(p, n, 0, path, sizeof path))
        { fail(seq, 87); return; }
    if (unlink(path))
        { fail(seq, 2); return; }
    reply(T_DEL | 0x80, seq, 0);
}

static void do_crc(u8 seq, const u8 __far *p, u16 n)
{
    char path[80];
    int h;
    unsigned got, e;
    u32 c = 0, size = 0, s2;
    u16 d, t;
    if (!str_at(p, n, 0, path, sizeof path))
        { fail(seq, 87); return; }
    upper(path);
    if (_dos_open(path, 0, &h))
        { fail(seq, 2); return; }
    do {
        e = _dos_read(h, fbuf, 16384, &got);
        if (e) {
            _dos_close(h);
            { fail(seq, e); return; }    /* not the CRC of the part before it */
        }
        c = crc32(c, fbuf, got);
        size += got;
    } while (got);
    _dos_close(h);
    if (strlen(path) < sizeof ents[0].path && stamp(path, &s2, &d, &t))
        put_ent(path, size, c, d, t);
    wr32(pay, size);
    wr32(pay + 4, c);
    reply(T_CRC | 0x80, seq, 8);
}

static int last_seq = -1, last_type = -1;

/* 1: QUIT */
static int handle(u8 type, u8 seq, const u8 __far *p, u16 n)
{
    if (seq == last_seq && type == last_type && out_n) {
        u16 i;
        for (i = 0; i < out_n; i++)
            putc_(out[i]);
        return 0;
    }
    last_seq = seq;
    last_type = type;
    switch (type) {
    case T_HELLO: hello(seq); break;
    case T_READ: do_read(seq, p, n); break;
    case T_WRITE: do_write(seq, p, n); break;
    case T_MKDIR: do_mkdir(seq, p, n); break;
    case T_CRC: do_crc(seq, p, n); break;
    case T_REPLACE: do_replace(seq, p, n); break;
    case T_DEL: do_del(seq, p, n); break;
    case T_QUIT:
        save_list();
        reply(T_QUIT | 0x80, seq, 0);
        return 1;
    default: fail(seq, 1); break;
    }
    return 0;
}

static u32 num(const char *s)
{
    return strtoul(s, NULL, s[0] == '0' && (s[1] | 0x20) == 'x' ? 16 : 10);
}

int main(int argc, char **argv)
{
    u32 baud = 0, wait_ms = 1000, t0, idle, came;
    u16 rx_n = 0, at;
    int i, session = 0, listed = 0, second = 0, quit = 0;
    for (i = 1; i < argc; i++) {
        char *a = argv[i];
        if (a[0] != '/' || !a[1] || a[2] != ':')
            continue;
        switch (a[1] | 0x20) {
        case 'p': base = (u16)strtoul(a + 3, NULL, 16); break;
        case 'b':
            baud = num(a + 3);
            if (!baud || baud > 115200)
                return 0;
            break;
        case 'w': wait_ms = num(a + 3); break;
        }
    }
    if (!wait_ms || !present())
        return 0;
    ents = _fmalloc(sizeof(struct ent) * MAXF);
    out = _fmalloc(6 + MAXP + 4);
    rx = _fmalloc(2 * (6 + MAXP + 4));
    raw = _fmalloc(4096);
    fbuf = _fmalloc(16384);
    listtxt = _fmalloc(65000U);
    if (!ents || !out || !rx || !raw || !fbuf || !listtxt)
        return 0;
    pay = out + 6;
    crc_init();
    setup(baud ? baud : 115200);
    printf("W98SYNC: listening on %X for %lu ms\n", base, wait_ms);
    t0 = idle = came = ticks();
    while (!quit) {
        int c = getc_();
        if (c < 0) {
            u32 now = ticks();
            if (!session && now - t0 > ms_ticks(wait_ms))
                break;              /* nobody called */
            if (!session && !baud && !second && now - t0 > ms_ticks(wait_ms / 2)) {
                second = 1;
                setup(57600);
                rx_n = 0;
            }
            if (session && now - idle > ms_ticks(listed ? AWAY_MS : HELLO_MS))
                break;              /* the other computer went away */
            if (session && kbhit()) {
                while (kbhit())
                    getch();
                break;
            }
            if (!rx_n || now - came <= ms_ticks(HALF_MS))
                continue;
            at = 1;                 /* a frame's rest was lost: the next may be behind it */
        } else {
            if (rx_n < 2 * (6 + MAXP + 4))
                rx[rx_n++] = (u8)c;
            came = ticks();
            at = 0;
        }
        while (!quit && rx_n - at >= 6) {
            u16 len;
            if (rx[at] != 0xA5 || rx[at + 1] != 0x5A) {
                at++;
                continue;
            }
            len = rx[at + 4] | rx[at + 5] << 8;
            if (len > MAXP) {
                at++;
                continue;
            }
            if (rx_n - at < 6 + len + 4)
                break;
            if (crc32(0, rx + at + 2, 4 + len) != rd32(rx + at + 6 + len)) {
                at++;
                continue;
            }
            if (!session) {
                if (rx[at + 2] != T_HELLO) {
                    at++;           /* meant for the agent: it repeats that later */
                    continue;
                }
                while (kbhit())
                    getch();
                load_list();
                printf("W98SYNC: the other computer calls; %d files on the list\n"
                       "W98SYNC: a key goes on without it\n", nents);
                session = 1;
                idle = ticks();
            }
            quit = handle(rx[at + 2], rx[at + 3], rx + at + 6, len);
            if (rx[at + 2] == T_READ)
                listed = 1;
            if (out[2] != T_ERROR && rx[at + 2] != T_HELLO)
                idle = ticks();     /* "hello" again and again does not hold up the start */
            at += 6 + len + 4;
        }
        if (at) {
            _fmemmove(rx, rx + at, rx_n - at);
            rx_n -= at;
        }
    }
    if (session)
        printf(quit ? "W98SYNC: done\n" : "W98SYNC: the other computer went away\n");
    if (session && !quit)
        save_list();
    return 0;
}
