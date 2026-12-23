/* INT 21h of 16-bit code: the DOS calls that Win16 DLLs make themselves
 * (their C runtime's file functions, with 16:16 pointers) done with the
 * process's Win32 KERNEL32, as Windows' KRNL386 serves them before DOS.
 * The kernel sends INT 21h from 16-bit code segments of this address
 * space here (vendor call 31Eh); the stub in the thunk segment enters
 * w16_dispatch, which calls w16_int21 with the caller's registers.
 * Specification: docs/cleanroom/win16-thunks.md.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "w16.h"

/* DOS file handles 0-4 are the standard devices; 5 and up are the Win32
 * files below (a 16-bit C runtime keeps its handles under 20) */
#define FH0 5
#define NFH 15
static HANDLE fh[NFH];

static segptr dta;              /* the caller's DTA (1Ah), 0 none yet */
static u16 last_err;            /* for 59h */
static u16 psp_sel;             /* a PSP for 62h / 51h */

/* a DTA's reserved bytes hold our search (our choice) */
struct dta {
    u32 magic;
    HANDLE find;
    u8 attr_mask;
    u8 res[12];
    u8 attr;            /* 21 */
    u16 time, date;     /* 22, 24 */
    u32 size;           /* 26 */
    char name[13];      /* 30 */
} __attribute__((packed));
#define DTA_MAGIC 0x36317744u   /* "Dw16" */

#define AX(f) ((u16)(f)->eax)
#define AH(f) ((u8)((f)->eax >> 8))
#define AL(f) ((u8)(f)->eax)
#define BX(f) ((u16)(f)->ebx)
#define CX(f) ((u16)(f)->ecx)
#define DX(f) ((u16)(f)->edx)
#define SET(r, v) ((r) = ((r) & 0xFFFF0000u) | (u16)(v))
#define DSDX(f) ((char *)w16_lin(SEGPTR((f)->ds, (f)->edx)))
#define DSSI(f) ((char *)w16_lin(SEGPTR((f)->ds, (f)->esi)))
#define ESDI(f) ((char *)w16_lin(SEGPTR((f)->es, (f)->edi)))

/* the error of the last Win32 call as DOS has it (the codes agree up to
 * 58h; others: access denied) */
static int fail(struct w16frame *f, u32 e)
{
    if (!e)
        e = GetLastError();
    if (!e || e > 0x58)
        e = 5;
    last_err = (u16)e;
    SET(f->eax, e);
    return 1;
}

static HANDLE file(u16 h)
{
    if (h >= FH0 && h < FH0 + NFH)
        return fh[h - FH0];
    return 0;
}

/* The same handles for KERNEL's _lopen, OpenFile, _lread... and LZ:
 * a 16-bit C runtime mixes them with its own INT 21h calls and checks a
 * handle against its table of 20 (InstallShield's filelength) */
HANDLE w16_file(u16 h)
{
    HANDLE w = file(h);
    return w ? w : INVALID_HANDLE_VALUE;
}

u16 w16_file_new(HANDLE w)
{
    if (w == INVALID_HANDLE_VALUE || !w)
        return 0xFFFF;
    for (int i = 0; i < NFH; i++)
        if (!fh[i]) {
            fh[i] = w;
            return (u16)(FH0 + i);
        }
    w16_log("dos16: no free DOS file handle");
    CloseHandle(w);
    return 0xFFFF;
}

int w16_file_close(u16 h)
{
    HANDLE w = file(h);
    if (!w)
        return 0;
    CloseHandle(w);
    fh[h - FH0] = 0;
    return 1;
}

static int new_handle(struct w16frame *f, HANDLE w)
{
    for (int i = 0; i < NFH; i++)
        if (!fh[i]) {
            fh[i] = w;
            SET(f->eax, FH0 + i);
            return 0;
        }
    CloseHandle(w);
    return fail(f, 4);
}

