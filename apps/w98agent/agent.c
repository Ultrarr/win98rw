/* W98AGENT.EXE - the test agent on the kernel's serial port
 * (docs/W98LINK.md). Another computer (tools/w98link, scripts/w98link.py)
 * drives this machine over a null-modem cable: it starts programs and
 * gets their exit codes, reads and writes files, takes screenshots, types
 * keys, moves the mouse, reads the kernel log, restarts the machine and
 * keeps the kernel's watchdog fed.
 *
 * The link: frames with a CRC-32 (sync A5h 5Ah, type, sequence number,
 * 16-bit length, payload, CRC-32 of type to payload). The other computer
 * asks, the agent answers each request with one frame of the same
 * sequence number; a request that comes again (the answer was lost) gets
 * the same answer again without being carried out twice. Damaged bytes
 * are skipped until the next frame that checks, and so is a frame whose
 * rest does not come. The kernel log stops
 * going out raw while the agent runs (vendor 45Bh); the other computer
 * reads it with requests instead.
 *
 * A GUI program without a window: started with the desktop (the Run key,
 * W98AGENT.INF, on the system disk), or by hand. One instance. It ends at
 * once without a serial port or with W98RW_COMAGENT=OFF. /T: test mode (notes
 * on the debug console). No C runtime: KERNEL32, USER32, GDI32.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include "../app.h"
#include "../../common/lz4.h"
#include "../../common/vendor/serial.h"
#define PUT_PREFIX "WL"
#include "../../common/putfile.h"

typedef unsigned int u32;
typedef unsigned short u16;
typedef unsigned char u8;

#define PROTO 2                     /* 2: REPLACE */
#define MAXP 1100                   /* the largest payload */
#define CHUNK 1024                  /* file and screenshot data per frame */
#define MAXRUN 8

enum {
    T_HELLO = 1, T_RUN, T_WAIT, T_READ, T_WRITE, T_DEL, T_MKDIR, T_LIST, T_CRC, T_REPLACE,
    T_SHOT = 0x10, T_SHOTREAD, T_KEYS, T_MOUSE, T_LOG, T_REBOOT, T_QUIT, T_WATCHDOG,
    T_ERROR = 0xFF,
};

static int test_mode;

static void note(const char *fmt, ...)
{
    char b[256];
    va_list ap;
    va_start(ap, fmt);
    lstrcpyA(b, "W98AGENT: ");
    wvsprintfA(b + 10, fmt, ap);
    va_end(ap);
    lstrcatA(b, "\r\n");
    if (test_mode)
        debug_out(b);
}

/* ------------------------------------------------------- the kernel */

static struct { u32 off; unsigned short sel; } __attribute__((packed)) ventry;

static int vendor_init(void)
{
    u32 eax = 0x168A, edi = 0;
    unsigned short es = 0;
    __asm__ volatile("push %%es\n\tint $0x2f\n\tmovw %%es, %w1\n\tpop %%es"
                     : "+a"(eax), "=r"(es), "+D"(edi) : "S"("W98RW") : "memory", "cc");
    if ((eax & 0xFF) || !es)
        return 0;
    ventry.sel = es;
    ventry.off = edi;
    return 1;
}

struct vr { u32 a, b, c, d, s, di; };

static u32 vcall(struct vr *r)
{
    __asm__ volatile("lcall *%[ep]" : "+a"(r->a), "+b"(r->b), "+c"(r->c), "+d"(r->d), "+S"(r->s), "+D"(r->di)
                     : [ep] "m"(ventry) : "memory", "cc");
    return r->a;
}

static void log_raw(int on)
{
    struct vr r = { W98RW_COM_CONTROL, (u32)on, 0, 0, 0, 0 };
    vcall(&r);
}

/* ------------------------------------------------------------ frames */

static u32 crc_tab[256];

static void crc_init(void)
{
    for (u32 i = 0; i < 256; i++) {
        u32 c = i;
        for (int k = 0; k < 8; k++)
            c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        crc_tab[i] = c;
    }
}

static u32 crc32(u32 c, const u8 *p, u32 n)
{
    c = ~c;
    while (n--)
        c = crc_tab[(c ^ *p++) & 0xFF] ^ (c >> 8);
    return ~c;
}

static u32 rd32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
static void wr32(u8 *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24); }

