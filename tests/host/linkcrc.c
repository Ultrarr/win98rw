/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The CRC command of W98AGENT (-DAGENT) and of W98SYNC (-DSYNC) on a file
 * in memory whose reads can fail (docs/W98LINK.md): a failed read is the
 * read's error, never the CRC of the part before it. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint32_t u32;
typedef uint16_t u16;
typedef uint8_t u8;

static u8 file[100000];
static u32 file_n, pos, calls, fail_at;     /* fail_at: the read that fails, from 1; 0: none */
static int is_open;
static u32 answer_n, error;                 /* the answer's length, or the error */
static u8 pay[64];
enum { BAD_READ = 23 };                     /* a CRC error on the disk, for Win32 and DOS alike */

/* the next bytes of the file: 0 if this read fails */
static int next_bytes(void *to, u32 n, u32 *got)
{
    assert(is_open);
    *got = 0;
    if (++calls == fail_at)
        return 0;
    *got = n < file_n - pos ? n : file_n - pos;
    memcpy(to, file + pos, *got);
    pos += *got;
    return 1;
}

static void open_file(void) { assert(!is_open); is_open = 1; pos = calls = 0; }
static void close_file(void) { assert(is_open); is_open = 0; }

#ifdef AGENT
typedef u32 DWORD;
typedef int HANDLE;
enum { INVALID_HANDLE_VALUE = -1, ERROR_INVALID_PARAMETER = 87 };
static u32 last_error;
static HANDLE open_read(const char *path) { (void)path; open_file(); return 1; }
static int ReadFile(HANDLE f, void *to, u32 n, DWORD *got, void *ov)
{
    (void)f, (void)ov;
    int ok = next_bytes(to, n, got);
    if (!ok)
        last_error = BAD_READ;
    return ok;
}
static DWORD GetLastError(void) { return last_error; }
static void CloseHandle(HANDLE f) { (void)f; close_file(); last_error = 0; }
static void reply(u32 len) { answer_n = len; }
static void fail(u32 err) { error = err; }
#include "linkcrc.inc"
static void ask(void) { do_crc((const u8 *)"C:\\A.BIN", 9); }
#else
#define __far
enum { T_CRC = 9, T_ERROR = 0xFF };
static u8 fbuf[16384];
static struct { char path[68]; } ents[1];
static int listed;                          /* the file went on the list */
static void upper(char *s) { (void)s; }
static unsigned _dos_open(const char *path, unsigned mode, int *h) { (void)path, (void)mode; open_file(); *h = 5; return 0; }
static unsigned _dos_close(int h) { (void)h; close_file(); return 0; }
static unsigned _dos_read(int h, void *to, unsigned n, unsigned *got)
{
    u32 k;
    (void)h;
    int ok = next_bytes(to, n, &k);
    *got = k;
    return ok ? 0 : BAD_READ;
}
static int stamp(const char *path, u32 *size, u16 *date, u16 *time)
{
    (void)path;
    *size = file_n;
    *date = *time = 0;
    return 1;
}
static void put_ent(const char *path, u32 size, u32 crc, u16 date, u16 time)
{
    (void)path, (void)size, (void)crc, (void)date, (void)time;
    listed++;
}
static void reply(u8 type, u8 seq, u16 len);
#include "linkcrc.inc"
static void reply(u8 type, u8 seq, u16 len)
{
    assert(seq == 7);
    if (type == T_ERROR) {
        assert(len == 4);
        error = rd32(pay);
    } else {
        assert(type == (T_CRC | 0x80));
        answer_n = len;
    }
}
static void ask(void) { listed = 0; do_crc(7, (const u8 *)"C:\\A.BIN", 9); }
#endif

/* the CRC of the whole file, a bit at a time */
static u32 plain_crc(void)
{
    u32 c = ~0u;
    for (u32 i = 0; i < file_n; i++) {
        c ^= file[i];
        for (int k = 0; k < 8; k++)
            c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
    }
    return ~c;
}

static void check(u32 size, u32 bad)
{
    file_n = size;
    fail_at = bad;
    answer_n = error = 0;
    memset(pay, 0xEE, sizeof pay);
    ask();
    assert(!is_open);
    if (bad) {
        assert(calls == bad && error == BAD_READ && !answer_n);
    } else {
        assert(!error && answer_n == 8 && rd32(pay) == size && rd32(pay + 4) == plain_crc());
    }
#ifdef SYNC
    assert(listed == !bad);
#endif
}

int main(void)
{
    static const u32 sizes[] = { 0, 1, 16384, 32768, 32769, sizeof file };
    crc_init();
    for (u32 i = 0; i < sizeof file; i++)
        file[i] = (u8)(i * 7 + (i >> 8));
    for (u32 i = 0; i < sizeof sizes / sizeof *sizes; i++) {
        check(sizes[i], 0);
        u32 reads = calls;                  /* the last one finds the end */
        for (u32 bad = 1; bad <= reads; bad++)
            check(sizes[i], bad);
    }
    puts("linkcrc: PASS");
    return 0;
}