/* how: CREATE_ALWAYS, CREATE_NEW, OPEN_EXISTING... */
static int open_file(struct w16frame *f, const char *name, u8 mode, u32 how)
{
    if (!name)
        return fail(f, 3);
    u32 acc = (mode & 7) == 0 ? GENERIC_READ : (mode & 7) == 1 ? GENERIC_WRITE : GENERIC_READ | GENERIC_WRITE;
    if (how != OPEN_EXISTING)
        acc = GENERIC_READ | GENERIC_WRITE;
    HANDLE w = CreateFileA(name, acc, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, how, FILE_ATTRIBUTE_NORMAL, NULL);
    if (w16_trace)
        w16_log("dos16: open %s (%x): %s", name, how, w == INVALID_HANDLE_VALUE ? "failed" : "ok");
    if (w == INVALID_HANDLE_VALUE)
        return fail(f, 0);
    return new_handle(f, w);
}

/* a found file into the DTA; 0 if the attributes do not match */
static int found(struct dta *d, const WIN32_FIND_DATAA *fd)
{
    u8 a = (u8)fd->dwFileAttributes & 0x3F;
    if ((a & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_DIRECTORY)) & ~d->attr_mask)
        return 0;
    const char *n = fd->cAlternateFileName[0] ? fd->cAlternateFileName : fd->cFileName;
    if (strlen(n) > 12)
        return 0;
    FILETIME lt;
    WORD dt = 0, tm = 0;
    FileTimeToLocalFileTime(&fd->ftLastWriteTime, &lt);
    FileTimeToDosDateTime(&lt, &dt, &tm);
    d->attr = a;
    d->time = tm;
    d->date = dt;
    d->size = fd->nFileSizeLow;
    memset(d->name, 0, sizeof d->name);
    for (int i = 0; n[i]; i++)
        d->name[i] = (char)(n[i] >= 'a' && n[i] <= 'z' ? n[i] - 32 : n[i]);
    return 1;
}

static int find_next(struct w16frame *f, struct dta *d)
{
    WIN32_FIND_DATAA fd;
    while (FindNextFileA(d->find, &fd))
        if (found(d, &fd))
            return 0;
    FindClose(d->find);
    d->find = 0;
    d->magic = 0;
    return fail(f, 18);
}

/* register-only calls we do not know: to DOS as they are */
static int pass(struct w16frame *f)
{
    struct { u32 edi, esi, ebp, res, ebx, edx, ecx, eax; u16 flags, es, ds, fs, gs, ip, cs, sp, ss; } r;
    memset(&r, 0, sizeof r);
    r.eax = f->eax; r.ebx = f->ebx; r.ecx = f->ecx; r.edx = f->edx; r.esi = f->esi; r.edi = f->edi;
    u32 cf;
    __asm__ volatile("int $0x31\n setc %b0\n movzbl %b0, %0"
                     : "=a"(cf) : "a"(0x0300), "b"(0x21), "c"(0), "D"(&r) : "memory", "cc", "edx", "esi");
    if (cf)
        return fail(f, 1);
    f->eax = r.eax; f->ebx = r.ebx; f->ecx = r.ecx; f->edx = r.edx; f->esi = r.esi; f->edi = r.edi;
    return r.flags & 1;
}

static int dpmi_vec(u32 ax, u32 *cx, u32 *dx, u8 v)
{
    u32 cf, b = v;
    __asm__ volatile("int $0x31\n setc %b0\n movzbl %b0, %0"
                     : "=a"(cf), "+c"(*cx), "+d"(*dx) : "a"(ax), "b"(b) : "memory", "cc");
    return (int)cf;
}