static void send_all(const u8 *p, u32 n)
{
    while (n) {
        struct vr r = { W98RW_COM_WRITE, 0, n, 0, (u32)p, 0 };
        if (vcall(&r))
            return;                 /* the port is gone */
        p += r.c;
        n -= r.c;
        if (n)
            Sleep(5);
    }
}

/* the request being carried out, and the answer: the last one is kept,
 * for a request that comes again */
static u8 rq_type, rq_seq;
static u8 out[6 + MAXP + 4];
static u32 out_n;
static u8 *pay = out + 6;           /* the answer's payload is built here */

static void send_frame(u8 type, u32 len)
{
    out[0] = 0xA5;
    out[1] = 0x5A;
    out[2] = type;
    out[3] = rq_seq;
    out[4] = (u8)len;
    out[5] = (u8)(len >> 8);
    wr32(out + 6 + len, crc32(0, out + 2, 4 + len));
    out_n = 6 + len + 4;
    send_all(out, out_n);
}

/* the request is done; its answer has len bytes in pay */
static void reply(u32 len) { send_frame(rq_type | 0x80, len); }

static void fail(u32 err)
{
    wr32(pay, err ? err : ERROR_GEN_FAILURE);
    send_frame(T_ERROR, 4);
}

/* the same with the name an old file was left under, if any */
static void fail_left(u32 err, const char *stranded)
{
    lstrcpyA((char *)pay + 4, stranded);
    wr32(pay, err ? err : ERROR_GEN_FAILURE);
    send_frame(T_ERROR, stranded[0] ? 4 + (u32)lstrlenA(stranded) + 1 : 4);
}

/* a string at the payload's offset at, within n bytes: NULL if it does
 * not end there */
static const char *str_at(const u8 *p, u32 n, u32 at)
{
    for (u32 i = at; i < n; i++)
        if (!p[i])
            return (const char *)p + at;
    return NULL;
}

/* ---------------------------------------------------------- programs */

static HANDLE runs[MAXRUN];

static void do_run(const u8 *p, u32 n)
{
    const char *cmd = str_at(p, n, 4);
    static char line[MAXP];
    int slot = 0;
    while (slot < MAXRUN && runs[slot])
        slot++;
    if (!cmd || slot == MAXRUN)
        return fail(cmd ? ERROR_TOO_MANY_OPEN_FILES : ERROR_INVALID_PARAMETER);
    lstrcpyA(line, cmd);
    PROCESS_INFORMATION pi;
    if (!spawn(NULL, line, NULL, &pi))
        return fail(GetLastError());
    runs[slot] = pi.hProcess;
    note("run %d: %s", slot, cmd);
    wr32(pay, (u32)slot);
    reply(4);
}

static void do_wait(const u8 *p, u32 n)
{
    u32 id = n >= 4 ? rd32(p) : MAXRUN;
    if (id >= MAXRUN || !runs[id])
        return fail(ERROR_INVALID_HANDLE);
    DWORD code = STILL_ACTIVE;
    int done = WaitForSingleObject(runs[id], 0) == WAIT_OBJECT_0;
    if (done) {
        GetExitCodeProcess(runs[id], &code);
        CloseHandle(runs[id]);
        runs[id] = NULL;
        note("run %u ended: %u", id, code);
    }
    wr32(pay, (u32)done);
    wr32(pay + 4, code);
    reply(8);
}

/* ------------------------------------------------------------- files */

static HANDLE open_read(const char *path)
{
    return CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
}

static void do_read(const u8 *p, u32 n)
{
    const char *path = str_at(p, n, 8);
    if (!path)
        return fail(ERROR_INVALID_PARAMETER);
    u32 off = rd32(p), len = rd32(p + 4);
    if (len > CHUNK)
        len = CHUNK;
    HANDLE f = open_read(path);
    if (f == INVALID_HANDLE_VALUE)
        return fail(GetLastError());
    DWORD size = GetFileSize(f, NULL), got = 0;
    if (off < size) {
        SetFilePointer(f, (LONG)off, NULL, FILE_BEGIN);
        if (!ReadFile(f, pay + 4, len, &got, NULL)) {
            DWORD e = GetLastError();
            CloseHandle(f);
            return fail(e);
        }
    }
    CloseHandle(f);
    wr32(pay, size);
    reply(4 + got);
}

