/* INT 21h of 16-bit code: the DOS calls that Win16 DLLs make themselves
 * (their C runtime's file functions, with 16:16 pointers) done with the
 * process's Win32 KERNEL32, as Windows' KRNL386 serves them before DOS.
 * The kernel sends INT 21h from 16-bit code segments of this address
 * space here (vendor call 31Eh); the stub in the thunk segment enters
 * w16_dispatch, which calls w16_int21 with the caller's registers.
 * Specification: docs/cleanroom/win16-thunks.md.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "api16.h"
#include "w16.h"
#include "dos16.h"

/* DOS file handles 0-4 are the standard devices; 5 and up are the Win32
 * files below (a 16-bit C runtime keeps its handles under 20) */
#define FH0 5
#define NFH 15
static HANDLE fh[NFH];
static DWORD dev_time[FH0 + NFH];   /* date << 16 | time a device was told (AH=57h), 0: it says now */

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

#define SET_AL(f, v) SET((f)->eax, ((f)->eax & 0xFF00) | (u8)(v))
#define DSDX(f) ((char *)w16_lin(SEGPTR((f)->ds, (f)->edx)))
#define DSSI(f) ((char *)w16_lin(SEGPTR((f)->ds, (f)->esi)))
/* the name at DS:DX into b; 0: none, or too long */
#define NAME(b) dos16_name(SEGPTR(f->ds, f->edx), b)

/* the error of the last Win32 call as DOS has it (the codes agree up to
 * 58h; others: access denied) */
int dos16_fail(struct w16frame *f, u32 e)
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

/* a free handle for w; 0 none */
static u16 slot_for(HANDLE w)
{
    for (int i = 0; i < NFH; i++)
        if (!fh[i]) {
            fh[i] = w;
            dev_time[FH0 + i] = 0;
            return (u16)(FH0 + i);
        }
    CloseHandle(w);
    return 0;
}

u16 w16_file_new(HANDLE w)
{
    if (w == INVALID_HANDLE_VALUE || !w)
        return 0xFFFF;
    u16 h = slot_for(w);
    if (!h)
        w16_log("dos16: no free DOS file handle");
    return h ? h : 0xFFFF;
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
    u16 h = slot_for(w);
    if (!h)
        return dos16_fail(f, 4);
    SET(f->eax, h);
    return 0;
}

u8 dos16_drive(void)
{
    char p[MAX_PATH];
    GetCurrentDirectoryA(sizeof p, p);
    return (u8)((p[0] | 0x20) - 'a');
}

/* INT 21h takes and gives names in the DOS code page, Win32 in the ANSI
 * one: s, shorter than MAX_PATH, to d in the code page cp (d may be s) */
void dos16_code(UINT cp, const char *s, char *d)
{
    WCHAR w[MAX_PATH];
    u32 n = strlen(s), i = 0;
    while (i < n && (u8)s[i] < 0x80)
        i++;
    if (d != s)
        memmove(d, s, n + 1);
    if (i == n)
        return;                     /* the same in both */
    int k = MultiByteToWideChar(cp == CP_ACP ? CP_OEMCP : CP_ACP, 0, s, (int)n, w, MAX_PATH);
    d[WideCharToMultiByte(cp, 0, w, k, d, (int)n, "_", NULL)] = 0;
}

void dos16_upper(char *s, u32 n)
{
    char b[MAX_PATH];
    if (n && n <= sizeof b && LCMapStringA(LOCALE_SYSTEM_DEFAULT, LCMAP_UPPERCASE, s, (int)n, b, sizeof b))
        memcpy(s, b, n);
}

int dos16_name(segptr p, char *n)
{
    const char *s = w16_lin(p);
    if (!s || strlen(s) >= MAX_PATH) {
        SetLastError(ERROR_PATH_NOT_FOUND);
        return 0;
    }
    dos16_code(CP_ACP, s, n);
    return 1;
}

/* a directory on another drive becomes that drive's current one, and the
 * program stays on its drive */
int dos16_chdir(segptr name)
{
    char n[MAX_PATH], d[3] = { (char)('A' + dos16_drive()), ':', 0 };
    if (!dos16_name(name, n) || !SetCurrentDirectoryA(n))
        return 0;
    if (n[0] && n[1] == ':' && ((n[0] ^ d[0]) & ~0x20))
        SetCurrentDirectoryA(d);
    return 1;
}

int dos16_curdir(u8 drive, char *p)
{
    char d[4] = { (char)('@' + drive), ':', '.', 0 };
    if (!drive)
        return GetCurrentDirectoryA(MAX_PATH, p) != 0;
    if (drive > 26 || !(GetLogicalDrives() & 1u << (drive - 1)))
        return 0;
    DWORD n = GetFullPathNameA(d, MAX_PATH, p, NULL);
    return n && n < MAX_PATH;
}

