/* SPDX-License-Identifier: GPL-2.0-or-later */
/* python3 tests/host/writeyield.py
 * Use the real KERNEL32 code with a scripted vendor call and a synchronous
 * observer in place of the scheduler. This checks ordering, not elapsed time. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../common/vendor/files.h"

#ifndef EXPECT_FINAL
#define EXPECT_FINAL K32_WRITE_PASS
#endif

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32, DWORD, HANDLE;
typedef DWORD *LPDWORD;
typedef const void *LPCVOID;
typedef void *LPOVERLAPPED;
typedef int BOOL;
#define LOCALCALL static
#define EXPORT
#define WINAPI
enum {
    FALSE, TRUE, H_FILE, FILE_HANDLE = 12, OLD_SIZE = 4711, KERNEL_HANDLE = 17,
    ERROR_INVALID_FUNCTION = 1, ERROR_FILE_NOT_FOUND = 2, ERROR_PATH_NOT_FOUND = 3,
    ERROR_TOO_MANY_OPEN_FILES = 4, ERROR_ACCESS_DENIED = 5, ERROR_INVALID_HANDLE = 6,
    ERROR_NOT_ENOUGH_MEMORY = 8, ERROR_NO_MORE_FILES = 18, ERROR_FILE_EXISTS = 80,
    ERROR_DISK_FULL = 112, ERROR_BUSY = 170, ERROR_NOACCESS = 998
};
struct thread { u16 io_file; u8 io_owned; };
struct hobj { u16 dos; u32 code; };
struct rm { u32 eax, ebx, ecx, edx; };
static struct thread self;
static u32 caller_pc, last_error;
static struct hobj *h_get(HANDLE h, int type);
static u32 kio_call(u32 fn, u32 *b, u32 *c, u32 *d, const void *src, void *dst);
static void k32_pass(void);
static u32 clock_ms;
static u32 k32_ms(void) { return clock_ms; }
static int kio_stat(u32 kh, u32 *size, u32 *datetime);
static void write_undo(u32 kh, u32 done, u32 size);
#define k32_self() (&self)
#define SETERR(e) (last_error = (e))
static BOOL fail(DWORD e) { SETERR(e); return FALSE; }
#define ini_changed() ((void)0)
#define con_obj(h) (-1)
#define pipe_is(h) 0
#define file_obj(h) h_get(h, H_FILE)
#define con_write_file(...) (abort(), 0)
#define pipe_write(...) (abort(), 0)
#define slot_is(h) 0
#define slot_write(...) (abort(), 0)
#define wdm_rw(...) (abort(), 0)
#define kio_refused(kh, op, n, part) (*(part) = KIO_CHUNK, 0u)      /* no program locks bytes here (APIPROBE's locks do) */
/* no scenario passes an OVERLAPPED (FSTEST does) */
#define at_offset(h, ov) ((ov) ? (abort(), 0) : 0)
#define at_end(ov, ok, count, out) ((void)(ok), abort(), 0)
/* the detour of a buffer in video memory (HALTEST's), which takes no other */
static BOOL write_from_device(HANDLE h, const u8 *buf, DWORD n, LPDWORD put, int profile, u32 wait);
static u8 xb[32768];
#define xb_off(p) 0
#define dos(r) (abort(), 0)

/* The branch and threshold in K32_WAITS come from k32.h. Only the
 * return address is simulated, independently of the host's pointer size. */
#define __builtin_return_address(depth) caller_pc
#include "writeyield.inc"
#undef __builtin_return_address

enum mode { DIRECT, SHARED, PROFILE, NO_COUNT, REUSE, CANCEL };
struct scenario {
    const char *name;
    enum mode mode;
    u32 length, drains;              /* bit i means EDX cleared by call i */
    u32 count, error;               /* last ECX and vendor error */
    u32 expected, total;            /* Win32 error and bytes accepted by all calls */
    u32 quick;                      /* bit i means call i took no time */
    u32 ran;                        /* bit i: the others ran while call i waited (EDX 1) */
};
static const struct scenario *test;
static struct hobj file;
static u8 data[2 * KIO_CHUNK + 1];
static u32 calls, passes, turns, accepted, published, final;

#define CHECK(cond) do { if (!(cond)) { \
    fprintf(stderr, "writeyield %s: %s (call %u, pass %u)\n", test->name, #cond, calls, passes); \
    exit(1); \
} } while (0)