/* offset, flags (1: a new file, 2: the data is an LZ4 block of the size
 * in the next 4 bytes), the path's length (u16), the path, the data */
static void do_write(const u8 *p, u32 n)
{
    if (n < 10)
        return fail(ERROR_INVALID_PARAMETER);
    u32 off = rd32(p), flags = rd32(p + 4), pl = (u32)p[8] | (u32)p[9] << 8;
    if (10 + pl > n || !pl || p[10 + pl - 1])
        return fail(ERROR_INVALID_PARAMETER);
    const char *path = (const char *)p + 10;
    const u8 *data = p + 10 + pl;
    u32 dn = n - 10 - pl;
    static u8 raw[CHUNK * 4];
    if (flags & 2) {
        if (dn < 4)
            return fail(ERROR_INVALID_PARAMETER);
        u32 rn = rd32(data);
        if (rn > sizeof raw || lz4_unpack(data + 4, dn - 4, raw, rn))
            return fail(ERROR_INVALID_DATA);
        data = raw;
        dn = rn;
    }
    HANDLE f = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, flags & 1 ? CREATE_ALWAYS : OPEN_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return fail(GetLastError());
    DWORD w = 0;
    SetFilePointer(f, (LONG)off, NULL, FILE_BEGIN);
    BOOL ok = !dn || WriteFile(f, data, dn, &w, NULL);
    DWORD e = GetLastError();
    CloseHandle(f);
    if (!ok)
        return fail(e);
    wr32(pay, w);
    reply(4);
}

static void do_path(const u8 *p, u32 n)
{
    const char *path = str_at(p, n, 0);
    if (!path)
        return fail(ERROR_INVALID_PARAMETER);
    BOOL ok = rq_type == T_DEL ? DeleteFileA(path) : CreateDirectoryA(path, NULL);
    if (!ok)
        return fail(GetLastError());
    reply(0);
}

/* The end of a transfer: the file at the first path, whole and checked by
 * the other computer, takes the place of the second in the same folder.
 * The old one goes only when the new one is on the disk. */
static void do_replace(const u8 *p, u32 n)
{
    static struct replaced put;
    char stranded[MAX_PATH];
    int restored;
    const char *from = str_at(p, n, 0), *to = from ? str_at(p, n, (u32)lstrlenA(from) + 1) : NULL;
    if (!to || !*to || lstrlenA(from) >= MAX_PATH || lstrlenA(to) >= MAX_PATH)
        return fail(ERROR_INVALID_PARAMETER);
    DWORD attr = GetFileAttributesA(to);
    if (attr != INVALID_FILE_ATTRIBUTES) {
        if (attr & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_READONLY))
            return fail(ERROR_ACCESS_DENIED);
        HANDLE f = CreateFileA(to, GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
        if (f == INVALID_HANDLE_VALUE)
            return fail(GetLastError());        /* a program uses it */
        CloseHandle(f);
    }
    if (!put_file(&put, from, to, 0, stranded) || !settle(&put, to, stranded, &restored))
        return fail_left(GetLastError(), stranded);
    reply(0);
}

/* entries from index on: u32 attributes, u32 size, the name; the answer
 * starts with the next index (FFFFFFFFh: no more) */