/* the caller's registers in f; CF out */
int w16_int21(struct w16frame *f)
{
    u8 ah = AH(f);
    if (w16_trace)
        w16_log("INT 21h ax=%x bx=%x cx=%x dx=%x ds=%x", AX(f), BX(f), CX(f), DX(f), f->ds);
    switch (ah) {
    case 0x0E: {                    /* select drive DL */
        char d[3] = { (char)('A' + (u8)f->edx), ':', 0 };
        SetCurrentDirectoryA(d);
        SET(f->eax, (AX(f) & 0xFF00) | 26);
        return 0;
    }
    case 0x19: {                    /* current drive */
        char p[MAX_PATH];
        GetCurrentDirectoryA(sizeof p, p);
        u8 d = (u8)((p[0] | 0x20) - 'a');
        SET(f->eax, (AX(f) & 0xFF00) | d);
        return 0;
    }
    case 0x1A:
        dta = SEGPTR(f->ds, f->edx);
        return 0;
    case 0x2F:
        f->es = SELOF(dta);
        SET(f->ebx, OFFOF(dta));
        return 0;
    case 0x25: {                    /* protected-mode vectors, as DPMI 0205h */
        u32 cx = f->ds, dx = DX(f);
        dpmi_vec(0x0205, &cx, &dx, AL(f));
        return 0;
    }
    case 0x35: {
        u32 cx = 0, dx = 0;
        dpmi_vec(0x0204, &cx, &dx, AL(f));
        f->es = (u16)cx;
        SET(f->ebx, dx);
        return 0;
    }
    case 0x2A: case 0x2C: {
        SYSTEMTIME t;
        GetLocalTime(&t);
        if (ah == 0x2A) {
            SET(f->eax, (AX(f) & 0xFF00) | t.wDayOfWeek);
            SET(f->ecx, t.wYear);
            SET(f->edx, t.wMonth << 8 | t.wDay);
        } else {
            SET(f->ecx, t.wHour << 8 | t.wMinute);
            SET(f->edx, t.wSecond << 8 | t.wMilliseconds / 10);
        }
        return 0;
    }
    case 0x30:                      /* 7.10, as Windows 98 */
        SET(f->eax, 0x0A07);
        SET(f->ebx, 0xFF00);
        SET(f->ecx, 0);
        return 0;
    case 0x36: {
        char root[4] = { (char)('A' + (u8)f->edx - 1), ':', '\\', 0 };
        DWORD spc, bps, fr, tot;
        if (!(u8)f->edx || !GetDiskFreeSpaceA((u8)f->edx ? root : NULL, &spc, &bps, &fr, &tot)) {
            SET(f->eax, 0xFFFF);
            return 0;
        }
        SET(f->eax, spc);
        SET(f->ebx, fr > 0xFFFF ? 0xFFFF : fr);
        SET(f->ecx, bps);
        SET(f->edx, tot > 0xFFFF ? 0xFFFF : tot);
        return 0;
    }
    case 0x39:
        return CreateDirectoryA(DSDX(f), NULL) ? 0 : fail(f, 0);
    case 0x3A:
        return RemoveDirectoryA(DSDX(f)) ? 0 : fail(f, 0);
    case 0x3B:
        return SetCurrentDirectoryA(DSDX(f)) ? 0 : fail(f, 3);
    case 0x3C:
        return open_file(f, DSDX(f), 2, CREATE_ALWAYS);
    case 0x5B:
        return open_file(f, DSDX(f), 2, CREATE_NEW);
    case 0x3D:
        return open_file(f, DSDX(f), AL(f), OPEN_EXISTING);
    case 0x6C: {                    /* extended open: BX mode, DX action */
        const char *n = DSSI(f);
        u16 act = DX(f);
        DWORD at = n ? GetFileAttributesA(n) : INVALID_FILE_ATTRIBUTES;
        int exists = at != INVALID_FILE_ATTRIBUTES;
        u32 how;
        u16 did;
        if (exists) {
            if ((act & 15) == 0) return fail(f, 80);
            how = (act & 15) == 2 ? TRUNCATE_EXISTING : OPEN_EXISTING;
            did = (act & 15) == 2 ? 3 : 1;
        } else {
            if (!(act >> 4 & 15)) return fail(f, 2);
            how = CREATE_NEW;
            did = 2;
        }
        if (open_file(f, n, how == OPEN_EXISTING ? (u8)BX(f) : 2, how))
            return 1;
        SET(f->ecx, did);
        return 0;
    }
    case 0x3E: {
        HANDLE w = file(BX(f));
        if (BX(f) < FH0)
            return 0;
        if (!w)
            return fail(f, 6);
        CloseHandle(w);
        fh[BX(f) - FH0] = 0;
        return 0;
    }
    case 0x3F: case 0x40: {
        u16 h = BX(f), n = CX(f);
        char *p = DSDX(f);
        DWORD done = 0;
        if (h < FH0) {              /* standard devices: nothing in, out to the log */
            if (ah == 0x40 && n && p) {
                char t[128];        /* strncpy_ always ends it */
                strncpy_(t, p, n < sizeof t ? n + 1u : sizeof t);
                w16_log("dos16: %s", t);
            }
            SET(f->eax, ah == 0x40 ? n : 0);
            return 0;
        }
        HANDLE w = file(h);
        if (!w)
            return fail(f, 6);
        if (!n && ah == 0x40) {     /* write 0 bytes: the file ends here */
            if (!SetEndOfFile(w))
                return fail(f, 0);
        } else if (!p || !(ah == 0x3F ? ReadFile(w, p, n, &done, NULL) : WriteFile(w, p, n, &done, NULL)))
            return fail(f, 0);
        SET(f->eax, done);
        return 0;
    }
    case 0x41:
        return DeleteFileA(DSDX(f)) ? 0 : fail(f, 0);
    case 0x42: {
        HANDLE w = file(BX(f));
        if (!w)
            return BX(f) < FH0 ? (SET(f->eax, 0), SET(f->edx, 0), 0) : fail(f, 6);
        if (AL(f) > 2)
            return fail(f, 1);
        LONG off = (LONG)((u32)CX(f) << 16 | DX(f));
        DWORD r = SetFilePointer(w, off, NULL, AL(f));
        if (r == 0xFFFFFFFFu)
            return fail(f, 0);
        SET(f->eax, r);
        SET(f->edx, r >> 16);
        return 0;
    }
    case 0x43: {                    /* attributes: AL 0 get, 1 set */
        if (AL(f) == 0) {
            DWORD a = GetFileAttributesA(DSDX(f));
            if (a == INVALID_FILE_ATTRIBUTES)
                return fail(f, 0);
            SET(f->ecx, a & 0x3F);
            SET(f->eax, a & 0x3F);
            return 0;
        }
        if (AL(f) == 1)
            return SetFileAttributesA(DSDX(f), CX(f) ? CX(f) : FILE_ATTRIBUTE_NORMAL) ? 0 : fail(f, 0);
        return fail(f, 1);
    }
    case 0x44: {                    /* IOCTL */
        u16 h = BX(f);
        switch (AL(f)) {
        case 0x00: {
            u16 info;
            if (h < FH0)
                info = h == 0 ? 0x80D1 : h == 1 || h == 2 ? 0x80D2 : 0x80C0;
            else if (file(h)) {
                char p[MAX_PATH];
                GetCurrentDirectoryA(sizeof p, p);
                info = (u16)((p[0] | 0x20) - 'a');
            } else
                return fail(f, 6);
            SET(f->edx, info);
            SET(f->eax, info);
            return 0;
        }
        case 0x01:
            return 0;
        case 0x06: case 0x07:
            SET(f->eax, (AX(f) & 0xFF00) | 0xFF);
            return 0;
        case 0x08:                  /* removable: fixed */
            SET(f->eax, 1);
            return 0;
        case 0x09:
            SET(f->edx, 0);
            return 0;
        }
        return pass(f);
    }
    case 0x45: {                    /* DUP */
        HANDLE w = file(BX(f)), d;
        if (BX(f) < FH0) {
            SET(f->eax, BX(f));
            return 0;
        }
        if (!w || !DuplicateHandle(GetCurrentProcess(), w, GetCurrentProcess(), &d, 0, FALSE, DUPLICATE_SAME_ACCESS))
            return fail(f, 6);
        return new_handle(f, d);
    }
    case 0x47: {                    /* current directory of drive DL into DS:SI */
        char p[MAX_PATH], *o = DSSI(f);
        GetCurrentDirectoryA(sizeof p, p);
        if (!o)
            return fail(f, 15);
        const char *s = p[1] == ':' ? p + 2 : p;
        if (*s == '\\')
            s++;
        size_t n = strlen(s);
        if (n > 63)
            n = 63;
        memcpy(o, s, n);
        o[n] = 0;
        return 0;
    }
    case 0x48:                      /* DOS memory: none for Win16 code */
        SET(f->ebx, 0);
        return fail(f, 8);
    case 0x49: case 0x4A:
        return fail(f, 9);
    case 0x4C:                      /* a task (task16.c) ends its process; a DLL may not */
        if (w16_task_running()) {
            if (w16_trace)
                w16_log("dos16: the task ends with code %x", AL(f));
            ExitProcess(AL(f));
        }
        w16_log("dos16: a 16-bit DLL asked to end the program (code %x); refused", AL(f));
        return fail(f, 5);
    case 0x4E: {
        struct dta *d = (struct dta *)w16_lin(dta);
        WIN32_FIND_DATAA fd;
        if (!d || !DSDX(f))
            return fail(f, 3);
        if (d->magic == DTA_MAGIC && d->find)
            FindClose(d->find);
        memset(d, 0, 21);
        d->attr_mask = (u8)CX(f);
        HANDLE fi = FindFirstFileA(DSDX(f), &fd);
        if (fi == INVALID_HANDLE_VALUE)
            return fail(f, 18);
        d->magic = DTA_MAGIC;
        d->find = fi;
        if (found(d, &fd))
            return 0;
        return find_next(f, d);
    }
    case 0x4F: {
        struct dta *d = (struct dta *)w16_lin(dta);
        if (!d || d->magic != DTA_MAGIC || !d->find)
            return fail(f, 18);
        return find_next(f, d);
    }
    case 0x51: case 0x62:
        if (!psp_sel) {
            u8 *p = mem_alloc(256);
            if (p) {
                p[0] = 0xCD; p[1] = 0x20;
                p[2] = 0xFF; p[3] = 0x9F;
                psp_sel = w16_sel_new((u32)p, 255, 0);
            }
        }
        SET(f->ebx, psp_sel);
        return 0;
    case 0x56:
        return MoveFileA(DSDX(f), ESDI(f)) ? 0 : fail(f, 0);
    case 0x57: {                    /* file date and time: AL 0 get, 1 set */
        HANDLE w = file(BX(f));
        FILETIME ft, lt;
        WORD dt, tm;
        if (!w)
            return fail(f, 6);
        if (AL(f) == 0) {
            if (!GetFileTime(w, NULL, NULL, &ft))
                return fail(f, 0);
            FileTimeToLocalFileTime(&ft, &lt);
            FileTimeToDosDateTime(&lt, &dt, &tm);
            SET(f->ecx, tm);
            SET(f->edx, dt);
            return 0;
        }
        if (AL(f) == 1) {
            DosDateTimeToFileTime(DX(f), CX(f), &lt);
            LocalFileTimeToFileTime(&lt, &ft);
            return SetFileTime(w, NULL, NULL, &ft) ? 0 : fail(f, 0);
        }
        return fail(f, 1);
    }
    case 0x59:
        SET(f->eax, last_err);
        SET(f->ebx, 0x0101);
        SET(f->ecx, 0);
        return 0;
    case 0x67:                      /* handle count: ours is fixed */
        return 0;
    case 0x71:                      /* long names: not from 16-bit code (our choice) */
        SET(f->eax, 0x7100);
        return 1;
    }
    /* calls without pointers go to DOS; the others are not served */
    if (ah <= 0x0C || ah == 0x33 || ah == 0x37 || ah == 0x54 || ah == 0x58 || ah == 0x66)
        return pass(f);
    w16_log("dos16: INT 21h ax=%x not served", AX(f));
    return fail(f, 1);
}