static struct hobj *h_get(HANDLE h, int type)
{
    CHECK(!final && h == FILE_HANDLE && type == H_FILE);
    return &file;
}

static u32 kio_call(u32 fn, u32 *b, u32 *c, u32 *d, const void *src, void *dst)
{
    /* a pass before every call but the first, unless the last one was quick
     * or the others ran during it */
    if (calls && !((test->quick | test->ran) & (1u << (calls - 1))))
        turns++;
    CHECK(!final && turns == passes && calls < 3);
    /* only a program's own call may be given up for the disk */
    CHECK((fn & ~KIO_MAYWAIT) == W98RW_FS_WRITE && *b == KERNEL_HANDLE);
    CHECK(!(fn & KIO_MAYWAIT) == (!EXPECT_FINAL || test->mode == SHARED || test->mode == PROFILE));
    CHECK(src == data + accepted && !dst && *d == test->length);
    CHECK(test->mode == NO_COUNT || published == accepted);
    u32 left = test->length - accepted;
    CHECK(left && *c == (left > KIO_CHUNK ? KIO_CHUNK : left));
    if (test->drains & (1u << calls))
        *d = 0;
    else if (test->ran & (1u << calls))
        *d = 1;
    if (!(test->quick & (1u << calls)))
        clock_ms += KIO_TURN_MS;
    calls++;
    if (left <= KIO_CHUNK) {
        *c = test->count;
        /* An unchanged ECX on rejection does not confirm any bytes. */
        if (!test->error || *c < left)
            accepted += *c;
        return test->error;
    }
    accepted += *c;
    return 0;
}

/* the size before a write in several pieces */
static int kio_stat(u32 kh, u32 *size, u32 *datetime)
{
    CHECK(!final && !calls && kh == KERNEL_HANDLE && test->length > KIO_CHUNK);
    *size = OLD_SIZE;
    *datetime = 0;
    return 0;
}

/* the disk filled up in a later piece: all of the write is taken back */
static void write_undo(u32 kh, u32 done, u32 size)
{
    CHECK(!final && kh == KERNEL_HANDLE && size == OLD_SIZE);
    CHECK(done == accepted && accepted < test->length && !test->error);
    accepted = 0;
}

/* only a call refused before any byte was written comes here, whole */
static BOOL write_from_device(HANDLE h, const u8 *buf, DWORD n, LPDWORD put, int profile, u32 wait)
{
    (void)put, (void)profile, (void)wait;
    CHECK(!final && h == FILE_HANDLE && buf == data && n == test->length);
    CHECK(calls == 1 && !accepted && test->error == W98RW_E_BUFFER);
    return fail(ERROR_NOACCESS);
}

static void k32_pass(void)
{
    CHECK(!final && ++passes <= calls);
    CHECK(test->mode == NO_COUNT || published == accepted);
    if (accepted == test->length) {
        CHECK(EXPECT_FINAL && !test->expected && test->mode != SHARED && test->mode != PROFILE);
        CHECK(test->drains & (1u << (calls - 1)));
        CHECK(!self.io_file && !io_watches);
        final = 1;
        if (test->mode == REUSE)
            file.dos++;             /* the completed call must not look up the new file */
    } else {
        CHECK(accepted == calls * KIO_CHUNK && self.io_file == FILE_HANDLE && io_watches == 1);
        if (test->mode == CANCEL) {
            unwatch(&self);         /* the original handle closed between chunks */
            file.dos++;
        }
    }
}

static void run(const struct scenario *s)
{
    test = s;
    caller_pc = s->mode == SHARED ? SHARED_ARENA : SHARED_ARENA - 1;
    file = (struct hobj){ KERNEL_HANDLE, KIO };
    last_error = calls = passes = turns = accepted = final = 0;
    published = ~0u;
    BOOL ok;
    if (s->mode == PROFILE) {
        self.io_file = FILE_HANDLE;
        self.io_owned = 1;
        io_watches = 1;
        ok = write_file(FILE_HANDLE, data, s->length, &published, 1, 0);
        CHECK(self.io_file == FILE_HANDLE && self.io_owned && io_watches == 1);
        unwatch(&self);
        self.io_owned = 0;
    } else {
        ok = WriteFile(FILE_HANDLE, data, s->length, s->mode == NO_COUNT ? NULL : &published, NULL);
    }
    CHECK(!self.io_file && !io_watches);
    CHECK(!!ok == !s->expected && last_error == s->expected);
    u32 chunks = (s->length + KIO_CHUNK - 1) / KIO_CHUNK;
    CHECK(calls == (s->mode == CANCEL ? 1 : chunks));
    CHECK(accepted == s->total);
    CHECK(published == (s->mode == NO_COUNT ? ~0u : s->total));
    int eligible = EXPECT_FINAL && ok && chunks && s->mode != SHARED && s->mode != PROFILE &&
                   (s->drains & (1u << (chunks - 1)));
    CHECK(final == (u32)eligible);
    CHECK(passes == turns + (s->mode == CANCEL) + final);
    CHECK(s->quick || s->ran || passes == (chunks ? chunks - 1 : 0) + final);
}