static void do_list(const u8 *p, u32 n)
{
    const char *pat = str_at(p, n, 4);
    if (!pat)
        return fail(ERROR_INVALID_PARAMETER);
    u32 from = rd32(p), i = 0, o = 4, next = 0xFFFFFFFFu;
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        if (e != ERROR_FILE_NOT_FOUND && e != ERROR_NO_MORE_FILES)
            return fail(e);
    } else {
        do {
            if (i++ < from)
                continue;
            u32 l = (u32)lstrlenA(fd.cFileName) + 1;
            if (o + 8 + l > MAXP) {
                next = i - 1;
                break;
            }
            wr32(pay + o, fd.dwFileAttributes);
            wr32(pay + o + 4, fd.nFileSizeLow);
            memcpy(pay + o + 8, fd.cFileName, l);
            o += 8 + l;
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    wr32(pay, next);
    reply(o);
}

static u8 fbuf[32768];

static void do_crc(const u8 *p, u32 n)
{
    const char *path = str_at(p, n, 0);
    if (!path)
        return fail(ERROR_INVALID_PARAMETER);
    HANDLE f = open_read(path);
    if (f == INVALID_HANDLE_VALUE)
        return fail(GetLastError());
    u32 c = 0, size = 0;
    DWORD got;
    do {
        if (!ReadFile(f, fbuf, sizeof fbuf, &got, NULL)) {
            DWORD e = GetLastError();
            CloseHandle(f);
            return fail(e);         /* not the CRC of the part before it */
        }
        c = crc32(c, fbuf, got);
        size += got;
    } while (got);
    CloseHandle(f);
    wr32(pay, size);
    wr32(pay + 4, c);
    reply(8);
}

/* ------------------------------------------------------- screenshots */

/* the screen as a bottom-up DIB of 16 (RGB 555) or 24 bits, in blocks of
 * at most 64 KiB: u32 raw size, u32 packed size (equal: stored), bytes */
static u8 *shot;
static u32 shot_n, shot_cap;
static u32 lzwork[LZ4_WORK / 4];

static void do_shot(const u8 *p, u32 n)
{
    u32 bpp = n >= 4 && rd32(p) == 24 ? 24 : 16;
    int w = GetSystemMetrics(SM_CXSCREEN), h = GetSystemMetrics(SM_CYSCREEN);
    if (w <= 0 || h <= 0)
        return fail(ERROR_NOT_READY);
    HDC sdc = GetDC(NULL);
    BITMAPINFO bi;
    memset(&bi, 0, sizeof bi);
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = (WORD)bpp;
    bi.bmiHeader.biCompression = BI_RGB;
    void *bits = NULL;
    HBITMAP bm = CreateDIBSection(sdc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    HDC mdc = CreateCompatibleDC(sdc);
    if (!bm || !mdc || !bits) {
        if (bm) DeleteObject(bm);
        if (mdc) DeleteDC(mdc);
        ReleaseDC(NULL, sdc);
        return fail(ERROR_NOT_ENOUGH_MEMORY);
    }
    HGDIOBJ old = SelectObject(mdc, bm);
    BitBlt(mdc, 0, 0, w, h, sdc, 0, 0, SRCCOPY);
    GdiFlush();
    u32 stride = ((u32)w * bpp / 8 + 3) & ~3u, total = stride * (u32)h;
    u32 need = total + (total / 65536 + 1) * (8 + 300);
    if (need > shot_cap) {
        if (shot)
            VirtualFree(shot, 0, MEM_RELEASE);
        shot = VirtualAlloc(NULL, need, MEM_COMMIT, PAGE_READWRITE);
        shot_cap = shot ? need : 0;
    }
    shot_n = 0;
    if (shot)
        for (u32 at = 0; at < total;) {
            u32 raw = total - at > 65536 ? 65536 : total - at;
            u8 *hd = shot + shot_n;
            u32 packed = lz4_pack((const u8 *)bits + at, raw, hd + 8, raw, lzwork);
            if (!packed || packed >= raw) {
                memcpy(hd + 8, (const u8 *)bits + at, raw);
                packed = raw;
            }
            wr32(hd, raw);
            wr32(hd + 4, packed);
            shot_n += 8 + packed;
            at += raw;
        }
    SelectObject(mdc, old);
    DeleteDC(mdc);
    DeleteObject(bm);
    ReleaseDC(NULL, sdc);
    if (!shot)
        return fail(ERROR_NOT_ENOUGH_MEMORY);
    note("screenshot %dx%d, %u bits: %u bytes, %u packed", w, h, bpp, total, shot_n);
    wr32(pay, (u32)w);
    wr32(pay + 4, (u32)h);
    wr32(pay + 8, bpp);
    wr32(pay + 12, shot_n);
    reply(16);
}

static void do_shotread(const u8 *p, u32 n)
{
    if (n < 8)
        return fail(ERROR_INVALID_PARAMETER);
    u32 off = rd32(p), len = rd32(p + 4);
    if (len > CHUNK)
        len = CHUNK;
    if (off > shot_n)
        off = shot_n;
    if (len > shot_n - off)
        len = shot_n - off;
    memcpy(pay, shot + off, len);
    reply(len);
}

/* ------------------------------------------------------ keys, mouse */

static u32 wd_s;
static void watchdog(u32 s);

static void do_keys(const u8 *p, u32 n)
{
    for (u32 at = 0; at < n;) {
        u32 k = n - at > 32 ? 32 : n - at;
        /* a key's make and break codes stay together: the kernel's queue
         * drains a byte per timer tick */
        for (u32 t = 0;; t++) {
            struct vr r = { W98RW_COM_KEYS, 0, k, 0, (u32)(p + at), 0 };
            u32 e = vcall(&r);
            if (!e)
                break;
            if (e != 8 || t > 200)
                return fail(e == 8 ? ERROR_BUSY : e);
            Sleep(20);
            if (wd_s)
                watchdog(wd_s);
        }
        at += k;
    }
    reply(0);
}

static void do_mouse(const u8 *p, u32 n)
{
    if (n < 16)
        return fail(ERROR_INVALID_PARAMETER);
    struct vr r = { W98RW_COM_MOUSE, rd32(p), rd32(p + 4), rd32(p + 8), rd32(p + 12), 0 };
    vcall(&r);
    reply(0);
}

/* the kernel log from a position: the next position, then the text */
static void do_log(const u8 *p, u32 n)
{
    struct vr r = { W98RW_COM_CONTROL, 4, CHUNK, n >= 4 ? rd32(p) : 0, (u32)(pay + 4), 0 };
    if (vcall(&r))
        return fail(ERROR_NOT_SUPPORTED);
    wr32(pay, r.d);
    reply(4 + r.c);
}

/* the answer must be out of the port before the machine restarts */
static void drain(void)
{
    for (int i = 0; i < 100; i++) {
        struct vr r = { W98RW_COM_STATUS, 0, 0, 0, 0, 0 };
        if (vcall(&r) || r.di >= 8192)
            break;
        Sleep(20);
    }
    Sleep(50);                      /* the FIFO's last bytes */
}

static void do_reboot(const u8 *p, u32 n)
{
    u32 hard = n >= 4 && (rd32(p) & 1);
    reply(0);
    drain();
    note("restart%s", hard ? " (hard)" : "");
    log_raw(1);
    if (!hard)
        ExitWindowsEx(EWX_REBOOT | EWX_FORCE, 0);
    struct vr r = { W98RW_KLOG_FLUSH, 0, 0, 0, 0, 0 };
    vcall(&r);                      /* the log file and the disk cache out */
    __asm__ volatile("outb %b0, $0x64" :: "a"((u8)0xFE));
    ExitProcess(0);
}

/* the kernel's watchdog (vendor 45Bh EBX=5): armed, the agent calls it
 * at least once a second; when the agent or the machine stops, the
 * kernel restarts it */
static u32 wd_last;

static void watchdog(u32 s)
{
    struct vr r = { W98RW_COM_CONTROL, 5, s, 0, 0, 0 };
    vcall(&r);
    wd_s = s;
    wd_last = GetTickCount();
}

static void do_watchdog(const u8 *p, u32 n)
{
    u32 s = n >= 4 ? rd32(p) : 0;
    if (s > 3600 || (s && s < 2))
        return fail(ERROR_INVALID_PARAMETER);
    watchdog(s);
    note("watchdog %u s", s);
    reply(0);
}

/* ------------------------------------------------------ the request */

static void hello(void)
{
    SYSTEM_INFO si;
    MEMORYSTATUS ms;
    GetSystemInfo(&si);
    ms.dwLength = sizeof ms;
    GlobalMemoryStatus(&ms);
    wr32(pay, PROTO);
    wr32(pay + 4, MAXP);
    wr32(pay + 8, CHUNK);
    char *t = (char *)pay + 12;
    wsprintfA(t, "win98rw agent, built " __DATE__ ", CPU family %u, %u KiB of %u KiB free, screen %dx%d",
              si.wProcessorLevel, (u32)(ms.dwAvailPhys / 1024), (u32)(ms.dwTotalPhys / 1024),
              GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
    reply(12 + (u32)lstrlenA(t) + 1);
}

static int handle(u8 type, u8 seq, const u8 *p, u32 n)
{
    if (seq == rq_seq && type == rq_type && out_n) {
        send_all(out, out_n);       /* the answer was lost: the same again */
        return 0;
    }
    rq_seq = seq;
    rq_type = type;
    switch (type) {
    case T_HELLO: hello(); break;
    case T_RUN: do_run(p, n); break;
    case T_WAIT: do_wait(p, n); break;
    case T_READ: do_read(p, n); break;
    case T_WRITE: do_write(p, n); break;
    case T_DEL: case T_MKDIR: do_path(p, n); break;
    case T_LIST: do_list(p, n); break;
    case T_CRC: do_crc(p, n); break;
    case T_REPLACE: do_replace(p, n); break;
    case T_SHOT: do_shot(p, n); break;
    case T_SHOTREAD: do_shotread(p, n); break;
    case T_KEYS: do_keys(p, n); break;
    case T_MOUSE: do_mouse(p, n); break;
    case T_LOG: do_log(p, n); break;
    case T_REBOOT: do_reboot(p, n); break;
    case T_WATCHDOG: do_watchdog(p, n); break;
    case T_QUIT:
        if (wd_s)
            watchdog(0);
        reply(0);
        drain();
        return 1;
    default: fail(ERROR_INVALID_FUNCTION); break;
    }
    return 0;
}

#define HALF_MS 300                 /* a frame's bytes do not come further apart */

static u8 rx[2 * (6 + MAXP + 4)];
static u32 rx_n;

void __stdcall start(void)
{
    const char *cl = GetCommandLineA();
    for (const char *p = cl; *p; p++)
        if (p[0] == '/' && (p[1] | 0x20) == 't')
            test_mode = 1;
    char v[8];
    if (GetEnvironmentVariableA("W98RW_COMAGENT", v, sizeof v) && (v[0] | 0x20) == 'o' && (v[1] | 0x20) == 'f')
        ExitProcess(0);
    CreateMutexA(NULL, TRUE, "W98AGENT");
    if (GetLastError() == ERROR_ALREADY_EXISTS)
        ExitProcess(2);
    if (!vendor_init())
        ExitProcess(3);
    struct vr st = { W98RW_COM_STATUS, 0, 0, 0, 0, 0 };
    if (vcall(&st) || !st.b) {
        note("no serial port");
        ExitProcess(1);
    }
    crc_init();
    log_raw(0);
    if (GetEnvironmentVariableA("W98RW_COMWATCHDOG", v, sizeof v)) {
        u32 s = 0;
        for (const char *q = v; *q >= '0' && *q <= '9' && s < 10000; q++)
            s = s * 10 + (u32)(*q - '0');
        if (s >= 2 && s <= 3600)
            watchdog(s);
    }
    note("on the serial port at %x, %u baud", st.b, st.s);
    u32 crc_bad = 0, idle = 0, got_at = 0;
    for (;;) {
        struct vr r = { W98RW_COM_READ, 0, sizeof rx - rx_n, 0, (u32)(rx + rx_n), 0 };
        if (vcall(&r)) {
            note("the serial port is gone");
            ExitProcess(1);
        }
        rx_n += r.c;
        int quit = 0;
        u32 at = 0;
        if (r.c)
            got_at = GetTickCount();
        else if (rx_n && GetTickCount() - got_at > HALF_MS)
            at = 1;                 /* its rest was lost: the next frame may be behind it */
        while (!quit && rx_n - at >= 6) {
            if (rx[at] != 0xA5 || rx[at + 1] != 0x5A) {
                at++;               /* not a frame: skipped */
                continue;
            }
            u32 len = (u32)rx[at + 4] | (u32)rx[at + 5] << 8;
            if (len > MAXP) {
                at++;
                continue;
            }
            if (rx_n - at < 6 + len + 4)
                break;              /* the rest has not come yet */
            if (crc32(0, rx + at + 2, 4 + len) != rd32(rx + at + 6 + len)) {
                if (!(crc_bad++ & 63))
                    note("a damaged frame (%u so far)", crc_bad);
                at++;
                continue;
            }
            quit = handle(rx[at + 2], rx[at + 3], rx + at + 6, len);
            at += 6 + len + 4;
        }
        if (at) {
            memcpy(rx, rx + at, rx_n - at);
            rx_n -= at;
        }
        if (quit)
            break;
        if (wd_s && GetTickCount() - wd_last >= 1000)
            watchdog(wd_s);
        if (r.c)
            idle = 0;
        else
            Sleep(++idle > 100 ? 20 : 1);   /* longer naps when nobody talks */
    }
    log_raw(1);
    note("quit");
    ExitProcess(0);
}