/* mode: DOS's access and sharing; how: CREATE_ALWAYS, CREATE_NEW,
 * OPEN_EXISTING... */
int dos16_open(struct w16frame *f, const char *name, u16 mode, u32 how, u32 attr)
{
    static const DWORD shares[] = { FILE_SHARE_READ | FILE_SHARE_WRITE, 0, FILE_SHARE_READ, FILE_SHARE_WRITE,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE };
    u32 a = mode & 7, sh = mode >> 4 & 7;
    if (a > 4 || sh > 4)
        return 12;
    DWORD acc = a == 1 ? GENERIC_WRITE : a == 2 ? GENERIC_READ | GENERIC_WRITE : GENERIC_READ;
    if (how == TRUNCATE_EXISTING || how == CREATE_ALWAYS)
        acc = GENERIC_READ | GENERIC_WRITE;
    HANDLE w = CreateFileA(name, acc, shares[sh], NULL, how, attr ? attr : FILE_ATTRIBUTE_NORMAL, NULL);
    if (w16_trace)
        w16_log("dos16: open %s (%x): %s", name, how, w == INVALID_HANDLE_VALUE ? "failed" : "ok");
    if (w == INVALID_HANDLE_VALUE) {
        u32 e = GetLastError();
        return e ? (int)e : 5;
    }
    u16 h = slot_for(w);
    if (!h)
        return 4;
    SET(f->eax, h);
    return 0;
}

static int open_file(struct w16frame *f, segptr name, u8 mode, u32 how)
{
    char n[MAX_PATH];
    if (!dos16_name(name, n))
        return dos16_fail(f, 3);
    int e = dos16_open(f, n, mode, how, 0);
    return e ? dos16_fail(f, (u32)e) : 0;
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
    char up[14];
    strncpy_(up, n, sizeof up);
    dos16_upper(up, strlen(up));
    dos16_code(CP_OEMCP, up, up);
    memcpy(d->name, up, sizeof d->name);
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
    return dos16_fail(f, 18);
}

void dos16_regs(struct dos16_rm *r, const struct w16frame *f)
{
    memset(r, 0, sizeof *r);
    r->eax = f->eax; r->ebx = f->ebx; r->ecx = f->ecx; r->edx = f->edx; r->esi = f->esi; r->edi = f->edi;
}

int dos16_real(struct dos16_rm *r)
{
    u32 cf;
    __asm__ volatile("int $0x31\n setc %b0\n movzbl %b0, %0"
                     : "=a"(cf) : "a"(0x0300), "b"(0x21), "c"(0), "D"(r) : "memory", "cc", "edx", "esi");
    if (cf)
        r->eax = 1;
    return cf || (r->flags & 1);
}

/* register-only calls we do not know: to DOS as they are */
static int pass(struct w16frame *f)
{
    struct dos16_rm r;
    dos16_regs(&r, f);
    int cf = dos16_real(&r);
    f->eax = r.eax; f->ebx = r.ebx; f->ecx = r.ecx; f->edx = r.edx; f->esi = r.esi; f->edi = r.edi;
    return cf;
}

static int dpmi_vec(u32 ax, u32 *cx, u32 *dx, u8 v)
{
    u32 cf, b = v;
    __asm__ volatile("int $0x31\n setc %b0\n movzbl %b0, %0"
                     : "=a"(cf), "+c"(*cx), "+d"(*dx) : "a"(ax), "b"(b) : "memory", "cc");
    return (int)cf;
}

/* AH=57h: the times of an open file (docs/cleanroom/lfn.md) */
static int times(struct w16frame *f)
{
    u32 al = AL(f), h = BX(f);
    if (al > 7 || al == 2 || al == 3)
        return dos16_fail(f, 1);
    HANDLE w = file(h);
    DWORD dt = (DWORD)DX(f) << 16 | CX(f), ms = (u16)f->esi, e;
    int is_dev = h < FH0 || (w && GetFileType(w) != FILE_TYPE_DISK);
    if (al >= 6 && (!w || is_dev))  /* these two look only for a handle's number */
        return dos16_fail(f, h < 0x200 ? 1 : 6);
    if (is_dev) {
        DWORD *dev = &dev_time[h < 3 ? 0 : h];  /* 0 to 2 are one device */
        if (al == 1) {
            *dev = dt;
            SET(f->eax, 0);
        }
        if (al & 1)
            return 0;
        if (!(dt = *dev)) {
            SYSTEMTIME st;
            GetLocalTime(&st);
            dt = (DWORD)((st.wYear - 1980) << 9 | st.wMonth << 5 | st.wDay) << 16 |
                 st.wHour << 11 | st.wMinute << 5 | st.wSecond / 2;
        }
        if (al == 4)
            dt &= 0xFFFF0000u;
    } else {
        if (!w)
            return dos16_fail(f, 6);
        e = CALL("KERNEL32.DLL", DWORD, W98RW_DosFileTime, (HANDLE, DWORD, DWORD *, DWORD *), w, al, &dt, &ms);
        if (e)
            return dos16_fail(f, e);
        if (al & 1)
            return 0;
    }
    SET(f->ecx, dt);
    SET(f->edx, dt >> 16);
    if (al == 6)
        SET(f->esi, ms);
    return 0;
}