int main(void)
{
    _Static_assert(KIO_CHUNK == 32768, "32 KiB vendor write");
    static const struct scenario cases[] = {
        { "zero", DIRECT, 0, 0, 0, 0, 0, 0, 0, 0 },
        { "one byte", DIRECT, 1, 1, 1, 0, 0, 1, 0, 0 },
        { "full", DIRECT, 32768, 1, 32768, 0, 0, 32768, 0, 0 },
        { "old kernel", DIRECT, 32768, 0, 32768, 0, 0, 32768, 0, 0 },
        { "shared caller", SHARED, 32768, 1, 32768, 0, 0, 32768, 0, 0 },
        { "no count", NO_COUNT, 32768, 1, 32768, 0, 0, 32768, 0, 0 },
        { "final reuse", REUSE, 32768, 1, 32768, 0, 0, 32768, 0, 0 },
        { "denied", DIRECT, 32768, 1, 0, 5, ERROR_ACCESS_DENIED, 0, 0, 0 },
        { "unchanged ECX", DIRECT, 32768, 1, 32768, W98RW_E_BUFFER, ERROR_NOACCESS, 0, 0, 0 },
        { "short", DIRECT, 32768, 1, 511, 0, ERROR_DISK_FULL, 511, 0, 0 },
        { "no space", DIRECT, 32768, 1, 0, 0, ERROR_DISK_FULL, 0, 0, 0 },
        { "second does not fit", DIRECT, 65536, 3, 0, 0, ERROR_DISK_FULL, 0, 0, 0 },
        { "prefix and error", DIRECT, 65536, 3, 511, 39, ERROR_DISK_FULL, 33279, 0, 0 },
        { "second rejected", DIRECT, 65536, 3, 32768, 5, ERROR_ACCESS_DENIED, 32768, 0, 0 },
        { "first drain only", DIRECT, 32769, 1, 1, 0, 0, 32769, 0, 0 },
        { "last drain only", DIRECT, 32769, 2, 1, 0, 0, 32769, 0, 0 },
        { "three drains", DIRECT, 65537, 7, 1, 0, 0, 65537, 0, 0 },
        { "three old calls", DIRECT, 65537, 0, 1, 0, 0, 65537, 0, 0 },
        { "shared multi", SHARED, 65536, 3, 32768, 0, 0, 65536, 0, 0 },
        { "profile multi", PROFILE, 65536, 3, 32768, 0, 0, 65536, 0, 0 },
        { "intermediate reuse", CANCEL, 65536, 3, 32768, 0, ERROR_INVALID_HANDLE, 32768, 0, 0 },
        { "three quick calls", DIRECT, 65537, 0, 1, 0, 0, 65537, 7, 0 },
        { "quick calls and a drain", DIRECT, 65537, 1, 1, 0, 0, 65537, 7, 0 },
        { "quick, last drains", DIRECT, 65537, 4, 1, 0, 0, 65537, 7, 0 },
        { "one slow call", DIRECT, 65537, 0, 1, 0, 0, 65537, 5, 0 },
        { "others ran", DIRECT, 65537, 0, 1, 0, 0, 65537, 0, 7 },
        { "others ran once", DIRECT, 65537, 0, 1, 0, 0, 65537, 0, 1 },
        { "others ran, then a drain", DIRECT, 65537, 4, 1, 0, 0, 65537, 0, 3 }
    };
    for (size_t i = 0; i < sizeof cases / sizeof *cases; ++i)
        run(&cases[i]);
    printf("writeyield: %u cases, final pass %s: PASS\n",
           (unsigned)(sizeof cases / sizeof *cases), EXPECT_FINAL ? "on" : "off");
    return 0;
}