/* the caller's registers in f; CF out */
int w16_int21(struct w16frame *f)
{
    u8 ah = AH(f);
    char n1[MAX_PATH], n2[MAX_PATH];
    if (w16_trace)
        w16_log("INT 21h ax=%x bx=%x cx=%x dx=%x ds=%x", AX(f), BX(f), CX(f), DX(f), f->ds);
    switch (ah) {
    case 0x0E: {                    /* select drive DL */
        char d[3] = { (char)('A' + (u8)f->edx), ':', 0 };
        SetCurrentDirectoryA(d);
        SET_AL(f, 26);
        return 0;
    }
    case 0x19:                      /* current drive */
        SET_AL(f, dos16_drive());
        return 0;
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
            SET_AL(f, t.wDayOfWeek);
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
        return NAME(n1) && CreateDirectoryA(n1, NULL) ? 0 : dos16_fail(f, 0);
    case 0x3A:
        return NAME(n1) && RemoveDirectoryA(n1) ? 0 : dos16_fail(f, 0);
    case 0x3B:
        return dos16_chdir(SEGPTR(f->ds, f->edx)) ? 0 : dos16_fail(f, 3);
    case 0x3C:
        return open_file(f, SEGPTR(f->ds, f->edx), 2, CREATE_ALWAYS);
    case 0x5B:
        return open_file(f, SEGPTR(f->ds, f->edx), 2, CREATE_NEW);
    case 0x3D:
        return open_file(f, SEGPTR(f->ds, f->edx), AL(f), OPEN_EXISTING);
    case 0x6C: {                    /* extended open: BX mode, DX action */
        segptr n = SEGPTR(f->ds, f->esi);
        u16 act = DX(f);
        u32 how;
        u16 did;
        if (dos16_name(n, n1) && w16_exists(n1)) {
            if ((act & 15) == 0) return dos16_fail(f, 80);
            how = (act & 15) == 2 ? TRUNCATE_EXISTING : OPEN_EXISTING;
            did = (act & 15) == 2 ? 3 : 1;
        } else {
            if (!(act >> 4 & 15)) return dos16_fail(f, 2);
            how = CREATE_NEW;
            did = 2;
        }
        if (open_file(f, n, how == OPEN_EXISTING ? (u8)BX(f) : 2, how))
            return 1;
        SET(f->ecx, did);
        return 0;
    }
    case 0x3E:
        return BX(f) < FH0 || w16_file_close(BX(f)) ? 0 : dos16_fail(f, 6);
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
            return dos16_fail(f, 6);
        if (!n && ah == 0x40) {     /* write 0 bytes: the file ends here */
            if (!SetEndOfFile(w))
                return dos16_fail(f, 0);
        } else if (!p || !(ah == 0x3F ? ReadFile(w, p, n, &done, NULL) : WriteFile(w, p, n, &done, NULL)))
            return dos16_fail(f, 0);
        SET(f->eax, done);
        return 0;
    }
    case 0x41:
        return NAME(n1) && DeleteFileA(n1) ? 0 : dos16_fail(f, 0);
    case 0x42: {
        HANDLE w = file(BX(f));
        if (!w)
            return BX(f) < FH0 ? (SET(f->eax, 0), SET(f->edx, 0), 0) : dos16_fail(f, 6);
        if (AL(f) > 2)
            return dos16_fail(f, 1);
        LONG off = (LONG)((u32)CX(f) << 16 | DX(f));
        DWORD r = SetFilePointer(w, off, NULL, AL(f));
        if (r == 0xFFFFFFFFu)
            return dos16_fail(f, 0);
        SET(f->eax, r);
        SET(f->edx, r >> 16);
        return 0;
    }
    case 0x43: {                    /* attributes: AL 0 get, 1 set */
        if (!NAME(n1))
            return dos16_fail(f, 3);
        if (AL(f) == 0) {
            DWORD a = GetFileAttributesA(n1);
            if (a == INVALID_FILE_ATTRIBUTES)
                return dos16_fail(f, 0);
            SET(f->ecx, a & 0x3F);
            SET(f->eax, a & 0x3F);
            return 0;
        }
        if (AL(f) == 1)
            return SetFileAttributesA(n1, CX(f) ? CX(f) : FILE_ATTRIBUTE_NORMAL) ? 0 : dos16_fail(f, 0);
        return dos16_fail(f, 1);
    }
    case 0x44: {                    /* IOCTL */
        u16 h = BX(f);
        switch (AL(f)) {
        case 0x00: {
            u16 info;
            if (h < FH0)
                info = h == 0 ? 0x80D1 : h == 1 || h == 2 ? 0x80D2 : 0x80C0;
            else if (file(h))
                info = dos16_drive();
            else
                return dos16_fail(f, 6);
            SET(f->edx, info);
            SET(f->eax, info);
            return 0;
        }
        case 0x01:
            return 0;
        case 0x06: case 0x07:
            SET_AL(f, 0xFF);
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
            return dos16_fail(f, 6);
        return new_handle(f, d);
    }
    case 0x47: {                    /* current directory of drive DL into DS:SI */
        char *o = DSSI(f);
        if (!o || !dos16_curdir((u8)f->edx, n1))
            return dos16_fail(f, 15);
        /* in 8.3 names, 64 bytes at most */
        DWORD l = GetShortPathNameA(n1, n2, sizeof n2);
        if (!l || l >= sizeof n2)
            strncpy_(n2, n1, sizeof n2);
        dos16_code(CP_OEMCP, n2, n2);
        strncpy_(o, n2 + 3, 64);
        return 0;
    }
    case 0x48:                      /* DOS memory: none for Win16 code */
        SET(f->ebx, 0);
        return dos16_fail(f, 8);
    case 0x49: case 0x4A:
        return dos16_fail(f, 9);
    case 0x4C:                      /* a task (task16.c) ends its process; a DLL may not */
        if (w16_task_running()) {
            if (w16_trace)
                w16_log("dos16: the task ends with code %x", AL(f));
            ExitProcess(AL(f));
        }
        w16_log("dos16: a 16-bit DLL asked to end the program (code %x); refused", AL(f));
        return dos16_fail(f, 5);
    case 0x4E: {
        struct dta *d = (struct dta *)w16_lin(dta);
        WIN32_FIND_DATAA fd;
        if (!d || !NAME(n1))
            return dos16_fail(f, 3);
        if (d->magic == DTA_MAGIC && d->find)
            FindClose(d->find);
        memset(d, 0, 21);
        d->attr_mask = (u8)CX(f);
        HANDLE fi = FindFirstFileA(n1, &fd);
        if (fi == INVALID_HANDLE_VALUE)
            return dos16_fail(f, 18);
        d->magic = DTA_MAGIC;
        d->find = fi;
        if (found(d, &fd))
            return 0;
        return find_next(f, d);
    }
    case 0x4F: {
        struct dta *d = (struct dta *)w16_lin(dta);
        if (!d || d->magic != DTA_MAGIC || !d->find)
            return dos16_fail(f, 18);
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
        return NAME(n1) && dos16_name(SEGPTR(f->es, f->edi), n2) && MoveFileA(n1, n2) ? 0 : dos16_fail(f, 0);
    case 0x57:
        return times(f);
    case 0x59:
        SET(f->eax, last_err);
        SET(f->ebx, 0x0101);
        SET(f->ecx, 0);
        return 0;
    case 0x68: case 0x6A: {         /* commit: also through a handle that only reads */
        HANDLE w = file(BX(f));
        if (!w && BX(f) >= FH0)
            return dos16_fail(f, 6);
        if (w && !FlushFileBuffers(w) && GetLastError() != ERROR_ACCESS_DENIED && GetFileType(w) == FILE_TYPE_DISK)
            return dos16_fail(f, 0);
        return 0;
    }
    case 0x67:                      /* handle count: ours is fixed */
        return 0;
    case 0x71:
        return w16_lfn21(f);
    }
    /* calls without pointers go to DOS; the others are not served */
    if (ah <= 0x0C || ah == 0x33 || ah == 0x37 || ah == 0x54 || ah == 0x58 || ah == 0x66)
        return pass(f);
    w16_log("dos16: INT 21h ax=%x not served", AX(f));
    return dos16_fail(f, 1);
}
