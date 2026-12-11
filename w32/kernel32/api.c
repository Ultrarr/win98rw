/* KERNEL32.DLL for win98rw: the Win32 API.
 *
 * Processes are in proc.c, threads in thread.c. Files are DOS handles
 * behind Win32 handles, the console is console.c; memory comes from the
 * DPMI host (INT 31h/0504h), heaps are first-fit lists inside it.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "k32.h"
#include <tlhelp32.h>

void pe_init_self(void);

/* what each process has for itself */
#define std_h (cur->std_h)
#define proc_heap (cur->heap)
#define env_block (cur->env)
int k32_trace_on(void);

/* -------------------------------------------------------------- handles */

/* handles grow on demand (dyntab.h) up to MAX_HANDLES: a handle is its
 * index times 4 and stays a 16-bit value, as Windows 98's are */
#define MAX_HANDLES 16384
#define KIO 1                       /* an H_FILE's code: the kernel's handle, not DOS's */
#define WDM 2                       /* an H_FILE's code: a WDM device (vendor API 430h), dos = its handle / 4 */
#define VXD 3                       /* an H_FILE's code: a VxD (vendor API 440h), dos = the kernel's handle */
#define SNAP 0x100                  /* an H_FILE's code from here on: a Toolhelp snapshot (code - SNAP), dos 0 */
#define MAX_REGIONS 16384          /* VirtualAlloc reservations, of all processes */

/* One table for all processes (they share W32RUN's PSP, so DOS file
 * handles are common too); owner: the process that made it, which closes
 * it when it ends. dos: DOS file handle (H_CON: the console object;
 * H_PROC: 1 + the index of a Win32 child in procs[], 0 for a finished DOS
 * child); code: a DOS child's exit code */
struct hobj { u8 type, owner; u16 dos; u32 code; };   /* H_FILE: code KIO, a kernel handle; H_FIND: code its struct find */
static struct dyntab h_tab = DYNTAB_INIT(struct hobj, MAX_HANDLES);
#define handles ((struct hobj *)h_tab.base)
#define h_cap (h_tab.cap)
static u32 h_low = 4;               /* no handle below this one is free */
static u32 h_top = 4;               /* none from here on was ever used: scans stop here */

HANDLE h_new(u8 type, u16 dos_h)
{
    u32 i = h_low;
    while (i < h_cap && handles[i].type != H_FREE)
        i++;
    if (i >= h_cap && !tab_grow(&h_tab, i + 1))
        return INVALID_HANDLE_VALUE;
    h_low = i + 1;
    if (h_low > h_top)
        h_top = h_low;
    handles[i].type = type;
    handles[i].owner = (u8)(cur - procs);
    handles[i].dos = dos_h;
    handles[i].code = 0;
    return (HANDLE)(i * 4);
}

static void h_free(struct hobj *o)
{
    o->type = H_FREE;
    if ((u32)(o - handles) < h_low)
        h_low = (u32)(o - handles);
}

struct region { u32 base, size, handle; struct proc *owner; };
static struct dyntab rg_tab = DYNTAB_INIT(struct region, MAX_REGIONS);
static u32 rg_top;                  /* no region from here on was ever used */
#define regions ((struct region *)rg_tab.base)

/* p ends: its handles are closed, its memory goes with its address space */
void api_proc_end(struct proc *p)
{
    if (cwd_owner == p)
        cwd_owner = NULL;           /* DOS stays in a directory nobody claims */
    for (u32 i = 0; i < rg_top; i++)
        if (regions[i].owner == p)
            regions[i].size = 0, regions[i].owner = NULL;
    for (u32 i = 4; i < h_top; i++)
        if (handles[i].type != H_FREE && handles[i].owner == (u8)(p - procs)) {
            if (handles[i].type == H_FIND)
                FindClose((HANDLE)(i * 4));
            else
                CloseHandle((HANDLE)(i * 4));
        }
}

/* the reference of handle h of type type (0 when it is none), or -1 */
int h_ref(HANDLE h, u8 type)
{
    u32 i = (u32)h / 4;
    if ((u32)h & 3 || i >= h_cap || handles[i].type != type)
        return -1;
    return handles[i].dos;
}

/* DuplicateHandle: the same object, for process owner */
HANDLE h_dup(HANDLE h, struct proc *owner)
{
    u32 i = (u32)h / 4;
    if ((u32)h & 3 || i >= h_cap || handles[i].type == H_FREE || handles[i].type == H_FIND)
        return NULL;
    HANDLE n = h_new(handles[i].type, handles[i].dos);
    if (n == INVALID_HANDLE_VALUE)
        return NULL;
    struct hobj *o = &handles[(u32)n / 4];
    o->code = handles[i].code;
    o->owner = (u8)(owner - procs);
    if (o->type == H_FILE && (o->code == WDM || o->code == VXD)) {     /* a device's file: one handle only */
        h_free(o);
        return NULL;
    }
    if (o->type == H_FILE && o->code == KIO) {     /* one more reference to the kernel's */
        u32 b = o->dos;
        if (k32_vcall(0x42F, &b, NULL, NULL, NULL, NULL)) {
            h_free(o);
            return NULL;
        }
    } else if (o->type == H_FILE && o->dos > 2) {     /* a DOS handle of its own (INT 21h/45h) */
        struct rm r = { 0 };
        r.eax = 0x4500; r.ebx = o->dos;
        if (!dos(&r))
            o->dos = (u16)r.eax;
    }
    if (o->type == H_PROC && o->dos)
        procs[o->dos - 1].refs++;
    if (o->type >= H_THREAD)
        obj_addref(o->type, o->dos);
    return n;
}

static struct hobj *h_get(HANDLE h, u8 type)
{
    u32 i = (u32)h / 4;
    if ((u32)h & 3 || i >= h_cap || handles[i].type != type) {
        SETERR(ERROR_INVALID_HANDLE);
        return NULL;
    }
    return &handles[i];
}

int con_obj(HANDLE h)
{
    u32 i = (u32)h / 4;
    if ((u32)h & 3 || i >= h_cap || handles[i].type != H_CON)
        return -1;
    return handles[i].dos;
}

HANDLE con_handle(int obj)
{
    return h_new(H_CON, (u16)obj);
}

EXPORT HANDLE WINAPI GetStdHandle(DWORD n)
{
    if (n >= (DWORD)-12 && n <= (DWORD)-10)
        return std_h[(DWORD)-10 - n];
    SETERR(ERROR_INVALID_PARAMETER);
    return INVALID_HANDLE_VALUE;
}

EXPORT BOOL WINAPI SetStdHandle(DWORD n, HANDLE h)
{
    if (n >= (DWORD)-12 && n <= (DWORD)-10) {
        std_h[(DWORD)-10 - n] = h;
        return TRUE;
    }
    return FALSE;
}

static DWORD dos_err(u32 ax)
{
    switch (ax & 0xFFFF) {
    case 2: return ERROR_FILE_NOT_FOUND;
    case 3: return ERROR_PATH_NOT_FOUND;
    case 4: return ERROR_TOO_MANY_OPEN_FILES;
    case 5: return ERROR_ACCESS_DENIED;
    case 6: return ERROR_INVALID_HANDLE;
    case 8: return ERROR_NOT_ENOUGH_MEMORY;
    case 0x12: return ERROR_NO_MORE_FILES;
    case 0x50: return ERROR_FILE_EXISTS;
    default: return ax & 0xFFFF;
    }
}

static int put_str(const char *s, u32 at)
{
    static char sh[260];
    if (lfn_short(s, sh, sizeof sh))
        s = sh;
    u32 n = strlen(s);
    if (n >= 260)
        return 0;
    memcpy(xb + at, s, n + 1);
    nls_name_to_dos((char *)xb + at);
    return 1;
}

/* ------------------------------------------------- the kernel's own disks */

/* Drives whose FAT the kernel serves itself (vendor API 420h-42Fh,
 * docs/cleanroom/disk.md): their files are opened, read, written and
 * listed there directly, with no trip through DOS and no copy through the
 * transfer buffer. A file handle of the kernel is an H_FILE whose code is
 * KIO and whose dos is the kernel's handle. Anything else (another drive,
 * a device name, a relative path on a drive that is not the current one,
 * a drive a DOS program has locked) goes to DOS as before. */
#define KFS_DOS 0x100               /* the kernel: a DOS device, ask DOS */
#define KIO_CHUNK 0x8000            /* bytes per kernel call: interrupts wait while it runs */
/* Between the chunks of a large ReadFile or WriteFile the other threads
 * that can run get the CPU (k32_pass): the kernel waits for the disk
 * inside a call and the system DLLs are not preempted, so without this
 * every program and the mouse stopped until the whole transfer was done;
 * now they stop for one chunk at most. The handle is looked up again
 * afterwards: another thread may have closed it meanwhile. The module
 * loader's reads (kio_read) do not let others in: loading is not made to
 * be entered twice. */

u32 kio_drives(int fresh)
{
    static u32 mask, known;
    if (!known || fresh) {
        u32 b = 0;
        mask = k32_have_vendor() && !k32_vcall(0x420, &b, NULL, NULL, NULL, NULL) ? b : 0;
        known = 1;
    }
    return mask;
}

static u32 kcall(u32 fn, u32 *ebx, u32 *ecx, u32 *edx, const void *esi, void *edi)
{
    u32 si = (u32)esi, di = (u32)edi, access = ebx ? *ebx : 0;   /* the call returns the handle in ebx */
    u32 e = k32_vcall(fn, ebx, ecx, edx, &si, &di);
    if (e == 0x0F)
        kio_drives(1);              /* locked by a DOS program, or gone: DOS from now on */
    if (fn == 0x428 || fn == 0x429 || (fn == 0x421 && (access & 3)))
        lfn_changed();              /* the directories may have changed */
    return e;
}

/* name as a full path on a kernel drive, in the DOS code page (out: 128
 * bytes); 0 if DOS is to have it */
static int kio_path_as(const char *name, char *out, int ansi)
{
    u32 mask = kio_drives(0);
    if (!mask || !name)
        return 0;
    char t[MAX_PATH];
    u32 n = strlen(name);
    if (!n || n >= sizeof t)
        return 0;
    memcpy(t, name, n + 1);
    if (ansi) {
        static char sh[MAX_PATH];
        u32 m;
        if (lfn_short(t, sh, sizeof sh) && (m = strlen(sh)) < sizeof t)
            memcpy(t, sh, m + 1);
        nls_name_to_dos(t);
    }
    const char *p = t;
    int slash0 = p[0] == '\\' || p[0] == '/';
    if (slash0 && (p[1] == '\\' || p[1] == '/'))
        return 0;                   /* \\server\share, \\.\device */
    if (!cur->cwd[0]) {
        cwd_sync();
        if (!cur->cwd[0])
            cwd_read(cur);
    }
    const char *cwd = cur->cwd;
    char d = (char)(cwd[0] & ~0x20);
    if (p[0] && p[1] == ':') {
        char x = (char)(p[0] & ~0x20);
        p += 2;
        if (p[0] != '\\' && p[0] != '/' && x != d)
            return 0;               /* that drive's own current directory: DOS knows it */
        d = x;
    }
    if (d < 'A' || d > 'Z' || !(mask & (1u << (d - 'A'))))
        return 0;
    u32 o = 0;
    if (p[0] == '\\' || p[0] == '/') {
        out[o++] = d;
        out[o++] = ':';
    } else {
        u32 l = strlen(cwd);
        if (l < 3 || l > 100)
            return 0;
        memcpy(out, cwd, l);
        o = l;
        if (out[o - 1] != '\\')
            out[o++] = '\\';
    }
    u32 l = strlen(p);
    if (o + l >= 128)
        return 0;
    memcpy(out + o, p, l + 1);
    return 1;
}

static int kio_path(const char *name, char *out) { return kio_path_as(name, out, 1); }

/* The module loader's reads (pe.c), by a DOS name: a kernel handle, 0 if
 * DOS is to open it */
u32 kio_open_ro(const char *dos_name)
{
    char full[128];
    if (!kio_path_as(dos_name, full, 0))
        return 0;
    u32 b = 0x20, c = 1, d = 0;     /* read, deny write; open only */
    return kcall(0x421, &b, &c, &d, full, NULL) ? 0 : b;
}

u32 kio_read(u32 kh, void *dst, u32 n)
{
    u32 done = 0;
    while (done < n) {
        u32 b = kh, c = n - done > KIO_CHUNK ? KIO_CHUNK : n - done, want = c;
        if (kcall(0x423, &b, &c, NULL, (u8 *)dst + done, NULL))
            break;
        done += c;
        if (c < want)
            break;
    }
    return done;
}

int kio_seek(u32 kh, u32 pos)
{
    u32 c = pos, d = 0;
    return kcall(0x425, &kh, &c, &d, NULL, NULL) ? -1 : 0;
}

/* size and DOS date << 16 | time */
int kio_stat(u32 kh, u32 *size, u32 *datetime)
{
    u32 ki[6] = { 0 };
    if (kcall(0x426, &kh, NULL, NULL, ki, NULL))
        return -1;
    *datetime = ki[2];
    *size = ki[1];
    return 0;
}

/* a kernel handle behind h, or 0 */
static u32 kio_of(HANDLE h)
{
    u32 i = (u32)h / 4;
    if ((u32)h & 3 || i >= h_cap || handles[i].type != H_FILE || handles[i].code != KIO)
        return 0;
    return handles[i].dos;
}

u32 k32_kio_handle(HANDLE h) { return kio_of(h); }   /* compat.c: file mappings */

/* a path call (428h with op), or -1 when DOS is to answer */
static int kio_pathop(LPCSTR name, u32 op, u32 *ecx, u32 *edx, u32 *edi)
{
    char full[128];
    static struct k32_lname ln;
    static char nw[MAX_PATH];
    u32 di = 0;
    if (op == 3 && lfn_new(name, nw, sizeof nw, &ln)) {
        name = nw;                  /* a directory with a long name */
        di = (u32)&ln;
    }
    if (!kio_path(name, full))
        return -1;
    u32 b = op, c = ecx ? *ecx : 0, d = 0;
    u32 si = (u32)full;
    u32 e = k32_vcall(0x428, &b, &c, &d, &si, &di);
    if (e == 0x0F) {
        kio_drives(1);
        return -1;
    }
    if (e == KFS_DOS)
        return -1;
    if (op >= 1 && op <= 4 && !e) {
        ini_changed();
        lfn_changed();              /* the directory listing and change notifications */
    }
    if (ecx) *ecx = c;
    if (edx) *edx = d;
    if (edi) *edi = di;
    return (int)e;
}

void kio_close(u32 kh)
{
    k32_vcall(0x422, &kh, NULL, NULL, NULL, NULL);
}

/* ------------------------------------------- WDM devices (430h-434h) */

/* Devices of WDM drivers (docs/WDM.md): \\.\NAME and \\?\ interface
 * names go to the kernel's WDM layer. The driver reads and writes the
 * program's buffers while the call is in progress, so their pages are
 * made present first. */
static void touch(const void *p, u32 n)
{
    const volatile u8 *b = p;
    if (!n)
        return;
    for (u32 a = 0; a < n; a += 4096 - (((u32)b + a) & 4095))
        (void)b[a];
    (void)b[n - 1];
}

static HANDLE wdm_open(const char *dev)
{
    u32 b = 0, si = (u32)dev;
    u32 e = k32_have_vendor() ? k32_vcall(0x430, &b, NULL, NULL, &si, NULL) : ERROR_FILE_NOT_FOUND;
    if (e) {
        SETERR(e);
        return INVALID_HANDLE_VALUE;
    }
    HANDLE h = h_new(H_FILE, (u16)((b >> 2) & 0x3FFF));
    if (h == INVALID_HANDLE_VALUE) {
        k32_vcall(0x431, &b, NULL, NULL, NULL, NULL);
        SETERR(ERROR_TOO_MANY_OPEN_FILES);
        return h;
    }
    handles[(u32)h / 4].code = WDM;
    SETERR(0);
    return h;
}

static u32 wdm_handle(const struct hobj *o) { return 0x80000000u | (u32)o->dos << 2; }

static BOOL wdm_rw(const struct hobj *o, u32 fn, const void *buf, DWORD n, LPDWORD done)
{
    touch(buf, n);
    u32 b = wdm_handle(o), c = n, si = (u32)buf;
    u32 e = k32_vcall(fn, &b, &c, NULL, &si, NULL);
    if (done)
        *done = e ? 0 : c;
    if (e) {
        SETERR(e);
        return FALSE;
    }
    return TRUE;
}

/* DeviceIoControl (compat.c): -1 if h is no WDM device */
int wdm_ioctl(HANDLE h, DWORD code, LPVOID in, DWORD nin, LPVOID out, DWORD nout, LPDWORD got)
{
    u32 i = (u32)h / 4;
    if ((u32)h & 3 || i >= h_cap || handles[i].type != H_FILE || handles[i].code != WDM)
        return -1;
    touch(in, nin);
    touch(out, nout);
    u32 args[4] = { (u32)in, nin, (u32)out, nout };
    u32 b = wdm_handle(&handles[i]), c = code, si = (u32)args;
    u32 e = k32_vcall(0x432, &b, &c, NULL, &si, NULL);
    if (got)
        *got = c;
    SETERR(e);
    return e == 0 || e == ERROR_MORE_DATA ? (e == 0) : 0;
}

/* A WDM file opened by name relative to an open one (KSUSER.DLL's
 * KsCreatePin: the name is binary, bytes long). Our export. */
EXPORT HANDLE WINAPI W98RW_DeviceCreateRelative(HANDLE parent, const void *name, DWORD bytes)
{
    u32 i = (u32)parent / 4;
    if ((u32)parent & 3 || i >= h_cap || handles[i].type != H_FILE || handles[i].code != WDM) {
        SETERR(ERROR_INVALID_HANDLE);
        return INVALID_HANDLE_VALUE;
    }
    touch(name, bytes);
    u32 b = wdm_handle(&handles[i]), c = bytes, si = (u32)name;
    u32 e = k32_vcall(0x435, &b, &c, NULL, &si, NULL);
    if (e) {
        SETERR(e);
        return INVALID_HANDLE_VALUE;
    }
    HANDLE h = h_new(H_FILE, (u16)((b >> 2) & 0x3FFF));
    if (h == INVALID_HANDLE_VALUE) {
        k32_vcall(0x431, &b, NULL, NULL, NULL, NULL);
        SETERR(ERROR_TOO_MANY_OPEN_FILES);
        return h;
    }
    handles[(u32)h / 4].code = WDM;
    SETERR(0);
    return h;
}

/* The Win32 name (\\?\...) of the index-th device interface of a class
 * that is on, for SETUPAPI: its length with the 0, or 0 and the error
 * (ERROR_NO_MORE_ITEMS past the last). Our export. */
EXPORT DWORD WINAPI W98RW_DeviceInterface(const GUID *cls, DWORD index, LPSTR buf, DWORD size)
{
    char tmp[1];
    if (!buf || !size) {
        buf = tmp;
        size = 1;
    }
    touch(cls, sizeof *cls);
    touch(buf, size);
    u32 c = index, d = size, si = (u32)cls, di = (u32)buf;
    u32 e = k32_have_vendor() ? k32_vcall(0x438, NULL, &c, &d, &si, &di) : ERROR_NO_MORE_ITEMS;
    SETERR(e);
    return e == 0 || e == ERROR_INSUFFICIENT_BUFFER ? d : 0;
}

/* Overlapped requests on WDM devices: kernel streaming's reads and writes
 * of a stream finish later (ntkern/ntoskrnl/io.c, 436h and 437h); their
 * result is asked for by GetOverlappedResult. */
#define MAX_PENDING 64
static struct { LPOVERLAPPED o; u32 h, id; } pending[MAX_PENDING];

int wdm_ioctl_async(HANDLE h, DWORD code, LPVOID in, DWORD nin, LPVOID out, DWORD nout, LPDWORD got,
                    LPOVERLAPPED o)
{
    u32 i = (u32)h / 4;
    if ((u32)h & 3 || i >= h_cap || handles[i].type != H_FILE || handles[i].code != WDM)
        return -1;
    touch(in, nin);
    touch(out, nout);
    u32 args[4] = { (u32)in, nin, (u32)out, nout };
    u32 b = wdm_handle(&handles[i]), c = code, d = 0, si = (u32)args;
    u32 e = k32_vcall(0x436, &b, &c, &d, &si, NULL);
    if (e == ERROR_IO_PENDING) {
        int k = 0;
        while (k < MAX_PENDING && pending[k].o)
            k++;
        if (k == MAX_PENDING) {
            SETERR(ERROR_NOT_ENOUGH_MEMORY);    /* the request goes on, unseen */
            return 0;
        }
        pending[k].o = o;
        pending[k].h = wdm_handle(&handles[i]);
        pending[k].id = d;
        o->Internal = 0x103;            /* STATUS_PENDING */
        o->InternalHigh = 0;
        if (o->hEvent)
            ResetEvent(o->hEvent);
        SETERR(ERROR_IO_PENDING);
        return 0;
    }
    if (got)
        *got = c;
    o->Internal = e;
    o->InternalHigh = c;
    if (o->hEvent)
        SetEvent(o->hEvent);
    SETERR(e);
    return e == 0;
}

EXPORT BOOL WINAPI GetOverlappedResult(HANDLE h, LPOVERLAPPED o, LPDWORD got, BOOL wait)
{
    (void)h;
    int k = 0;
    while (k < MAX_PENDING && pending[k].o != o)
        k++;
    if (k == MAX_PENDING) {             /* finished at once, or by an earlier call */
        if (got)
            *got = (DWORD)o->InternalHigh;
        SETERR((DWORD)o->Internal);
        return o->Internal == 0;
    }
    for (;;) {
        u32 b = pending[k].h, c = pending[k].id;
        u32 e = k32_vcall(0x437, &b, &c, NULL, NULL, NULL);
        if (e == ERROR_IO_PENDING) {
            if (!wait) {
                SETERR(ERROR_IO_INCOMPLETE);
                return FALSE;
            }
            Sleep(1);
            continue;
        }
        pending[k].o = NULL;
        o->Internal = e;
        o->InternalHigh = e == ERROR_INVALID_PARAMETER ? 0 : c;
        if (got)
            *got = (DWORD)o->InternalHigh;
        if (o->hEvent)
            SetEvent(o->hEvent);
        SETERR(e);
        return e == 0;
    }
}

/* closing the device cancels its requests (KS does, on CLEANUP) */
/* forgets the requests of a WDM handle still pending: their OVERLAPPEDs
 * say aborted; the kernel drops the requests themselves when the handle
 * closes */
static void wdm_forget(u32 kh)
{
    for (int k = 0; k < MAX_PENDING; k++)
        if (pending[k].o && pending[k].h == kh) {
            pending[k].o->Internal = ERROR_OPERATION_ABORTED;
            pending[k].o->InternalHigh = 0;
            pending[k].o = NULL;
        }
}

EXPORT BOOL WINAPI CancelIo(HANDLE h)
{
    u32 i = (u32)h / 4;
    if (!((u32)h & 3) && i < h_cap && handles[i].type == H_FILE && handles[i].code == WDM)
        wdm_forget(wdm_handle(&handles[i]));
    return TRUE;
}

/* ------------------------------------------------- VxDs (440h-443h) */

/* DeviceIoControl to VxDs (docs/cleanroom/dioc.md): \\.\NAME opens the
 * loaded VxD of that DDB name, or the dynamic VxD the registry's KnownVxDs
 * names; \\.\FILE.VXD (any name with an extension or a directory) loads
 * the file as a dynamic VxD. KERNEL32 reads the file and hands its image
 * to the kernel. */
static int has_ch(const char *s, char c)
{
    for (; *s; s++)
        if (*s == c)
            return 1;
    return 0;
}

static void cat(char *d, const char *s)
{
    d += strlen(d);
    while ((*d++ = *s++))
        ;
}

static HANDLE vxd_handle(u32 b)
{
    HANDLE h = h_new(H_FILE, (u16)b);
    if (h == INVALID_HANDLE_VALUE) {
        k32_vcall(0x442, &b, NULL, NULL, NULL, NULL);
        SETERR(ERROR_TOO_MANY_OPEN_FILES);
        return h;
    }
    handles[(u32)h / 4].code = VXD;
    SETERR(0);
    return h;
}

/* the file's image, read into the heap: its size, 0 if not found */
static u32 vxd_read(const char *path, u8 **out)
{
    HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return 0;
    DWORD n = GetFileSize(f, NULL), got = 0;
    u8 *b = n && n != INVALID_FILE_SIZE && n < (4u << 20) ? HeapAlloc(GetProcessHeap(), 0, n) : NULL;
    if (b && (!ReadFile(f, b, n, &got, NULL) || got != n)) {
        HeapFree(GetProcessHeap(), 0, b);
        b = NULL;
    }
    CloseHandle(f);
    *out = b;
    return b ? n : 0;
}

/* A bare file name is looked for in the current directory, then the
 * SYSTEM directory, then the Windows directory (our choice of order). */
static HANDLE vxd_load(const char *file, DWORD flags)
{
    char path[MAX_PATH];
    u8 *img = NULL;
    u32 n = 0;
    int bare = !has_ch(file, '\\') && !has_ch(file, ':');
    for (int k = 0; k < (bare ? 3 : 1) && !n; k++) {
        path[0] = 0;
        if (k == 1)
            GetSystemDirectoryA(path, MAX_PATH - 14);
        else if (k == 2)
            GetWindowsDirectoryA(path, MAX_PATH - 14);
        if (path[0] && path[strlen(path) - 1] != '\\')
            cat(path, "\\");
        if (strlen(path) + strlen(file) >= MAX_PATH)
            continue;
        cat(path, file);
        n = vxd_read(path, &img);
    }
    if (!n) {
        SETERR(ERROR_FILE_NOT_FOUND);
        return INVALID_HANDLE_VALUE;
    }
    u32 b = 0, c = n, d = ((flags & FILE_FLAG_DELETE_ON_CLOSE) ? 1 : 0) | (u32)(cur - procs) << 1;
    u32 si = (u32)img, di = (u32)path;
    u32 e = k32_vcall(0x441, &b, &c, &d, &si, &di);
    HeapFree(GetProcessHeap(), 0, img);
    if (e) {
        SETERR(e);
        return INVALID_HANDLE_VALUE;
    }
    return vxd_handle(b);
}

static HANDLE vxd_open(const char *dev, DWORD flags)
{
    if (!k32_have_vendor()) {
        SETERR(ERROR_FILE_NOT_FOUND);
        return INVALID_HANDLE_VALUE;
    }
    if (has_ch(dev, '.') || has_ch(dev, '\\') || has_ch(dev, ':'))
        return vxd_load(dev, flags);
    if (strlen(dev) <= 8) {
        u32 b = 0, d = (u32)(cur - procs) << 1, si = (u32)dev;
        u32 e = k32_vcall(0x440, &b, NULL, &d, &si, NULL);
        if (!e)
            return vxd_handle(b);
        if (e != ERROR_FILE_NOT_FOUND) {
            SETERR(e);
            return INVALID_HANDLE_VALUE;
        }
    }
    char file[MAX_PATH];
    if (k32_reg_str(HKEY_LOCAL_MACHINE, "System\\CurrentControlSet\\Control\\SessionManager\\KnownVxDs", dev,
                    file, sizeof file) && file[0])
        return vxd_load(file, flags);
    SETERR(ERROR_FILE_NOT_FOUND);
    return INVALID_HANDLE_VALUE;
}

/* DeviceIoControl (compat.c): -1 if h is no VxD */
int vxd_ioctl(HANDLE h, DWORD code, LPVOID in, DWORD nin, LPVOID out, DWORD nout, LPDWORD got, LPOVERLAPPED o)
{
    u32 i = (u32)h / 4;
    if ((u32)h & 3 || i >= h_cap || handles[i].type != H_FILE || handles[i].code != VXD)
        return -1;
    touch(in, nin);
    touch(out, nout);
    u32 args[6] = { (u32)in, nin, (u32)out, nout, (u32)o, (u32)h };
    u32 b = handles[i].dos, c = code, si = (u32)args;
    u32 e = k32_vcall(0x443, &b, &c, NULL, &si, NULL);
    if (got)
        *got = e ? 0 : c;
    if (o) {                        /* done before it returns (dioc.c) */
        o->Internal = e;
        o->InternalHigh = e ? 0 : c;
        if (o->hEvent)
            SetEvent(o->hEvent);
    }
    SETERR(e);
    return e == 0;
}

EXPORT HANDLE WINAPI CreateFileA(LPCSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa,
                                 DWORD disp, DWORD flags, HANDLE tmpl)
{
    (void)sa; (void)flags; (void)tmpl;
    if (!name || !put_str(name, 0)) {
        SETERR(ERROR_INVALID_PARAMETER);
        return INVALID_HANDLE_VALUE;
    }
    u32 mode = (access & GENERIC_WRITE) ? ((access & GENERIC_READ) ? 2 : 1) : 0;
    mode |= (share & FILE_SHARE_WRITE) ? 0x40 : (share & FILE_SHARE_READ) ? 0x20 : 0x10;
    if (!stricmp_(name, "CON") || !stricmp_(name, "CONOUT$") || !stricmp_(name, "CONIN$"))
        return con_open(name, access);
    if (name[0] == '\\' && name[1] == '\\' && name[2] == '.' && name[3] == '\\') {
        HANDLE h = vxd_open(name + 4, flags);
        if (h != INVALID_HANDLE_VALUE || GetLastError() != ERROR_FILE_NOT_FOUND)
            return h;
    }
    if (name[0] == '\\' && name[1] == '\\' && (name[2] == '.' || name[2] == '?') && name[3] == '\\')
        return wdm_open(name + 4);
    /* INT 21h/6Ch: action 1 open, 2 truncate, 10h create */
    u32 action;
    switch (disp) {
    case CREATE_NEW: action = 0x10; break;
    case CREATE_ALWAYS: action = 0x12; break;
    case OPEN_EXISTING: action = 0x01; break;
    case OPEN_ALWAYS: action = 0x11; break;
    case TRUNCATE_EXISTING: action = 0x02; break;
    default: SETERR(ERROR_INVALID_PARAMETER); return INVALID_HANDLE_VALUE;
    }
    char full[128];
    static struct k32_lname ln;
    static char nw[MAX_PATH];
    struct k32_lname *lp = NULL;
    if ((action & 0xF0) == 0x10 && lfn_new(name, nw, sizeof nw, &ln) && kio_path(nw, full))
        lp = &ln;                   /* a new file with a long name */
    if (lp || kio_path(name, full)) {
        u32 b = mode, c = action, d = flags & 7;
        u32 e = kcall(0x421, &b, &c, &d, full, lp);
        if (!e) {
            if ((mode & 3) || c != 1)
                ini_changed();
            HANDLE h = h_new(H_FILE, (u16)b);
            if (h == INVALID_HANDLE_VALUE) {
                kio_close(b);
                SETERR(ERROR_TOO_MANY_OPEN_FILES);
                return h;
            }
            handles[(u32)h / 4].code = KIO;
            SETERR((disp == OPEN_ALWAYS || disp == CREATE_ALWAYS) && c != 2 ? ERROR_ALREADY_EXISTS : 0);
            return h;
        }
        if (e != 0x0F && e != KFS_DOS) {
            SETERR(dos_err(e));
            return INVALID_HANDLE_VALUE;
        }
    }
    struct rm r = { 0 };
    r.eax = 0x6C00;
    r.ebx = mode;
    r.ecx = 0;
    r.edx = action;
    r.esi = xb_off(xb);
    if (dos(&r)) {
        SETERR(dos_err(r.eax));
        return INVALID_HANDLE_VALUE;
    }
    u32 existed = (r.ecx & 0xFFFF) == 1;
    HANDLE h = h_new(H_FILE, (u16)r.eax);
    if (h == INVALID_HANDLE_VALUE) {
        struct rm c = { 0 };
        c.eax = 0x3E00; c.ebx = r.eax & 0xFFFF;
        dos(&c);
        SETERR(ERROR_TOO_MANY_OPEN_FILES);
        return h;
    }
    SETERR((disp == OPEN_ALWAYS || disp == CREATE_ALWAYS) && existed ? ERROR_ALREADY_EXISTS : 0);
    return h;
}

static void snap_free(u32 i);

EXPORT BOOL WINAPI CloseHandle(HANDLE h)
{
    int c = con_obj(h);
    if (c >= 0) {
        con_close(c);
        h_free(&handles[(u32)h / 4]);
        return TRUE;
    }
    u32 i = (u32)h / 4;
    if (!((u32)h & 3) && i < h_cap && handles[i].type == H_PROC) {
        h_free(&handles[i]);
        if (handles[i].dos)
            proc_release(&procs[handles[i].dos - 1]);
        return TRUE;
    }
    if (!((u32)h & 3) && i < h_cap && handles[i].type >= H_THREAD) {
        u8 t = handles[i].type;
        h_free(&handles[i]);
        obj_release(t, handles[i].dos);
        return TRUE;
    }
    struct hobj *o = h_get(h, H_FILE);
    if (!o)
        return FALSE;
    if (o->code >= SNAP) {
        snap_free(o->code - SNAP);
        o->code = 0;
        h_free(o);
        return TRUE;
    }
    if (o->code == WDM) {
        u32 b = wdm_handle(o);
        wdm_forget(b);
        k32_vcall(0x431, &b, NULL, NULL, NULL, NULL);
    } else if (o->code == VXD) {
        u32 b = o->dos;
        k32_vcall(0x442, &b, NULL, NULL, NULL, NULL);
    } else if (o->code == KIO)
        kio_close(o->dos);
    else if (o->dos > 2) {
        struct rm r = { 0 };
        r.eax = 0x3E00; r.ebx = o->dos;
        dos(&r);
    }
    o->code = 0;
    h_free(o);
    return TRUE;
}

EXPORT BOOL WINAPI ReadFile(HANDLE h, LPVOID buf, DWORD n, LPDWORD got, LPOVERLAPPED ov)
{
    (void)ov;
    int c = con_obj(h);
    if (c >= 0)
        return con_read_file(c, buf, n, got);
    struct hobj *o = h_get(h, H_FILE);
    if (got)
        *got = 0;
    if (!o)
        return FALSE;
    if (o->code == WDM)
        return wdm_rw(o, 0x433, buf, n, got);
    if (o->code == VXD) {
        SETERR(ERROR_INVALID_FUNCTION);
        return FALSE;
    }
    DWORD done = 0;
    if (o->code == KIO) {
        while (done < n) {
            if (done && (k32_pass(), !(o = h_get(h, H_FILE)) || o->code != KIO))
                return FALSE;       /* closed meanwhile */
            u32 b = o->dos, c = n - done > KIO_CHUNK ? KIO_CHUNK : n - done, want = c, all = n;
            u32 e = kcall(0x423, &b, &c, &all, (u8 *)buf + done, NULL);
            done += c;
            if (got)
                *got = done;
            if (e) {
                SETERR(e == 0x1E ? ERROR_NOACCESS : dos_err(e));
                return FALSE;
            }
            if (c < want)
                break;
        }
        return TRUE;
    }
    while (done < n) {
        u32 want = n - done > XB_DATA ? XB_DATA : n - done;
        struct rm r = { 0 };
        r.eax = 0x3F00; r.ebx = o->dos; r.ecx = want; r.edx = xb_off(xb);
        if (dos(&r)) {
            SETERR(dos_err(r.eax));
            return FALSE;
        }
        u32 k = r.eax & 0xFFFF;
        memcpy((u8 *)buf + done, xb, k);
        done += k;
        if (got)
            *got = done;
        if (k < want)
            break;
    }
    return TRUE;
}

EXPORT BOOL WINAPI WriteFile(HANDLE h, LPCVOID buf, DWORD n, LPDWORD put, LPOVERLAPPED ov)
{
    (void)ov;
    int c = con_obj(h);
    if (c >= 0)
        return con_write_file(c, buf, n, put);
    struct hobj *o = h_get(h, H_FILE);
    if (put)
        *put = 0;
    if (!o)
        return FALSE;
    if (o->code == WDM)
        return wdm_rw(o, 0x434, buf, n, put);
    if (o->code == VXD) {
        SETERR(ERROR_INVALID_FUNCTION);
        return FALSE;
    }
    DWORD done = 0;
    if (o->code == KIO) {
        if (n)
            ini_changed();
        while (done < n) {
            if (done && (k32_pass(), !(o = h_get(h, H_FILE)) || o->code != KIO))
                return FALSE;       /* closed meanwhile */
            u32 b = o->dos, c = n - done > KIO_CHUNK ? KIO_CHUNK : n - done, want = c, all = n;
            u32 e = kcall(0x424, &b, &c, &all, (const u8 *)buf + done, NULL);
            done += c;
            if (put)
                *put = done;
            if (e) {
                SETERR(e == 0x1F ? ERROR_NOACCESS : e == 0x27 ? ERROR_DISK_FULL : dos_err(e));
                return FALSE;
            }
            if (c < want) {
                SETERR(ERROR_DISK_FULL);
                return FALSE;
            }
        }
        return TRUE;
    }
    do {
        u32 want = n - done > XB_DATA ? XB_DATA : n - done;
        memcpy(xb, (const u8 *)buf + done, want);
        struct rm r = { 0 };
        r.eax = 0x4000; r.ebx = o->dos; r.ecx = want; r.edx = xb_off(xb);
        if (dos(&r)) {
            SETERR(dos_err(r.eax));
            return FALSE;
        }
        done += r.eax & 0xFFFF;
        if (put)
            *put = done;
        if ((r.eax & 0xFFFF) < want) {
            SETERR(ERROR_DISK_FULL);
            return n == 0;
        }
    } while (done < n);
    return TRUE;
}

EXPORT DWORD WINAPI SetFilePointer(HANDLE h, LONG dist, PLONG high, DWORD how)
{
    struct hobj *o = h_get(h, H_FILE);
    if (!o)
        return INVALID_SET_FILE_POINTER;
    if (high && *high && *high != -1) {
        SETERR(ERROR_INVALID_PARAMETER);
        return INVALID_SET_FILE_POINTER;
    }
    if (o->code == KIO) {
        u32 b = o->dos, c = (u32)dist, d = how & 3;
        u32 e = how > 2 ? 1 : kcall(0x425, &b, &c, &d, NULL, NULL);
        if (e) {
            SETERR(dos_err(e));
            return INVALID_SET_FILE_POINTER;
        }
        if (high)
            *high = 0;
        SETERR(0);
        return c;
    }
    struct rm r = { 0 };
    r.eax = 0x4200 | (how & 3);
    r.ebx = o->dos;
    r.ecx = ((u32)dist >> 16) & 0xFFFF;
    r.edx = (u32)dist & 0xFFFF;
    if (dos(&r)) {
        SETERR(dos_err(r.eax));
        return INVALID_SET_FILE_POINTER;
    }
    if (high)
        *high = 0;
    SETERR(0);
    return (r.edx & 0xFFFF) << 16 | (r.eax & 0xFFFF);
}

struct kinfo { u32 attr, size, datetime, drive, serial, index; };

static int kio_info(u32 kh, struct kinfo *ki)
{
    return (int)kcall(0x426, &kh, NULL, NULL, ki, NULL);
}

EXPORT DWORD WINAPI GetFileSize(HANDLE h, LPDWORD high)
{
    u32 kh = kio_of(h);
    if (kh) {
        struct kinfo ki = { 0 };
        if (kio_info(kh, &ki)) {
            SETERR(ERROR_INVALID_HANDLE);
            return INVALID_FILE_SIZE;
        }
        if (high)
            *high = 0;
        SETERR(0);
        return ki.size;
    }
    DWORD pos = SetFilePointer(h, 0, NULL, FILE_CURRENT);
    if (pos == INVALID_SET_FILE_POINTER)
        return pos;
    DWORD end = SetFilePointer(h, 0, NULL, FILE_END);
    SetFilePointer(h, (LONG)pos, NULL, FILE_BEGIN);
    if (high)
        *high = 0;
    return end;
}

EXPORT BOOL WINAPI SetEndOfFile(HANDLE h)
{
    struct hobj *o = h_get(h, H_FILE);
    if (!o)
        return FALSE;
    if (o->code == KIO) {
        u32 b = o->dos, c = 0;
        u32 e = kcall(0x424, &b, &c, NULL, NULL, NULL);
        if (e)
            SETERR(dos_err(e));
        return !e;
    }
    struct rm r = { 0 };
    r.eax = 0x4000; r.ebx = o->dos; r.ecx = 0; r.edx = xb_off(xb);
    return !dos(&r);
}

EXPORT BOOL WINAPI FlushFileBuffers(HANDLE h)
{
    struct hobj *o = h_get(h, H_FILE);
    if (!o)
        return FALSE;
    if (o->code == KIO) {
        u32 b = o->dos;
        kcall(0x42D, &b, NULL, NULL, NULL, NULL);
        return TRUE;
    }
    struct rm r = { 0 };
    r.eax = 0x6800; r.ebx = o->dos;
    dos(&r);
    return TRUE;
}

EXPORT DWORD WINAPI GetFileType(HANDLE h)
{
    if (con_obj(h) >= 0)
        return FILE_TYPE_CHAR;
    struct hobj *o = h_get(h, H_FILE);
    if (!o)
        return FILE_TYPE_UNKNOWN;
    if (o->code == KIO)
        return FILE_TYPE_DISK;
    struct rm r = { 0 };
    r.eax = 0x4400; r.ebx = o->dos;
    if (dos(&r))
        return FILE_TYPE_UNKNOWN;
    return (r.edx & 0x80) ? FILE_TYPE_CHAR : FILE_TYPE_DISK;
}

static BOOL path_call(u32 ax, LPCSTR name)
{
    if (!name || !put_str(name, 0)) {
        SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    struct rm r = { 0 };
    r.eax = ax; r.edx = xb_off(xb);
    if (dos(&r)) {
        SETERR(dos_err(r.eax));
        return FALSE;
    }
    return TRUE;
}

/* a path call to the kernel (428h op) or else to DOS (ax) */
static BOOL path_op(u32 op, u32 ax, LPCSTR n)
{
    int e = kio_pathop(n, op, NULL, NULL, NULL);
    if (e < 0)
        return path_call(ax, n);
    if (e)
        SETERR(dos_err((u32)e));
    return !e;
}

EXPORT BOOL WINAPI DeleteFileA(LPCSTR n) { return path_op(2, 0x4100, n); }
EXPORT BOOL WINAPI CreateDirectoryA(LPCSTR n, LPSECURITY_ATTRIBUTES sa)
{
    (void)sa;
    if (path_op(3, 0x3900, n))
        return TRUE;
    /* DOS says "access denied" for a name that exists; Win32 says so
     * (installers create every level of a path and skip that error) */
    if (GetFileAttributesA(n) != INVALID_FILE_ATTRIBUTES)
        SETERR(ERROR_ALREADY_EXISTS);
    return FALSE;
}
EXPORT BOOL WINAPI RemoveDirectoryA(LPCSTR n) { return path_op(4, 0x3A00, n); }
EXPORT BOOL WINAPI SetCurrentDirectoryA(LPCSTR n)
{
    if (!path_call(0x3B00, n))
        return FALSE;
    if (n[0] && n[1] == ':') {      /* the drive too, as in Win32 */
        struct rm r = { 0 };
        r.eax = 0x0E00;
        r.edx = (u32)((n[0] | 0x20) - 'a');
        dos(&r);
    }
    cwd_read(cur);                  /* this process's directory from now on */
    return TRUE;
}

EXPORT DWORD WINAPI GetFileAttributesA(LPCSTR name)
{
    u32 c = 0;
    int e = kio_pathop(name, 0, &c, NULL, NULL);
    if (e >= 0) {
        if (e) {
            SETERR(dos_err((u32)e));
            return INVALID_FILE_ATTRIBUTES;
        }
        c &= 0x37;
        return c ? c : FILE_ATTRIBUTE_NORMAL;
    }
    if (!name || !put_str(name, 0))
        return INVALID_FILE_ATTRIBUTES;
    struct rm r = { 0 };
    r.eax = 0x4300; r.edx = xb_off(xb);
    if (dos(&r)) {
        SETERR(dos_err(r.eax));
        return INVALID_FILE_ATTRIBUTES;
    }
    u32 a = r.ecx & 0x37;
    return a ? a : FILE_ATTRIBUTE_NORMAL;
}

/* DOS says "access denied" when the new name is taken; Win32 says so */
static DWORD move_err(u32 e, LPCSTR to)
{
    if ((e & 0xFFFF) == 5 && GetFileAttributesA(to) != INVALID_FILE_ATTRIBUTES)
        return ERROR_ALREADY_EXISTS;
    return dos_err(e);
}

EXPORT BOOL WINAPI MoveFileA(LPCSTR from, LPCSTR to)
{
    char a[128], b[128];
    static struct k32_lname ln;
    static char nw[MAX_PATH];
    u32 lp = 0;
    if (to && lfn_new(to, nw, sizeof nw, &ln) && kio_path(nw, b))
        lp = (u32)&ln;              /* to a long name */
    if (kio_path(from, a) && (lp || kio_path(to, b))) {
        u32 si = (u32)a, di = (u32)b;
        u32 e = k32_vcall(0x429, NULL, NULL, &lp, &si, &di);
        lfn_changed();
        if (e == 0x0F)
            kio_drives(1);
        else {
            if (e)
                SETERR(move_err(e, to));
            else
                ini_changed();
            return !e;
        }
    }
    if (!from || !to || !put_str(from, 0) || !put_str(to, 512))
        return FALSE;
    struct rm r = { 0 };
    r.eax = 0x5600; r.edx = xb_off(xb); r.edi = xb_off(xb + 512);
    if (dos(&r)) {
        SETERR(move_err(r.eax, to));
        return FALSE;
    }
    return TRUE;
}

/* Windows 98 has no MOVEFILE_DELAY_UNTIL_REBOOT (setup programs use
 * WININIT.INI's [rename] instead): such a call fails, as there */
EXPORT BOOL WINAPI MoveFileExA(LPCSTR from, LPCSTR to, DWORD flags)
{
    if (flags & MOVEFILE_DELAY_UNTIL_REBOOT || !to) {
        SETERR(ERROR_CALL_NOT_IMPLEMENTED);
        return FALSE;
    }
    if (MoveFileA(from, to))
        return TRUE;
    DWORD e = GetLastError();
    if (flags & MOVEFILE_REPLACE_EXISTING && (e == ERROR_ALREADY_EXISTS || e == ERROR_FILE_EXISTS)
        && GetFileAttributesA(from) != INVALID_FILE_ATTRIBUTES) {
        if (flags & MOVEFILE_COPY_ALLOWED) {
            if (CopyFileA(from, to, FALSE) && DeleteFileA(from))
                return TRUE;
            return FALSE;
        }
        if (DeleteFileA(to) && MoveFileA(from, to))
            return TRUE;
        return FALSE;
    }
    if (flags & MOVEFILE_COPY_ALLOWED && e == ERROR_NOT_SAME_DEVICE && CopyFileA(from, to, TRUE))
        return DeleteFileA(from);
    SETERR(e);
    return FALSE;
}

EXPORT DWORD WINAPI GetCurrentDirectoryA(DWORD n, LPSTR buf)
{
    struct rm r = { 0 };
    r.eax = 0x1900;
    dos(&r);
    char d = (char)('A' + (r.eax & 0xFF));
    r.eax = 0x4700; r.edx = 0; r.esi = xb_off(xb + 3);
    if (dos(&r))
        return 0;
    xb[0] = (u8)d; xb[1] = ':'; xb[2] = '\\';
    nls_name_from_dos((char *)xb);
    u32 l = strlen((char *)xb);
    if (l + 1 > n)
        return l + 1;
    memcpy(buf, xb, l + 1);
    return l;
}

EXPORT DWORD WINAPI GetFullPathNameA(LPCSTR name, DWORD n, LPSTR buf, LPSTR *file)
{
    if (!name || !put_str(name, 0))
        return 0;
    struct rm r = { 0 };
    r.eax = 0x6000; r.esi = xb_off(xb); r.edi = xb_off(xb + 512);
    if (dos(&r)) {
        SETERR(dos_err(r.eax));
        return 0;
    }
    char *p = (char *)xb + 512;
    nls_name_from_dos(p);
    u32 l = strlen(p);
    if (l + 1 > n)
        return l + 1;
    memcpy(buf, p, l + 1);
    if (file) {
        *file = buf;
        for (char *q = buf; *q; q++)
            if (*q == '\\')
                *file = q + 1;
    }
    return l;
}

/* FindFirstFile/FindNextFile through a DTA per search in our heap, or
 * the kernel's search record on its drives */
struct kfind {
    u32 magic, drive, dir, idx;
    u8 pat[11], attr;
    u8 fattr, pad[3];
    u32 size, datetime, cdatetime, adate;
    u8 name[11], pad2;
    char lname[260];                /* a file system driver's long name (DOS code page), "" if none */
};
#define KFIND_IFS 0x444E4649        /* the kernel's search on a file system driver's drive */
struct find { u8 kio; u8 dta[43]; struct kfind k; char dir[260]; };  /* dir: for the long names (lfn.c) */
/* DOS date and time (local, 2 s steps) <-> FILETIME. DOS keeps local
 * time and so do we: local and "UTC" file times are the same. */
static void dos_to_ft(u16 date, u16 time, LPFILETIME ft)
{
    SYSTEMTIME st;
    memset(&st, 0, sizeof st);
    st.wYear = (WORD)(1980 + (date >> 9));
    st.wMonth = (WORD)(date >> 5 & 15);
    st.wDay = (WORD)(date & 31);
    st.wHour = (WORD)(time >> 11);
    st.wMinute = (WORD)(time >> 5 & 63);
    st.wSecond = (WORD)((time & 31) * 2);
    if (!st.wMonth || !st.wDay || !SystemTimeToFileTime(&st, ft))
        ft->dwLowDateTime = ft->dwHighDateTime = 0;
}

static int ft_to_dos(const FILETIME *ft, u16 *date, u16 *time)
{
    SYSTEMTIME st;
    if (!FileTimeToSystemTime(ft, &st) || st.wYear < 1980 || st.wYear > 2107)
        return 0;
    *date = (u16)((st.wYear - 1980) << 9 | st.wMonth << 5 | st.wDay);
    *time = (u16)(st.wHour << 11 | st.wMinute << 5 | st.wSecond / 2);
    return 1;
}

EXPORT BOOL WINAPI GetFileTime(HANDLE h, LPFILETIME c, LPFILETIME a, LPFILETIME w)
{
    struct hobj *o = h_get(h, H_FILE);
    if (!o)
        return FALSE;
    FILETIME ft;
    if (o->code == KIO) {
        struct kinfo ki = { 0 };
        if (kio_info(o->dos, &ki)) {
            SETERR(ERROR_INVALID_HANDLE);
            return FALSE;
        }
        dos_to_ft((u16)(ki.datetime >> 16), (u16)ki.datetime, &ft);
        if (c) *c = ft;
        if (a) *a = ft;
        if (w) *w = ft;
        return TRUE;
    }
    struct rm r = { 0 };
    r.eax = 0x5700; r.ebx = o->dos;
    if (dos(&r)) {
        SETERR(dos_err(r.eax));
        return FALSE;
    }
    dos_to_ft((u16)r.edx, (u16)r.ecx, &ft);
    if (c) *c = ft;
    if (a) *a = ft;
    if (w) *w = ft;
    return TRUE;
}

EXPORT BOOL WINAPI SetFileTime(HANDLE h, const FILETIME *c, const FILETIME *a, const FILETIME *w)
{
    (void)c; (void)a;
    struct hobj *o = h_get(h, H_FILE);
    u16 date, time;
    if (!o)
        return FALSE;
    if (!w)
        return TRUE;            /* DOS keeps only the write time */
    if (!ft_to_dos(w, &date, &time)) {
        SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (o->code == KIO) {
        u32 b = o->dos, cx = (u32)date << 16 | time;
        u32 e = kcall(0x427, &b, &cx, NULL, NULL, NULL);
        if (e)
            SETERR(dos_err(e));
        return !e;
    }
    struct rm r = { 0 };
    r.eax = 0x5701; r.ebx = o->dos; r.ecx = time; r.edx = date;
    if (dos(&r)) {
        SETERR(dos_err(r.eax));
        return FALSE;
    }
    return TRUE;
}

EXPORT BOOL WINAPI SetFileAttributesA(LPCSTR name, DWORD attr)
{
    u32 c = attr & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN |
                    FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_ARCHIVE);
    int e = kio_pathop(name, 1, &c, NULL, NULL);
    if (e >= 0) {
        if (e)
            SETERR(dos_err((u32)e));
        return !e;
    }
    if (!name || !put_str(name, 0)) {
        SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    struct rm r = { 0 };
    r.eax = 0x4301; r.edx = xb_off(xb);
    r.ecx = attr & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN |
                    FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_ARCHIVE);
    if (dos(&r)) {
        SETERR(dos_err(r.eax));
        return FALSE;
    }
    return TRUE;
}

/* a byte of the DOS VM's memory, which is ours too, by segment and offset */
static const u8 *rm_ptr(u32 seg, u32 off)
{
    u32 a = ((seg & 0xFFFF) << 4) + (off & 0xFFFF);
    __asm__ volatile("" : "+r"(a));     /* not a null pointer, whatever the compiler thinks */
    return (const u8 *)a;
}

/* C: to Z: as DOS answers for each (INT 21h/4408h: 0Fh is "invalid
 * drive"; other errors, 1 from a network or CD-ROM redirector, still mean
 * the drive is there): 24 calls */
static DWORD drives_ioctl(void)
{
    DWORD mask = 0;
    for (u32 d = 3; d <= 26; d++) {
        struct rm r = { 0 };
        r.eax = 0x4408; r.ebx = d;
        if (!dos(&r) || (r.eax & 0xFFFF) != 0x0F)
            mask |= 1u << (d - 1);
    }
    return mask;
}

/* The same from DOS's own table of drives, without a call: the current
 * directory structures (the array at offset 16h of the list of lists,
 * INT 21h AH=52h; LASTDRIVE entries of 58h bytes) have a flags word at
 * 43h whose top two bits say that the drive is a disk or a redirector's.
 * ~0 when the table is not where DOS 4 and later keep it. */
static DWORD drives_cds(void)
{
    static const u8 *lol;
    static int asked;
    if (!asked) {
        asked = 1;
        struct rm r = { 0 };
        r.eax = 0x5200;
        if (!rm_int(0x21, &r) && ((r.es << 4) + (r.ebx & 0xFFFF)))
            lol = rm_ptr(r.es, r.ebx);
    }
    if (!lol)
        return ~0u;
    u32 off = *(const u16 *)(lol + 0x16), seg = *(const u16 *)(lol + 0x18), last = lol[0x21];
    if ((!seg && !off) || last < 3 || last > 26)
        return ~0u;
    const u8 *cds = rm_ptr(seg, off);
    DWORD mask = 0;
    for (u32 d = 2; d < last; d++)
        if (*(const u16 *)(cds + d * 0x58 + 0x43) & 0xC000)
            mask |= 1u << d;
    return mask;
}

/* A: and B: only when the BIOS reports floppies (the equipment word at
 * 0040:0010, what INT 11h returns); C: to Z: when DOS knows the drive.
 * The first time both ways of asking DOS are compared: where they agree
 * the table is read from then on, which needs no call at all. */
EXPORT DWORD WINAPI GetLogicalDrives(void)
{
    static int cds_ok;                  /* 1: the table agrees with the calls, -1: it does not */
    DWORD mask = 0;
    u32 equip = *(const u16 *)rm_ptr(0x40, 0x10);
    if (equip & 1)
        mask |= (equip >> 6 & 3) ? 3 : 1;
    DWORD c = cds_ok >= 0 ? drives_cds() : ~0u;
    if (cds_ok > 0 && c != ~0u)
        return mask | c;
    DWORD m = drives_ioctl();
    if (!cds_ok)
        cds_ok = c == m ? 1 : -1;
    return mask | m;
}

static BOOL free_space(LPCSTR root, LPDWORD spc, LPDWORD bps, LPDWORD freec, LPDWORD totc)
{
    u32 drv;
    if (root && root[0] && root[1] == ':')
        drv = (u32)((root[0] | 0x20) - 'a');
    else {
        if (!cur->cwd[0]) {
            cwd_sync();
            if (!cur->cwd[0])
                cwd_read(cur);
        }
        drv = (u32)((cur->cwd[0] | 0x20) - 'a');
    }
    if (drv < 26 && (kio_drives(0) & (1u << drv))) {
        u32 b = drv, c = 0, d = 0, si = 0;
        u32 e = k32_vcall(0x42C, &b, &c, &d, &si, NULL);
        if (!e) {
            /* as Windows 98 answers it: no more than 2 GB of either */
            u32 per = b * c, most = per ? 0x7FFFFFFFu / per : 0;
            if (d > most) d = most;
            if (si > most) si = most;
            if (spc) *spc = b;
            if (bps) *bps = c;
            if (freec) *freec = d;
            if (totc) *totc = si;
            return TRUE;
        }
        kio_drives(1);
    }
    struct rm r = { 0 };
    r.eax = 0x3600;
    r.edx = root && root[0] && root[1] == ':' ? (u32)((root[0] | 0x20) - 'a' + 1) : 0;
    if (dos(&r) || (r.eax & 0xFFFF) == 0xFFFF) {
        SETERR(ERROR_INVALID_DRIVE);
        return FALSE;
    }
    if (spc) *spc = r.eax & 0xFFFF;
    if (bps) *bps = r.ecx & 0xFFFF;
    if (freec) *freec = r.ebx & 0xFFFF;
    if (totc) *totc = r.edx & 0xFFFF;
    return TRUE;
}

/* a CD as Windows 98's CDFS gives it: 2048-byte sectors, one to a
 * cluster, none free (Diablo's STORM.DLL checks this before it opens an
 * archive on a CD) */
EXPORT BOOL WINAPI GetDiskFreeSpaceA(LPCSTR root, LPDWORD spc, LPDWORD bps, LPDWORD freec, LPDWORD totc)
{
    DWORD b = 0, c = 0, d = 0, t = 0;
    if (!free_space(root, &b, &c, &d, &t))
        return FALSE;
    if (GetDriveTypeA(root) == DRIVE_CDROM) {
        u32 bytes = b * c;
        t = bytes >= 2048 ? (u32)((u64)t * bytes / 2048) : t;
        b = 1;
        c = 2048;
        d = 0;
    }
    if (spc) *spc = b;
    if (bps) *bps = c;
    if (freec) *freec = d;
    if (totc) *totc = t;
    return TRUE;
}

static void dta_to_find(const u8 *dta, LPWIN32_FIND_DATAA fd)
{
    memset(fd, 0, sizeof *fd);
    fd->dwFileAttributes = dta[21] ? dta[21] : FILE_ATTRIBUTE_NORMAL;
    fd->nFileSizeLow = *(const u32 *)(dta + 26);
    dos_to_ft(*(const u16 *)(dta + 24), *(const u16 *)(dta + 22), &fd->ftLastWriteTime);
    fd->ftCreationTime = fd->ftLastAccessTime = fd->ftLastWriteTime;
    u32 i = 0;
    for (; i < 12 && dta[30 + i]; i++)
        fd->cFileName[i] = (char)dta[30 + i];
    fd->cFileName[i] = 0;
    nls_name_from_dos(fd->cFileName);
    memcpy(fd->cAlternateFileName, fd->cFileName, i + 1);
}

/* the long names of a search: the kernel's own FAT ones from the
 * directory (lfn.c), a file system driver's from the driver */
static void find_long(struct find *f, WIN32_FIND_DATAA *fd)
{
    if (!f->kio || f->k.magic != KFIND_IFS)
        lfn_find_fill(f->dir, fd);
}

/* a search is its handle's code; the DTA is at xb + 400h during a call */
#define find_of(h) ((struct find *)handles[(u32)(h) / 4].code)

/* DOS finds files into its disk transfer area, which has to be ours at
 * every call (a DOS program run from here leaves its own). DOS keeps the
 * DTA's address in its swappable data area (INT 21h AX=5D06h, offset
 * 0Ch): where a look there shows what was set, the DTA is only set again
 * when it has changed, and listing a folder is one DOS call per file
 * instead of two. */
static void find_dta(void)
{
    static const u8 *sda;
    static int sda_ok;                  /* 1: the address is seen there, -1: it is not */
    u32 want = (u32)boot.rmseg << 16 | xb_off(xb + 0x400);
    if (sda_ok > 0 && *(const u32 *)(sda + 0x0C) == want)
        return;
    struct rm r = { 0 };
    r.eax = 0x1A00; r.edx = xb_off(xb + 0x400);
    dos(&r);
    if (!sda_ok) {
        memset(&r, 0, sizeof r);
        r.eax = 0x5D06;
        sda_ok = -1;
        if (!rm_int(0x21, &r) && !(r.flags & 1) && ((r.ds << 4) + (r.esi & 0xFFFF))) {
            sda = rm_ptr(r.ds, r.esi);
            if (*(const u32 *)(sda + 0x0C) == want)
                sda_ok = 1;
        }
    }
}

static void kfind_to_find(const struct kfind *k, LPWIN32_FIND_DATAA fd)
{
    memset(fd, 0, sizeof *fd);
    fd->dwFileAttributes = k->fattr ? k->fattr : FILE_ATTRIBUTE_NORMAL;
    fd->nFileSizeLow = k->size;
    dos_to_ft((u16)(k->datetime >> 16), (u16)k->datetime, &fd->ftLastWriteTime);
    dos_to_ft((u16)(k->cdatetime >> 16), (u16)k->cdatetime, &fd->ftCreationTime);
    dos_to_ft((u16)k->adate, 0, &fd->ftLastAccessTime);
    if (!fd->ftCreationTime.dwLowDateTime && !fd->ftCreationTime.dwHighDateTime)
        fd->ftCreationTime = fd->ftLastWriteTime;
    if (!fd->ftLastAccessTime.dwLowDateTime && !fd->ftLastAccessTime.dwHighDateTime)
        fd->ftLastAccessTime = fd->ftLastWriteTime;
    u32 i = 0, e = 8;
    while (e > 0 && k->name[e - 1] == ' ')
        e--;
    for (u32 j = 0; j < e; j++)
        fd->cFileName[i++] = (char)(j == 0 && k->name[0] == 0x05 ? 0xE5 : k->name[j]);
    e = 11;
    while (e > 8 && k->name[e - 1] == ' ')
        e--;
    if (e > 8)
        fd->cFileName[i++] = '.';
    for (u32 j = 8; j < e; j++)
        fd->cFileName[i++] = (char)k->name[j];
    fd->cFileName[i] = 0;
    nls_name_from_dos(fd->cFileName);
    memcpy(fd->cAlternateFileName, fd->cFileName, i + 1);
    if (k->lname[0]) {
        u32 n = strlen(k->lname);
        if (n >= sizeof fd->cFileName)
            n = sizeof fd->cFileName - 1;
        memcpy(fd->cFileName, k->lname, n);
        fd->cFileName[n] = 0;
        nls_name_from_dos(fd->cFileName);
    }
}

/* In Win32 a "*" in the last name matches across the dot: "*" and "MSI*"
 * find "INSTMSI.MSI" too. To DOS (and the kernel's 8.3 matching) "*" is
 * "*." and finds only names without an extension; a last name with a
 * star and no dot gets ".*", as Windows 98 does. */
static LPCSTR win32_star(LPCSTR pat, char *buf)
{
    if (!pat)
        return pat;
    const char *last = pat;
    for (const char *p = pat; *p; p++)
        if (*p == '\\' || *p == '/' || *p == ':')
            last = p + 1;
    int star = 0;
    for (const char *p = last; *p; p++) {
        if (*p == '.')
            return pat;
        star |= *p == '*';
    }
    u32 n = strlen(pat);
    if (!star || n + 3 > MAX_PATH)
        return pat;
    memcpy(buf, pat, n);
    memcpy(buf + n, ".*", 3);
    return buf;
}

EXPORT HANDLE WINAPI FindFirstFileA(LPCSTR pat, LPWIN32_FIND_DATAA fd)
{
    char full[128];
    char star[MAX_PATH];
    pat = win32_star(pat, star);
    if (pat && kio_path(pat, full)) {
        struct find *f = HeapAlloc(GetProcessHeap(), 0, sizeof *f);
        if (!f) {
            SETERR(ERROR_NOT_ENOUGH_MEMORY);
            return INVALID_HANDLE_VALUE;
        }
        u32 c = 0x37;
        u32 e = kcall(0x42A, NULL, &c, NULL, full, &f->k);
        if (e != 0x0F) {
            if (e) {
                HeapFree(GetProcessHeap(), 0, f);
                SETERR(e == 0x12 ? ERROR_FILE_NOT_FOUND : dos_err(e));
                return INVALID_HANDLE_VALUE;
            }
            f->kio = 1;
            kfind_to_find(&f->k, fd);
            lfn_find_dir(pat, f->dir, sizeof f->dir);
            find_long(f, fd);
            HANDLE h = h_new(H_FIND, 0);
            if (h == INVALID_HANDLE_VALUE) {
                HeapFree(GetProcessHeap(), 0, f);
                SETERR(ERROR_TOO_MANY_OPEN_FILES);
                return h;
            }
            handles[(u32)h / 4].code = (u32)f;
            return h;
        }
        HeapFree(GetProcessHeap(), 0, f);
    }
    if (!pat || !put_str(pat, 0)) {
        SETERR(ERROR_INVALID_PARAMETER);
        return INVALID_HANDLE_VALUE;
    }
    find_dta();
    struct rm r = { 0 };
    r.eax = 0x4E00; r.ecx = 0x37; r.edx = xb_off(xb);
    if (dos(&r)) {
        SETERR(dos_err(r.eax) == ERROR_NO_MORE_FILES ? ERROR_FILE_NOT_FOUND : dos_err(r.eax));
        return INVALID_HANDLE_VALUE;
    }
    struct find *f = HeapAlloc(GetProcessHeap(), 0, sizeof *f);
    if (!f) {
        SETERR(ERROR_NOT_ENOUGH_MEMORY);
        return INVALID_HANDLE_VALUE;
    }
    f->kio = 0;
    memcpy(f->dta, xb + 0x400, 43);
    dta_to_find(f->dta, fd);
    lfn_find_dir(pat, f->dir, sizeof f->dir);
    lfn_find_fill(f->dir, fd);
    HANDLE h = h_new(H_FIND, 0);
    if (h == INVALID_HANDLE_VALUE)
        return h;
    handles[(u32)h / 4].code = (u32)f;
    return h;
}

EXPORT BOOL WINAPI FindNextFileA(HANDLE h, LPWIN32_FIND_DATAA fd)
{
    if (!h_get(h, H_FIND))
        return FALSE;
    struct find *f = find_of(h);
    if (f->kio) {
        if (kcall(0x42B, NULL, NULL, NULL, NULL, &f->k)) {
            SETERR(ERROR_NO_MORE_FILES);
            return FALSE;
        }
        kfind_to_find(&f->k, fd);
        find_long(f, fd);
        return TRUE;
    }
    memcpy(xb + 0x400, f->dta, 43);
    find_dta();
    struct rm r = { 0 };
    r.eax = 0x4F00;
    if (dos(&r)) {
        SETERR(ERROR_NO_MORE_FILES);
        return FALSE;
    }
    memcpy(f->dta, xb + 0x400, 43);
    dta_to_find(f->dta, fd);
    lfn_find_fill(f->dir, fd);
    return TRUE;
}

EXPORT BOOL WINAPI FindClose(HANDLE h)
{
    struct hobj *o = h_get(h, H_FIND);
    if (!o)
        return FALSE;
    struct find *f = find_of(h);
    if (f->kio && f->k.magic == KFIND_IFS && f->k.dir) {
        u32 b = f->k.dir;
        k32_vcall(0x422, &b, NULL, NULL, NULL, NULL);   /* the driver's search ends */
    }
    HeapFree(GetProcessHeap(), 0, f);
    h_free(o);
    return TRUE;
}

/* --------------------------------------------------------------- memory */


static struct region *region_of(u32 a)
{
    for (u32 i = 0; i < rg_top; i++)
        if (regions[i].size && regions[i].owner == cur &&
            a >= regions[i].base && a < regions[i].base + regions[i].size)
            return &regions[i];
    return NULL;
}

static u32 va_block(u32 a, u32 len, DWORD type, u32 *h)
{
    return (type & MEM_COMMIT) ? dpmi_alloc(a, len, h) : dpmi_reserve(a, len, h);
}

EXPORT LPVOID WINAPI VirtualAlloc(LPVOID addr, SIZE_T size, DWORD type, DWORD prot)
{
    (void)prot;
    if (!size) {
        SETERR(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    u32 a = (u32)addr & ~0xFFFu;
    if (a) {
        struct region *g = region_of(a);
        if (g) {                        /* inside a reservation */
            if (size > g->base + g->size - a) {
                SETERR(ERROR_INVALID_ADDRESS);
                return NULL;
            }
            if ((type & MEM_COMMIT) && !k32_commit(a, (u32)addr - a + size, 1)) {
                SETERR(ERROR_NOT_ENOUGH_MEMORY);
                return NULL;
            }
            if (type & MEM_COMMIT)
                return (LPVOID)((type & MEM_RESERVE) ? a : (u32)addr);
            return (LPVOID)a;
        }
        if (!(type & MEM_RESERVE) && !(type & MEM_COMMIT)) {
            SETERR(ERROR_INVALID_PARAMETER);
            return NULL;
        }
        a = (u32)addr & ~0xFFFFu;       /* reservations are 64 KiB aligned */
    }
    struct region *g = NULL;
    for (u32 i = 0; i < rg_top && !g; i++)
        if (!regions[i].size)
            g = &regions[i];
    if (!g && tab_grow(&rg_tab, rg_top + 1))
        g = &regions[rg_top++];
    if (!g) {
        SETERR(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    u32 len = ((u32)addr - a + size + 0xFFF) & ~0xFFFu;
    /* a reservation alone takes address space; its pages get memory as
     * they are committed (they can be touched before that, as before, but
     * only committed ones are sure to find memory) */
    u32 h, b = va_block(a, len, type, &h);
    if (b & 0xFFFF) {
        /* Windows starts every reservation on a 64 KiB boundary, and
         * programs' own heaps count on it (Windows Installer's MSI.DLL
         * finds a block's header by masking an address): take a block
         * 60 KiB larger to learn where a free aligned range is, then
         * that range */
        dpmi_free(h);
        b = va_block(0, len + 0xF000, 0, &h);
        if (b) {
            dpmi_free(h);
            b = va_block((b + 0xFFFF) & ~0xFFFFu, len, type, &h);
        }
    }
    if (!b) {
        SETERR(a ? ERROR_INVALID_ADDRESS : ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    g->base = b;
    g->size = len;
    g->handle = h;
    g->owner = cur;
    return (LPVOID)b;
}

EXPORT BOOL WINAPI VirtualFree(LPVOID addr, SIZE_T size, DWORD type)
{
    struct region *g = region_of((u32)addr);
    if (!g) {
        SETERR(ERROR_INVALID_ADDRESS);
        return FALSE;
    }
    if (type & MEM_RELEASE) {
        dpmi_free(g->handle);
        g->size = 0;
    } else if (type & MEM_DECOMMIT) {   /* the pages give their memory back */
        u32 a = (u32)addr & ~0xFFFu;
        if (!size && a == g->base)
            size = g->size;
        if (size > g->base + g->size - a) {
            SETERR(ERROR_INVALID_PARAMETER);
            return FALSE;
        }
        k32_commit(a, (u32)addr - a + size, 0);
    }
    return TRUE;
}

EXPORT BOOL WINAPI VirtualProtect(LPVOID a, SIZE_T n, DWORD prot, PDWORD old)
{
    (void)a; (void)n; (void)prot;
    if (old)
        *old = PAGE_EXECUTE_READWRITE;
    return TRUE;
}

EXPORT SIZE_T WINAPI VirtualQuery(LPCVOID a, PMEMORY_BASIC_INFORMATION mi, SIZE_T len)
{
    if (len < sizeof *mi)
        return 0;
    memset(mi, 0, sizeof *mi);
    u32 p = (u32)a & ~0xFFFu;
    mi->BaseAddress = (PVOID)p;
    struct region *g = region_of(p);
    struct module *m = NULL;
    for (struct module *x = mod_first(); x; x = mod_next(x))
        if (p >= x->base && p < x->base + x->size)
            m = x;
    if (g || m) {
        u32 b = g ? g->base : m->base, s = g ? g->size : m->size;
        mi->AllocationBase = (PVOID)b;
        mi->RegionSize = b + s - p;
        mi->State = MEM_COMMIT;
        mi->Protect = mi->AllocationProtect = PAGE_EXECUTE_READWRITE;
        mi->Type = m ? MEM_IMAGE : MEM_PRIVATE;
    } else {
        mi->RegionSize = 0x1000;
        mi->State = MEM_FREE;
        mi->Protect = PAGE_NOACCESS;
    }
    return sizeof *mi;
}

/* Heaps: a list of arenas, each a list of blocks with a 16-byte header.
 *
 * An arena is address space (dpmi_reserve); memory is committed to it as
 * blocks are handed out, so a heap costs what the program uses of it and
 * not the megabyte of the arena. Headers and the bodies of used blocks
 * are always committed. A free block's `used` is BLK_FREE plus how many
 * bytes at the start of its body are committed. */
struct blk { u32 size; u32 used; struct blk *next, *prev; };  /* size without header */
struct heap {                       /* at the start of a page of its own */
    u32 magic, flags;
    struct blk *first;
    u32 handle;                     /* of this page */
    u32 narenas, arenas[];          /* the arenas' handles, for HeapDestroy */
};
#define HEAP_ARENAS ((0x1000 - sizeof(struct heap)) / sizeof(u32))
#define HEAP_MAGIC 0x50414548u
#define ARENA (1u << 20)
#define BLK_FREE 0x80000000u
#define ARENA_FIRST 0x4000u         /* committed with a new arena */
#define ARENA_STEP 0x10000u         /* and at least this much more when it runs out */
#define blk_free(b) (((b)->used & BLK_FREE) != 0)
#define blk_have(b) ((b)->used & ~BLK_FREE)

/* HEAP_SHARED_: in the shared arena, for every process */
static u32 heap_mem(u32 flags, u32 len, u32 *h, int reserve)
{
    if (flags & HEAP_SHARED_)
        return (u32)shared_alloc_as(len, h, reserve);
    return reserve ? dpmi_reserve(0, len, h) : dpmi_alloc(0, len, h);
}

static struct blk *arena_new(struct heap *hp, u32 need)
{
    u32 len = need + sizeof(struct blk) * 2 > ARENA ? (need + sizeof(struct blk) * 2 + 0xFFFF) & ~0xFFFFu : ARENA;
    if (hp->narenas >= HEAP_ARENAS)
        return NULL;
    u32 h, a = heap_mem(hp->flags, len, &h, 1);
    if (!a)
        return NULL;
    /* committed at once: what the request that made the arena needs, so
     * that an arena no memory can back does not stay behind */
    u32 have = (need + sizeof(struct blk) * 2 + 0xFFF) & ~0xFFFu;
    if (have < ARENA_FIRST)
        have = ARENA_FIRST;
    if (have > len || !k32_have_vendor())
        have = len;
    if (!k32_commit(a, have, 1)) {
        dpmi_free(h);
        return NULL;
    }
    hp->arenas[hp->narenas++] = h;
    struct blk *b = (struct blk *)a;
    b->size = len - sizeof *b;
    b->used = BLK_FREE | (have - sizeof *b);
    b->prev = NULL;
    b->next = hp->first;          /* arenas are not merged with each other */
    if (hp->first)
        hp->first->prev = b;
    hp->first = b;
    return b;
}

static struct heap *heap_of(HANDLE h)
{
    struct heap *hp = (struct heap *)h;
    if (!hp || hp->magic != HEAP_MAGIC) {
        SETERR(ERROR_INVALID_HANDLE);
        return NULL;
    }
    return hp;
}

EXPORT HANDLE WINAPI HeapCreate(DWORD flags, SIZE_T init, SIZE_T max)
{
    (void)init; (void)max;
    u32 h, a = heap_mem(flags, 0x1000, &h, 0);
    if (!a) {
        SETERR(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    struct heap *hp = (struct heap *)a;
    hp->magic = HEAP_MAGIC;
    hp->flags = flags;
    hp->first = NULL;
    hp->handle = h;
    hp->narenas = 0;
    return (HANDLE)hp;
}

EXPORT BOOL WINAPI HeapDestroy(HANDLE h)
{
    struct heap *hp = heap_of(h);
    if (!hp)
        return FALSE;
    if (hp == (struct heap *)proc_heap || (hp->flags & HEAP_SHARED_)) {
        SETERR(ERROR_INVALID_HANDLE);   /* the process's own heap and the system's stay */
        return FALSE;
    }
    hp->magic = 0;
    for (u32 i = 0; i < hp->narenas; i++)
        dpmi_free(hp->arenas[i]);
    dpmi_free(hp->handle);
    return TRUE;
}

/* made on first use, so that the program's image base is still free
 * when KERNEL32 maps the program */
EXPORT HANDLE WINAPI GetProcessHeap(void)
{
    if (!proc_heap)
        proc_heap = HeapCreate(0, 0, 0);
    return (HANDLE)proc_heap;
}

/* win98rw: the heap of our system DLLs (USER32, GDI32): windows, DCs and
 * bitmaps are seen by every process */
EXPORT HANDLE WINAPI W98RW_SharedHeap(void)
{
    static HANDLE h;
    if (!h)
        h = HeapCreate(HEAP_SHARED_, 0, 0);
    return h;
}

static struct blk *blk_of(LPCVOID p) { return p ? (struct blk *)p - 1 : NULL; }

#ifdef K32_HEAPCHECK
/* debugging (docs/TESTING.md, "Heap damage"): every block has at least
 * 16 bytes of slack after what was asked, filled with FDh but for the
 * last 4 (the caller); a freed block's body is FEh after the freeing and
 * the allocating caller; heap calls check the links and guards (and every
 * 32nd the freed bodies), and the first damage found is logged */
static int hc_told;
static void hc_fill(struct blk *b, u32 caller)
{
    u8 *p = (u8 *)(b + 1);
    for (u32 i = b->used; i + 4 < b->size; i++)
        p[i] = 0xFD;
    *(u32 *)(p + b->size - 4) = caller;
}
static void hc_bad(struct heap *hp, struct blk *b, const char *what, u32 caller)
{
    if (hc_told++)
        return;
    u32 made = !((u32)b & 15) && b->size >= 16 && b->size < 0x10000000 ? *(u32 *)((u8 *)(b + 1) + b->size - 4) : 0;
    klog("heapcheck: heap %x block %x (size %x used %x next %x prev %x, made at %x): %s; found at call from %x\n",
         (u32)hp, (u32)b, b->size, b->used, (u32)b->next, (u32)b->prev, made, what, caller);
    const u32 *w = (const u32 *)b - 8;
    klog("heapcheck: before: %x %x %x %x %x %x %x %x\n", w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7]);
}
/* a free block's body: the freeing caller, the allocating one, then FEh
 * (or 0: memory committed since) up to what is committed */
static int hc_free_ok(const struct blk *b)
{
    const u8 *p = (const u8 *)(b + 1);
    u32 have = blk_have(b);
    for (u32 i = 8; i < have; i++)
        if (p[i] != 0xFE && p[i] != 0)
            return (int)i;
    return 0;
}
static u32 hc_calls;
static void hc_check(struct heap *hp, u32 caller)
{
    if (hc_told)
        return;
    int frees = !(++hc_calls & 31);
    u32 steps = 0;
    for (struct blk *b = hp->first, *pv = NULL; b; pv = b, b = b->next) {
        if (++steps > 1000000) { hc_bad(hp, b, "list loops", caller); return; }
        if (((u32)b & 15) || b->prev != pv || ((u32)b->next & 15)) { hc_bad(hp, b, "links", caller); return; }
        if (b->next && (u32)b->next < (u32)b && b->next->prev != b) { hc_bad(hp, b, "next's prev", caller); return; }
        if (blk_free(b)) {
            int at = frees && blk_have(b) > 8 ? hc_free_ok(b) : 0;
            if (at) {
                klog("heapcheck: freed block %x written at +%x after it was freed (by %x; made at %x)\n",
                     (u32)b, at, *(u32 *)(b + 1), *((u32 *)(b + 1) + 1));
                hc_bad(hp, b, "use after free", caller);
                return;
            }
            continue;
        }
        if (b->used > b->size || b->size - b->used < 16) { hc_bad(hp, b, "used/size", caller); return; }
        const u8 *p = (const u8 *)(b + 1);
        for (u32 i = b->used; i + 4 < b->size; i++)
            if (p[i] != 0xFD) {
                hc_bad(hp, b, "written past its end", caller);
                return;
            }
    }
}
#endif

EXPORT LPVOID WINAPI HeapAlloc(HANDLE h, DWORD flags, SIZE_T n)
{
#ifdef K32_HEAPCHECK
    struct heap *hcp = heap_of(h);
    if (!hcp)
        return NULL;
    hc_check(hcp, (u32)__builtin_return_address(0));
    void *heap_alloc(struct heap *hp, DWORD flags, SIZE_T n, SIZE_T ask);
    u8 *r = heap_alloc(hcp, flags, n + 20, n);
    if (r) {
        struct blk *b = blk_of(r);
        b->used = n ? n : 1;
        hc_fill(b, (u32)__builtin_return_address(0));
    }
    return r;
}
void *heap_alloc(struct heap *hp, DWORD flags, SIZE_T n, SIZE_T ask)
{
    (void)ask;
#else
    struct heap *hp = heap_of(h);
    if (!hp)
        return NULL;
#endif
    u32 need = (n + 15) & ~15u;
    if (!need)
        need = 16;
    if (n >= BLK_FREE) {
        SETERR(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    u32 steps = 0;
    for (int pass = 0; pass < 2; pass++) {
        for (struct blk *b = hp->first; b; b = b->next) {
            /* a block list that loops (a program wrote over a header):
             * say so and fail, rather than spin in here for ever */
            if (++steps == 2000000) {
                klog("HeapAlloc: heap %x (%s) is damaged: its block list loops at %x\n", (u32)hp,
                    hp == (struct heap *)proc_heap ? "process" : (hp->flags & HEAP_SHARED_) ? "shared" : "own",
                    (u32)b);
                break;
            }
            if (!blk_free(b) || b->size < need)
                continue;
            int split = b->size >= need + sizeof *b + 32;
            /* what must be committed: the body, or the part handed out
             * and the header of the rest */
            u32 have = blk_have(b), want = split ? need + sizeof *b : b->size;
            if (want > have) {
                u32 to = (want + ARENA_STEP - 1) & ~(ARENA_STEP - 1);
                if (to > b->size)
                    to = b->size;
                if (!k32_commit((u32)(b + 1) + have, to - have, 1)) {
                    to = want;          /* no room to grow ahead: just this block */
                    if (!k32_commit((u32)(b + 1) + have, to - have, 1))
                        continue;       /* no memory: another block may have some */
                }
                have = to;
            }
            if (split) {
                struct blk *r = (struct blk *)((u8 *)(b + 1) + need);
                r->size = b->size - need - sizeof *b;
                r->used = BLK_FREE | (have - need - sizeof *b);
                r->next = b->next;
                r->prev = b;
                if (b->next)
                    b->next->prev = r;
                b->next = r;
                b->size = need;
            }
            b->used = n ? n : 1;
            if (flags & HEAP_ZERO_MEMORY)
                memset(b + 1, 0, b->size);
            return b + 1;
        }
        if (pass || steps >= 2000000 || !arena_new(hp, need))
            break;
    }
    {
        MEMORYSTATUS ms;
        GlobalMemoryStatus(&ms);
        dbg("HeapAlloc(%x) failed: %u KiB free\n", n, ms.dwAvailPhys >> 10);
    }
    SETERR(ERROR_NOT_ENOUGH_MEMORY);
    return NULL;
}


/* a block we handed out: blocks are 16-byte aligned and linked to aligned
 * neighbours. Programs pass other pointers (Windows fails the call, it
 * does not fault), and a freed block is not freed twice. */
static int heap_block(const struct blk *b)
{
    return !((u32)b & 15) && b->used && !blk_free(b) && !((u32)b->next & 15) && !((u32)b->prev & 15) &&
           (!b->next || b->next->prev == b) && (!b->prev || b->prev->next == b);
}

EXPORT BOOL WINAPI HeapFree(HANDLE h, DWORD flags, LPVOID p)
{
    (void)flags;
    if (!p)
        return TRUE;
    if (!heap_of(h))
        return FALSE;
    struct blk *b = blk_of(p);
    if (!heap_block(b)) {
        SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
#ifdef K32_HEAPCHECK
    hc_check(heap_of(h), (u32)__builtin_return_address(0));
    {
        u8 *bp = (u8 *)(b + 1);
        u32 made = *(u32 *)(bp + b->size - 4);
        memset(bp, 0xFE, b->size);
        ((u32 *)bp)[0] = (u32)__builtin_return_address(0);
        ((u32 *)bp)[1] = made;
    }
#endif
    b->used = BLK_FREE | b->size;       /* its body stays committed */
    /* merge with free neighbours that are adjacent in memory */
    if (b->next && blk_free(b->next) && (u8 *)(b + 1) + b->size == (u8 *)b->next) {
        struct blk *n = b->next;
        b->used += sizeof *n + blk_have(n);
        b->size += n->size + sizeof *n;
        b->next = n->next;
        if (n->next)
            n->next->prev = b;
#ifdef K32_HEAPCHECK
        {
            u32 nh = blk_have(n);
            memset(n, 0xFE, sizeof *n + (nh >= 8 ? 8 : 0));    /* its header and notes */
        }
#endif
    }
    if (b->prev && blk_free(b->prev) && (u8 *)(b->prev + 1) + b->prev->size == (u8 *)b) {
        struct blk *pv = b->prev;
        if (blk_have(pv) == pv->size)
            pv->used += sizeof *b + blk_have(b);
        pv->size += b->size + sizeof *b;
        pv->next = b->next;
        if (b->next)
            b->next->prev = pv;
#ifdef K32_HEAPCHECK
        memset((u8 *)b, 0xFE, sizeof *b + 8);
#endif
    }
    return TRUE;
}

EXPORT SIZE_T WINAPI HeapSize(HANDLE h, DWORD flags, LPCVOID p)
{
    (void)h; (void)flags;
    struct blk *b = blk_of(p);
    return b ? b->used : (SIZE_T)-1;
}

EXPORT LPVOID WINAPI HeapReAlloc(HANDLE h, DWORD flags, LPVOID p, SIZE_T n)
{
    if (!p)
        return HeapAlloc(h, flags, n);
    struct blk *b = blk_of(p);
    u32 old = b->used;
#ifdef K32_HEAPCHECK
    hc_check(heap_of(h), (u32)__builtin_return_address(0));
    if (n + 20 <= b->size) {
        if ((flags & HEAP_ZERO_MEMORY) && n > old)
            memset((u8 *)p + old, 0, n - old);
        b->used = n ? n : 1;
        hc_fill(b, (u32)__builtin_return_address(0));
        return p;
    }
    if (0) {
#else
    if (n <= b->size) {
#endif
        if ((flags & HEAP_ZERO_MEMORY) && n > old)
            memset((u8 *)p + old, 0, n - old);
        b->used = n ? n : 1;
        return p;
    }
    if (flags & HEAP_REALLOC_IN_PLACE_ONLY) {
        SETERR(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    void *q = HeapAlloc(h, flags, n);
    if (!q)
        return NULL;
    memcpy(q, p, old);
    HeapFree(h, 0, p);
    return q;
}

EXPORT BOOL WINAPI HeapValidate(HANDLE h, DWORD f, LPCVOID p) { (void)f; (void)p; return heap_of(h) != NULL; }
EXPORT SIZE_T WINAPI HeapCompact(HANDLE h, DWORD f) { (void)h; (void)f; return 0x100000; }

EXPORT HGLOBAL WINAPI GlobalAlloc(UINT f, SIZE_T n) { return HeapAlloc(GetProcessHeap(), (f & GMEM_ZEROINIT) ? HEAP_ZERO_MEMORY : 0, n); }
EXPORT HGLOBAL WINAPI GlobalFree(HGLOBAL p) { return HeapFree(GetProcessHeap(), 0, p) ? NULL : p; }
EXPORT LPVOID WINAPI GlobalLock(HGLOBAL p) { return p; }
EXPORT BOOL WINAPI GlobalUnlock(HGLOBAL p) { (void)p; return TRUE; }
EXPORT SIZE_T WINAPI GlobalSize(HGLOBAL p) { return HeapSize(GetProcessHeap(), 0, p); }
/* GMEM_MODIFY / LMEM_MODIFY change the flags only: the block stays */
EXPORT HGLOBAL WINAPI GlobalReAlloc(HGLOBAL p, SIZE_T n, UINT f) { if (f & GMEM_MODIFY) return p; return HeapReAlloc(GetProcessHeap(), (f & GMEM_ZEROINIT) ? HEAP_ZERO_MEMORY : 0, p, n); }
EXPORT HLOCAL WINAPI LocalAlloc(UINT f, SIZE_T n) { return HeapAlloc(GetProcessHeap(), (f & LMEM_ZEROINIT) ? HEAP_ZERO_MEMORY : 0, n); }
EXPORT HLOCAL WINAPI LocalFree(HLOCAL p) { return HeapFree(GetProcessHeap(), 0, p) ? NULL : p; }
EXPORT LPVOID WINAPI LocalLock(HLOCAL p) { return p; }
EXPORT BOOL WINAPI LocalUnlock(HLOCAL p) { (void)p; return TRUE; }
EXPORT SIZE_T WINAPI LocalSize(HLOCAL p) { return HeapSize(GetProcessHeap(), 0, p); }
EXPORT HLOCAL WINAPI LocalReAlloc(HLOCAL p, SIZE_T n, UINT f) { if (f & LMEM_MODIFY) return p; return HeapReAlloc(GetProcessHeap(), (f & LMEM_ZEROINIT) ? HEAP_ZERO_MEMORY : 0, p, n); }

EXPORT VOID WINAPI GlobalMemoryStatus(LPMEMORYSTATUS ms)
{
    u8 info[48];
    memset(info, 0xFF, sizeof info);
    __asm__ volatile("int $0x31" :: "a"(0x0500), "D"(info) : "memory", "cc");
    /* free physical memory (0x14: pages that hold nothing now, as Windows
     * counts it; 0: what can still be allocated, less where memory is
     * promised to untouched pages, or an older host without 0x14) */
    u32 freeb = *(u32 *)(info + 0x14) != 0xFFFFFFFFu ? *(u32 *)(info + 0x14) * 4096 : *(u32 *)info;
    u32 total = *(u32 *)(info + 0x18) * 4096;
    ms->dwLength = sizeof *ms;
    ms->dwTotalPhys = total;
    ms->dwAvailPhys = freeb;
    ms->dwMemoryLoad = total ? 100 - (u32)((u64)freeb * 100 / total) : 0;
    /* the swap file (0x20: its pages, 0x24: ours, the free ones; FFFFFFFFh
     * from a host without one). As Windows 98 counts it, the page file is
     * the memory a program can have: the free memory and the file's room */
    u32 swt = *(u32 *)(info + 0x20), swf = *(u32 *)(info + 0x24);
    if (swt == 0xFFFFFFFFu || swf == 0xFFFFFFFFu)
        swt = swf = 0;
    ms->dwTotalPageFile = total + swt * 4096;
    ms->dwAvailPageFile = freeb + swf * 4096;
    ms->dwTotalVirtual = 0x7FC00000;
    ms->dwAvailVirtual = freeb;
}

/* ------------------------------------------------------ process, modules */

EXPORT LPSTR WINAPI GetCommandLineA(void) { return cur->cmdline; }

EXPORT DECLSPEC_NORETURN VOID WINAPI ExitProcess(UINT code)
{
    /* DLL_PROCESS_DETACH, the process's own DLLs in the reverse order of
     * their attach, as Windows does: a DLL is attached after the DLLs it
     * imports, so it is detached while they still work (MechWarrior 2's
     * MW2SHELL.DLL frees memory into its MSVCRT.DLL's heap). Loaded is not
     * attached: the module list is in load order, and a DLL is loaded
     * before its imports. The shared ones (attached once, by whoever
     * loaded them first) only when the first process ends, with all */
    for (;;) {
        struct module *last = NULL;
        for (struct module *m = cur->mods; m; m = m->next)
            if (m->is_dll && m->entry && m->attached && (!last || m->attach_seq > last->attach_seq))
                last = m;
        if (!last)
            break;
        last->attached = 0;
        ((BOOL (WINAPI *)(HINSTANCE, DWORD, LPVOID))last->entry)((HINSTANCE)last->base, DLL_PROCESS_DETACH, (LPVOID)1);
    }
    if (cur != procs)
        proc_exit(code);
    for (struct module *m = shared_mods; m; m = m->next)
        if (m->is_dll && m->entry && m != k32_mod && m->attached)
            ((BOOL (WINAPI *)(HINSTANCE, DWORD, LPVOID))m->entry)((HINSTANCE)m->base, DLL_PROCESS_DETACH, (LPVOID)1);
    con_exit();
    k32_exit_to_dos(code & 0xFF);
}

/* ------------------------------------------------ Toolhelp32 snapshots */

/* A snapshot remembers what it was asked for and walks the live tables
 * by position (our choice: the process and module tables are small and
 * a program walks them right after taking the snapshot). Processes are
 * the running Win32 ones; modules those of the one asked for (0: this
 * one), its own first, then the shared DLLs. Threads are those of every
 * process; the heap list has each process's one heap, whose blocks are
 * not listed (Heap32First finds none). */
#define MAX_SNAPS 8
static struct snap { u8 used; DWORD flags, pid; u32 pi, mi, ti, hi; } snaps[MAX_SNAPS];

static void snap_free(u32 i)
{
    if (i < MAX_SNAPS)
        snaps[i].used = 0;
}

static struct snap *snap_get(HANDLE h)
{
    struct hobj *o = h_get(h, H_FILE);
    if (!o || o->code < SNAP || o->code - SNAP >= MAX_SNAPS) {
        SETERR(ERROR_INVALID_HANDLE);
        return NULL;
    }
    return &snaps[o->code - SNAP];
}

EXPORT HANDLE WINAPI CreateToolhelp32Snapshot(DWORD flags, DWORD pid)
{
    for (u32 i = 0; i < MAX_SNAPS; i++)
        if (!snaps[i].used) {
            HANDLE h = h_new(H_FILE, 0);
            if (h == INVALID_HANDLE_VALUE)
                break;
            handles[(u32)h / 4].code = SNAP + i;
            snaps[i].used = 1;
            snaps[i].flags = flags;
            snaps[i].pid = pid ? pid : cur->pid;
            snaps[i].pi = snaps[i].mi = snaps[i].ti = snaps[i].hi = 0;
            return h;
        }
    SETERR(ERROR_NOT_ENOUGH_MEMORY);
    return INVALID_HANDLE_VALUE;
}

static BOOL proc_entry(HANDLE h, LPPROCESSENTRY32 e, int first)
{
    struct snap *sn = snap_get(h);
    if (!sn || !e || e->dwSize < sizeof *e - MAX_PATH)
        return FALSE;
    if (!(sn->flags & TH32CS_SNAPPROCESS))
        goto none;
    if (first)
        sn->pi = 0;
    while (sn->pi < proc_tab.cap) {
        struct proc *p = &procs[sn->pi++];
        if (p->state != P_RUN)
            continue;
        DWORD size = e->dwSize;
        memset(e, 0, size);
        e->dwSize = size;
        e->cntUsage = 1;
        e->th32ProcessID = p->pid;
        e->cntThreads = 1;
        e->pcPriClassBase = 8;
        const char *path = p->path[0] ? p->path : p->exe ? p->exe->path : "";
        if (size >= sizeof *e)
            lstrcpynA(e->szExeFile, path, MAX_PATH);
        return TRUE;
    }
none:
    SETERR(ERROR_NO_MORE_FILES);
    return FALSE;
}

EXPORT BOOL WINAPI Process32First(HANDLE h, LPPROCESSENTRY32 e) { return proc_entry(h, e, 1); }
EXPORT BOOL WINAPI Process32Next(HANDLE h, LPPROCESSENTRY32 e) { return proc_entry(h, e, 0); }

/* the n-th module of p: its own, then the shared DLLs it uses */
static struct module *nth_module(struct proc *p, u32 n)
{
    if (p == cur) {
        struct module *m = mod_first();
        while (m && n--)
            m = mod_next(m);
        return m;
    }
    for (struct module *m = p->mods; m; m = m->next)
        if (!n--)
            return m;
    return n < p->nuses ? p->uses[n] : NULL;
}

static BOOL mod_entry(HANDLE h, LPMODULEENTRY32 e, int first)
{
    struct snap *sn = snap_get(h);
    if (!sn || !e || e->dwSize < sizeof *e)
        return FALSE;
    struct proc *p = NULL;
    for (u32 i = 0; i < proc_tab.cap; i++)
        if (procs[i].state == P_RUN && procs[i].pid == sn->pid)
            p = &procs[i];
    if (first)
        sn->mi = 0;
    struct module *m = p && (sn->flags & TH32CS_SNAPMODULE) ? nth_module(p, sn->mi) : NULL;
    if (!m) {
        SETERR(ERROR_NO_MORE_FILES);
        return FALSE;
    }
    sn->mi++;
    DWORD size = e->dwSize;
    memset(e, 0, size);
    e->dwSize = size;
    e->th32ModuleID = 1;
    e->th32ProcessID = sn->pid;
    e->GlblcntUsage = e->ProccntUsage = m->refs > 0 ? (DWORD)m->refs : 1;
    e->modBaseAddr = (BYTE *)m->base;
    e->modBaseSize = m->size;
    e->hModule = (HMODULE)m->base;
    lstrcpynA(e->szModule, m->name ? m->name : m->path, sizeof e->szModule);
    lstrcpynA(e->szExePath, m->path, sizeof e->szExePath);
    return TRUE;
}

EXPORT BOOL WINAPI Module32First(HANDLE h, LPMODULEENTRY32 e) { return mod_entry(h, e, 1); }
EXPORT BOOL WINAPI Module32Next(HANDLE h, LPMODULEENTRY32 e) { return mod_entry(h, e, 0); }

static BOOL thread_entry(HANDLE h, LPTHREADENTRY32 e, int first)
{
    struct snap *sn = snap_get(h);
    if (!sn || !e || e->dwSize < sizeof *e)
        return FALSE;
    if (first)
        sn->ti = 0;
    while ((sn->flags & TH32CS_SNAPTHREAD) && sn->ti < threads_top) {
        struct thread *t = &threads[sn->ti++];
        if (t->state != T_RUN || !t->proc)
            continue;
        DWORD size = e->dwSize;
        memset(e, 0, size);
        e->dwSize = size;
        e->cntUsage = 1;
        e->th32ThreadID = t->tid;
        e->th32OwnerProcessID = t->proc->pid;
        e->tpBasePri = 8;
        e->tpDeltaPri = t->priority;
        return TRUE;
    }
    SETERR(ERROR_NO_MORE_FILES);
    return FALSE;
}

EXPORT BOOL WINAPI Thread32First(HANDLE h, LPTHREADENTRY32 e) { return thread_entry(h, e, 1); }
EXPORT BOOL WINAPI Thread32Next(HANDLE h, LPTHREADENTRY32 e) { return thread_entry(h, e, 0); }

static BOOL heaplist_entry(HANDLE h, LPHEAPLIST32 e, int first)
{
    struct snap *sn = snap_get(h);
    if (!sn || !e || e->dwSize < sizeof *e)
        return FALSE;
    if (first)
        sn->hi = 0;
    if ((sn->flags & TH32CS_SNAPHEAPLIST) && sn->hi == 0) {
        struct proc *p = NULL;
        for (u32 i = 0; i < proc_tab.cap; i++)
            if (procs[i].state == P_RUN && procs[i].pid == sn->pid)
                p = &procs[i];
        if (p && p->heap) {
            sn->hi++;
            e->th32ProcessID = sn->pid;
            e->th32HeapID = (ULONG_PTR)p->heap;
            e->dwFlags = HF32_DEFAULT;
            return TRUE;
        }
    }
    SETERR(ERROR_NO_MORE_FILES);
    return FALSE;
}

EXPORT BOOL WINAPI Heap32ListFirst(HANDLE h, LPHEAPLIST32 e) { return heaplist_entry(h, e, 1); }
EXPORT BOOL WINAPI Heap32ListNext(HANDLE h, LPHEAPLIST32 e) { return heaplist_entry(h, e, 0); }
EXPORT BOOL WINAPI Heap32First(LPHEAPENTRY32 e, DWORD pid, ULONG_PTR id)
{
    (void)e; (void)pid; (void)id;
    SETERR(ERROR_NO_MORE_FILES);
    return FALSE;
}
EXPORT BOOL WINAPI Heap32Next(LPHEAPENTRY32 e)
{
    (void)e;
    SETERR(ERROR_NO_MORE_FILES);
    return FALSE;
}

EXPORT BOOL WINAPI Toolhelp32ReadProcessMemory(DWORD pid, LPCVOID base, LPVOID buf, SIZE_T n, SIZE_T *got)
{
    HANDLE p = pid && pid != GetCurrentProcessId() ? OpenProcess(PROCESS_VM_READ, FALSE, pid) : GetCurrentProcess();
    if (!p)
        return FALSE;
    BOOL ok = ReadProcessMemory(p, base, buf, n, got);
    if (p != GetCurrentProcess())
        CloseHandle(p);
    return ok;
}

struct proc *proc_of(HANDLE h)
{
    u32 i = (u32)h / 4;
    if ((u32)h & 3 || i >= h_cap || handles[i].type != H_PROC || !handles[i].dos)
        return NULL;
    return &procs[handles[i].dos - 1];
}

EXPORT BOOL WINAPI TerminateProcess(HANDLE p, UINT code)
{
    if (p == GetCurrentProcess())
        proc_exit(code);
    struct proc *q = proc_of(p);
    if (!q) {
        SETERR(ERROR_INVALID_HANDLE);
        return FALSE;
    }
    proc_kill(q, code);
    return TRUE;
}

EXPORT HANDLE WINAPI GetCurrentProcess(void) { return (HANDLE)0x7FFFFFFF; }

EXPORT DWORD WINAPI GetCurrentProcessId(void) { return cur->pid; }

/* A handle to a running Win32 process, found by its id (the shell's and
 * installers' way to wait for a program another one started) */
EXPORT HANDLE WINAPI OpenProcess(DWORD access, BOOL inherit, DWORD pid)
{
    (void)access; (void)inherit;
    for (u32 i = 0; i < proc_tab.cap; i++)
        if (procs[i].state == P_RUN && procs[i].pid == pid) {
            HANDLE h = h_new(H_PROC, (u16)(i + 1));
            if (h == INVALID_HANDLE_VALUE) {
                SETERR(ERROR_TOO_MANY_OPEN_FILES);
                return NULL;
            }
            procs[i].refs++;
            return h;
        }
    SETERR(ERROR_INVALID_PARAMETER);
    return NULL;
}

/* Only the process's own memory: the others' address spaces are not
 * mapped while it runs */
static BOOL own_memory(HANDLE p, LPVOID to, LPCVOID from, SIZE_T n, SIZE_T *done)
{
    if (done)
        *done = 0;
    if (p != GetCurrentProcess() && proc_of(p) != cur) {
        SETERR(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    if (n && k32_probe_copy(to, from, n)) {
        SETERR(ERROR_NOACCESS);         /* Windows 98's answer: ERROR_NOACCESS (998) */
        return FALSE;
    }
    if (done)
        *done = n;
    return TRUE;
}

EXPORT BOOL WINAPI ReadProcessMemory(HANDLE p, LPCVOID addr, LPVOID buf, SIZE_T n, SIZE_T *done)
{
    return own_memory(p, buf, addr, n, done);
}

EXPORT BOOL WINAPI WriteProcessMemory(HANDLE p, LPVOID addr, LPCVOID buf, SIZE_T n, SIZE_T *done)
{
    return own_memory(p, addr, buf, n, done);
}


/* win98rw, for USER32's WaitForInputIdle: the id of the running process
 * behind a handle, 0 if it has ended or is no Win32 process */
EXPORT DWORD WINAPI W98RW_ProcessId(HANDLE p)
{
    if (p == GetCurrentProcess())
        return cur->pid;
    struct proc *q = h_get(p, H_PROC) ? proc_of(p) : NULL;
    return q && q->state == P_RUN ? q->pid : 0;
}

/* win98rw, for USER32's foreground lock: the process that started
 * running process pid, 0 if none or pid has ended */
EXPORT DWORD WINAPI W98RW_ProcessParent(DWORD pid)
{
    for (u32 i = 0; i < proc_tab.cap; i++)
        if (procs[i].state == P_RUN && procs[i].pid == pid)
            return procs[i].parent;
    return 0;
}

EXPORT BOOL WINAPI GetExitCodeProcess(HANDLE p, LPDWORD c)
{
    if (p == GetCurrentProcess()) {
        *c = STILL_ACTIVE;
        return TRUE;
    }
    struct hobj *o = h_get(p, H_PROC);
    if (!o)
        return FALSE;
    struct proc *q = proc_of(p);
    *c = !q ? o->code : q->state == P_RUN ? STILL_ACTIVE : q->exit_code;
    return TRUE;
}

EXPORT HMODULE WINAPI GetModuleHandleA(LPCSTR name)
{
    if (!name)
        return (HMODULE)exe_mod->base;
    struct module *m = mod_by_name(name);
    if (!m) {
        SETERR(ERROR_MOD_NOT_FOUND);
        return NULL;
    }
    return (HMODULE)m->base;
}

EXPORT DWORD WINAPI GetModuleFileNameA(HMODULE h, LPSTR buf, DWORD n)
{
    struct module *m = h ? mod_by_base((u32)h) : exe_mod;
    if (!m || !n)
        return 0;
    u32 l = strlen(m->path);
    if (l >= n)
        l = n - 1;
    memcpy(buf, m->path, l);
    buf[l] = 0;
    return l;
}

EXPORT HMODULE WINAPI GetModuleHandleW(LPCWSTR name)
{
    char n[128];
    if (!name)
        return GetModuleHandleA(NULL);
    u32 i = 0;
    for (; name[i] && i < sizeof n - 1; i++)
        n[i] = name[i] < 128 ? (char)name[i] : '?';
    n[i] = 0;
    return GetModuleHandleA(n);
}

EXPORT HMODULE WINAPI LoadLibraryA(LPCSTR name)
{
    DWORD err = 0;
    /* one thread of a process at a time: a DllMain can be preempted, and
     * a load that fails takes back what it loaded */
    EnterCriticalSection(&cur->loader);
    u8 was = cur->static_load;
    cur->static_load = 0;              /* a DllMain's own LoadLibrary */
    struct module *m = name ? pe_load(name, &err) : NULL;
    cur->static_load = was;
    LeaveCriticalSection(&cur->loader);
    if (!m) {
        SETERR(err ? err : ERROR_MOD_NOT_FOUND);
        if (k32_trace_on())
            note("k32: LoadLibrary %s: error %u\r\n", name ? name : "", (unsigned)(err ? err : ERROR_MOD_NOT_FOUND));
        return NULL;
    }
    return (HMODULE)m->base;
}

EXPORT HMODULE WINAPI LoadLibraryExA(LPCSTR name, HANDLE f, DWORD flags) { (void)f; (void)flags; return LoadLibraryA(name); }

EXPORT BOOL WINAPI FreeLibrary(HMODULE h)
{
    struct module *m = mod_by_base((u32)h);
    if (!m)
        return FALSE;
    /* a DLL that only LoadLibrary holds goes when its last reference
     * does; the DLLs other modules import, and the shared system DLLs,
     * stay until the process ends */
    EnterCriticalSection(&cur->loader);
    if (!pe_unload(m) && m->refs > 1 && (m->shared || m->pinned))
        m->refs--;
    LeaveCriticalSection(&cur->loader);
    return TRUE;
}

EXPORT FARPROC WINAPI GetProcAddress(HMODULE h, LPCSTR name)
{
    struct module *m = mod_by_base((u32)h);
    u32 a = 0;
    if (m)
        a = (u32)name < 0x10000 ? pe_export(m, NULL, (u32)name) : pe_export(m, name, 0);
    if (!a) {
        SETERR(ERROR_PROC_NOT_FOUND);
        if (k32_trace_on()) {
            if ((u32)name < 0x10000)
                note("k32: GetProcAddress %s!#%u: not found\r\n", m ? m->name : "?", (unsigned)(u32)name);
            else
                note("k32: GetProcAddress %s!%s: not found\r\n", m ? m->name : "?", name);
        }
    }
    return (FARPROC)a;
}

EXPORT BOOL WINAPI DisableThreadLibraryCalls(HMODULE h) { (void)h; return TRUE; }

EXPORT VOID WINAPI GetStartupInfoA(LPSTARTUPINFOA si)
{
    memset(si, 0, sizeof *si);
    si->cb = sizeof *si;
    si->dwFlags = STARTF_USESTDHANDLES;
    si->wShowWindow = SW_SHOWNORMAL;
    si->hStdInput = std_h[0];
    si->hStdOutput = std_h[1];
    si->hStdError = std_h[2];
}

/* Windows 98 exports it too; its strings are left out (NULL) */
EXPORT VOID WINAPI GetStartupInfoW(LPSTARTUPINFOW si)
{
    STARTUPINFOA a;
    GetStartupInfoA(&a);
    memset(si, 0, sizeof *si);
    si->cb = sizeof *si;
    si->dwFlags = a.dwFlags;
    si->wShowWindow = a.wShowWindow;
    si->hStdInput = a.hStdInput;
    si->hStdOutput = a.hStdOutput;
    si->hStdError = a.hStdError;
}

EXPORT LPSTR WINAPI GetEnvironmentStrings(void) { return env_block; }
/* in mingw's headers GetEnvironmentStringsA is a macro for this one */
__asm__(".section .drectve\n .ascii \" -export:GetEnvironmentStringsA=GetEnvironmentStrings@0\"\n .text");
EXPORT BOOL WINAPI FreeEnvironmentStringsA(LPSTR p) { (void)p; return TRUE; }

EXPORT DWORD WINAPI GetEnvironmentVariableA(LPCSTR name, LPSTR buf, DWORD n)
{
    u32 l = strlen(name);
    for (char *e = env_block; *e; e += strlen(e) + 1) {
        u32 i = 0;
        while (i < l && e[i] && ((e[i] ^ name[i]) & 0xDF) == 0)
            i++;
        if (i == l && e[l] == '=') {
            const char *v = e + l + 1;
            u32 vl = strlen(v);
            if (vl + 1 > n)
                return vl + 1;
            memcpy(buf, v, vl + 1);
            return vl;
        }
    }
    /* a win98rw setting that is not SET: the registry's (docs/SETTINGS.md) */
    char rv[260];
    if (l > 6 && !cfg_strnicmp(name, "W98RW_", 6) && k32_setting(name + 6, rv, sizeof rv)) {
        u32 vl = strlen(rv);
        if (vl + 1 > n)
            return vl + 1;
        memcpy(buf, rv, vl + 1);
        return vl;
    }
    SETERR(ERROR_ENVVAR_NOT_FOUND);
    return 0;
}

/* %NAME% is replaced by the variable's value; a name that is not set is
 * left as it is. Returns the characters needed, with the 0. */
EXPORT DWORD WINAPI ExpandEnvironmentStringsA(LPCSTR src, LPSTR dst, DWORD n)
{
    DWORD k = 0;
#define PUT(c) do { if (k < n) dst[k] = (c); k++; } while (0)
    while (*src) {
        const char *e = src + 1;
        if (*src == '%')
            while (*e && *e != '%')
                e++;
        if (*src == '%' && *e == '%' && e > src + 1) {
            char name[256], val[1024];
            u32 l = (u32)(e - src - 1);
            if (l < sizeof name) {
                memcpy(name, src + 1, l);
                name[l] = 0;
                DWORD vl = GetEnvironmentVariableA(name, val, sizeof val);
                if (vl && vl < sizeof val) {
                    for (DWORD i = 0; i < vl; i++)
                        PUT(val[i]);
                    src = e + 1;
                    continue;
                }
            }
            for (const char *c = src; c <= e; c++)
                PUT(*c);
            src = e + 1;
            continue;
        }
        PUT(*src);
        src++;
    }
    PUT(0);
#undef PUT
    if (k > n && n)
        dst[n - 1] = 0;
    return k;
}

/* The variables start as DOS's block; the first change moves them to a
 * block of the process's own in the shared heap (a child is given a copy
 * of it), rebuilt on every change. */
EXPORT BOOL WINAPI SetEnvironmentVariableA(LPCSTR name, LPCSTR val)
{
    u32 l = name ? strlen(name) : 0, size = 2;
    if (!l) {
        SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    for (const char *e = env_block; *e; e += strlen(e) + 1)
        size += strlen(e) + 1;
    if (val)
        size += l + 1 + strlen(val) + 1;
    char *nb = HeapAlloc(W98RW_SharedHeap(), 0, size), *d = nb;
    if (!nb) {
        SETERR(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    for (const char *e = env_block; *e; e += strlen(e) + 1) {
        u32 i = 0, el = strlen(e);
        while (i < l && e[i] && ((e[i] ^ name[i]) & 0xDF) == 0)
            i++;
        if (i == l && e[l] == '=')
            continue;               /* the old value */
        memcpy(d, e, el + 1);
        d += el + 1;
    }
    if (val) {
        memcpy(d, name, l);
        d[l] = '=';
        strcpy_(d + l + 1, val);
        d += l + 1 + strlen(val) + 1;
    }
    d[0] = d[1] = 0;
    if (cur->env_own)
        HeapFree(W98RW_SharedHeap(), 0, cur->env);
    cur->env = nb;
    cur->env_own = 1;
    return TRUE;
}

/* ------------------------------------------------------------ errors, misc */

EXPORT DWORD WINAPI GetLastError(void) { return last_error; }
EXPORT VOID WINAPI SetLastError(DWORD e) { last_error = e; }
EXPORT UINT WINAPI SetErrorMode(UINT m) { UINT o = cur->error_mode; cur->error_mode = m; return o; }

EXPORT DWORD WINAPI GetVersion(void) { return 0xC0000A04; }   /* 4.10, Windows 9x */

EXPORT BOOL WINAPI GetVersionExA(LPOSVERSIONINFOA v)
{
    if (v->dwOSVersionInfoSize < sizeof(OSVERSIONINFOA))
        return FALSE;
    v->dwMajorVersion = 4;
    v->dwMinorVersion = 10;
    v->dwBuildNumber = 0x040A07CE;  /* 4.10.1998 */
    v->dwPlatformId = VER_PLATFORM_WIN32_WINDOWS;
    memset(v->szCSDVersion, 0, sizeof v->szCSDVersion);
    v->szCSDVersion[0] = ' ';
    return TRUE;
}

/* 1 ms steps from the kernel's clock (Windows 98 counts in 1 ms steps too) */
EXPORT DWORD WINAPI GetTickCount(void) { return k32_ms(); }

/* the PIT's input clock, as Windows 98 reports on PCs without a usable TSC */
EXPORT BOOL WINAPI QueryPerformanceFrequency(LARGE_INTEGER *f) { f->QuadPart = 1193182; return TRUE; }
EXPORT BOOL WINAPI QueryPerformanceCounter(LARGE_INTEGER *c) { c->QuadPart = (LONGLONG)k32_counts(); return TRUE; }


static void dos_time(LPSYSTEMTIME t)
{
    struct rm r = { 0 };
    r.eax = 0x2A00;
    dos(&r);
    t->wYear = (WORD)r.ecx;
    t->wMonth = (WORD)(r.edx >> 8 & 0xFF);
    t->wDay = (WORD)(r.edx & 0xFF);
    t->wDayOfWeek = (WORD)(r.eax & 0xFF);
    memset(&r, 0, sizeof r);
    r.eax = 0x2C00;
    dos(&r);
    t->wHour = (WORD)(r.ecx >> 8 & 0xFF);
    t->wMinute = (WORD)(r.ecx & 0xFF);
    t->wSecond = (WORD)(r.edx >> 8 & 0xFF);
    t->wMilliseconds = (WORD)((r.edx & 0xFF) * 10);
}

EXPORT VOID WINAPI GetLocalTime(LPSYSTEMTIME t) { dos_time(t); }
EXPORT VOID WINAPI GetSystemTime(LPSYSTEMTIME t) { dos_time(t); }   /* DOS keeps local time */

EXPORT BOOL WINAPI SystemTimeToFileTime(const SYSTEMTIME *st, LPFILETIME ft)
{
    static const u16 cum[12] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334 };
    u32 y = st->wYear, m = st->wMonth;
    if (m < 1 || m > 12 || y < 1601)
        return FALSE;
    u32 days = (y - 1601) * 365 + (y - 1601) / 4 - (y - 1601) / 100 + (y - 1601) / 400 + cum[m - 1] + st->wDay - 1;
    if (m > 2 && (y % 4 == 0 && (y % 100 || y % 400 == 0)))
        days++;
    u64 t = (((u64)days * 24 + st->wHour) * 60 + st->wMinute) * 60 + st->wSecond;
    t = t * 10000000 + (u64)st->wMilliseconds * 10000;
    ft->dwLowDateTime = (DWORD)t;
    ft->dwHighDateTime = (DWORD)(t >> 32);
    return TRUE;
}

EXPORT BOOL WINAPI FileTimeToSystemTime(const FILETIME *ft, LPSYSTEMTIME st)
{
    u64 t = (u64)ft->dwHighDateTime << 32 | ft->dwLowDateTime;
    if (t >> 63)
        return FALSE;
    u32 ms = (u32)(t / 10000 % 1000);
    u64 secs = t / 10000000;
    u32 days = (u32)(secs / 86400), rest = (u32)(secs % 86400);
    st->wHour = (WORD)(rest / 3600);
    st->wMinute = (WORD)(rest / 60 % 60);
    st->wSecond = (WORD)(rest % 60);
    st->wMilliseconds = (WORD)ms;
    st->wDayOfWeek = (WORD)((days + 1) % 7);       /* 1 Jan 1601 was a Monday */
    u32 y = 1601;
    u32 n400 = days / 146097; days %= 146097; y += n400 * 400;
    u32 n100 = days / 36524; if (n100 == 4) n100 = 3; days -= n100 * 36524; y += n100 * 100;
    u32 n4 = days / 1461; days %= 1461; y += n4 * 4;
    u32 n1 = days / 365; if (n1 == 4) n1 = 3; days -= n1 * 365; y += n1;
    static const u8 ml[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    int leap = y % 4 == 0 && (y % 100 || y % 400 == 0);
    u32 m = 0;
    for (; m < 12; m++) {
        u32 l = ml[m] + (m == 1 && leap);
        if (days < l)
            break;
        days -= l;
    }
    st->wYear = (WORD)y;
    st->wMonth = (WORD)(m + 1);
    st->wDay = (WORD)(days + 1);
    return TRUE;
}

/* DOS keeps local time, so file times already are local */
EXPORT BOOL WINAPI FileTimeToLocalFileTime(const FILETIME *in, LPFILETIME out) { *out = *in; return TRUE; }
EXPORT BOOL WINAPI LocalFileTimeToFileTime(const FILETIME *in, LPFILETIME out) { *out = *in; return TRUE; }

/* DOS date: bits 15-9 year since 1980, 8-5 month, 4-0 day; DOS time:
 * 15-11 hours, 10-5 minutes, 4-0 seconds / 2. The FILETIME is local, as
 * the DOS date is. */
EXPORT BOOL WINAPI DosDateTimeToFileTime(WORD date, WORD time, LPFILETIME ft)
{
    SYSTEMTIME st = { 0 };
    st.wYear = (WORD)(1980 + (date >> 9));
    st.wMonth = (WORD)(date >> 5 & 15);
    st.wDay = (WORD)(date & 31);
    st.wHour = (WORD)(time >> 11);
    st.wMinute = (WORD)(time >> 5 & 63);
    st.wSecond = (WORD)((time & 31) * 2);
    if (!st.wMonth || st.wMonth > 12 || !st.wDay || st.wHour > 23 || st.wMinute > 59 || st.wSecond > 59
        || !SystemTimeToFileTime(&st, ft)) {
        SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    return TRUE;
}

/* ------------------------------------------------------------ processes */
/* Win32 children are processes of their own (proc.c): CreateProcessA
 * returns at once and the child runs whenever its parent waits. DOS
 * programs (.COM, .BAT through COMSPEC, MZ .EXE without a PE or NE header;
 * a 16-bit Windows program goes to W16RUN.EXE) that
 * a GUI program starts run in a DOS window (dos_window below); the others
 * run synchronously with INT 21h AX=4B00h from here; the screen goes to text
 * mode for them and USER32 gets it back afterwards. Their process handle is
 * already signalled: WaitForSingleObject returns at once, GetExitCodeProcess
 * gives the code from INT 21h AX=4D00h. */

static int has_ext(const char *p)
{
    for (const char *q = p + strlen(p); q > p && q[-1] != '\\' && q[-1] != '/' && q[-1] != ':'; q--)
        if (q[-1] == '.')
            return 1;
    return 0;
}

static const char *ext_of(const char *p)
{
    const char *e = p + strlen(p);
    for (const char *q = e; q > p && q[-1] != '\\' && q[-1] != '/' && q[-1] != ':'; q--)
        if (q[-1] == '.')
            return q - 1;
    return e;
}

/* What find_program found: 1 a Win32 program, which pe_probe has left open
 * for the loader, 2 another file */
static int prog_kind;

static int is_file(const char *p)
{
    prog_kind = pe_probe(p);
    return prog_kind != 0;
}

/* Looks for name (with .COM, .EXE, .BAT when it has no extension) in dir */
static int try_dir(char *out, const char *dir, u32 dl, const char *name)
{
    static const char *const exts[] = { ".COM", ".EXE", ".BAT" };
    u32 nl = strlen(name);
    if (dl + nl + 6 > MAX_PATH)
        return 0;
    memcpy(out, dir, dl);
    if (dl && out[dl - 1] != '\\' && out[dl - 1] != '/' && out[dl - 1] != ':')
        out[dl++] = '\\';
    memcpy(out + dl, name, nl + 1);
    if (has_ext(name))
        return is_file(out);
    for (int i = 0; i < 3; i++) {
        strcpy_(out + dl + nl, exts[i]);
        if (is_file(out))
            return 1;
    }
    return 0;
}

/* Program search as in Windows 9x: as given (current directory), the
 * directory of the calling program, then each PATH entry */
static int find_program(char *out, const char *name)
{
    if (try_dir(out, "", 0, name))
        return 1;
    int qualified = 0;
    for (const char *p = name; *p; p++)
        if (*p == '\\' || *p == '/' || *p == ':')
            qualified = 1;
    if (qualified)
        return 0;
    const char *ep = exe_mod ? exe_mod->path : "";
    u32 el = strlen(ep);
    while (el && ep[el - 1] != '\\' && ep[el - 1] != '/' && ep[el - 1] != ':')
        el--;
    if (el && try_dir(out, ep, el, name))
        return 1;
    /* then, as CreateProcess documents, the system and the Windows folder
     * (MSIEXEC.EXE is in C:\WINDOWS\SYSTEM, which PATH does not name) */
    char sd[MAX_PATH];
    UINT sl = GetSystemDirectoryA(sd, sizeof sd);
    if (sl && sl < sizeof sd && try_dir(out, sd, sl, name))
        return 1;
    sl = GetWindowsDirectoryA(sd, sizeof sd);
    if (sl && sl < sizeof sd && try_dir(out, sd, sl, name))
        return 1;
    static char path[512];
    DWORD n = GetEnvironmentVariableA("PATH", path, sizeof path);
    if (!n || n >= sizeof path)
        return 0;
    for (char *d = path; *d; ) {
        char *e = d;
        while (*e && *e != ';')
            e++;
        if (e > d && try_dir(out, d, (u32)(e - d), name))
            return 1;
        d = *e ? e + 1 : e;
    }
    return 0;
}

/* Hands the screen to a DOS program and takes it back, if USER32 has it */
static void dos_screen(int to_dos)
{
    struct module *u = mod_by_name("USER32.DLL");
    if (!u)
        return;
    if (to_dos) {
        struct rm r = { 0 };
        r.eax = 0x0003;                 /* 80x25 text */
        rm_int(0x10, &r);
        return;
    }
    u32 fn = pe_export(u, "W98RW_UserScreenRestored", 0);
    if (fn)
        ((void (WINAPI *)(void))fn)();
}

static u8 user_break;
static void break_set(u32 on);

/* W98RW_DOSRUN: AUTO, RAM or DISK hand the machine to a DOS program that
 * asks for DPMI: the kernel puts the desktop's memory into an LZ4 image
 * (AUTO: in memory, or in a file on one of its drives when less than
 * 20 MiB would be left free; RAM or DISK force the place) and brings it
 * back when the program ends (vendor API 320h/321h, dosrun_arm,
 * docs/DOSRUN.md). Unset or OFF (the default) leaves the desktop where it
 * is: a GUI program's DOS program then runs in a DOS window, in a VM with
 * a DPMI host of its own (dos_window). */
static int dosrun_on(void)
{
    char v[8];
    DWORD n = GetEnvironmentVariableA("W98RW_DOSRUN", v, sizeof v);
    return n && n < sizeof v && (!stricmp_(v, "AUTO") || !stricmp_(v, "RAM") || !stricmp_(v, "DISK"));
}

static void dosrun_arm(int on)
{
    if (!k32_have_vendor())
        return;
    u32 b = 0, c = 0, d = 0, si = 0;
    static char path[128];
    if (on) {
        char v[8];
        DWORD n = GetEnvironmentVariableA("W98RW_DOSRUN", v, sizeof v);
        if (!dosrun_on())
            return;
        b = 1;
        if (n && n < sizeof v && !stricmp_(v, "RAM"))
            b |= 2;
        if (n && n < sizeof v && !stricmp_(v, "DISK"))
            b |= 4;
        /* the image file: next to the system when the kernel serves
         * that drive, else at the root of its first drive */
        u32 mask = kio_drives(0);
        char w[MAX_PATH];
        int d0 = GetWindowsDirectoryA(w, sizeof w) && w[1] == ':' ? (w[0] & ~0x20) - 'A' : -1;
        DWORD a = d0 >= 0 ? GetFileAttributesA(w) : INVALID_FILE_ATTRIBUTES;
        if (d0 >= 0 && d0 < 26 && (mask >> d0 & 1) && strlen(w) < 100 &&
            a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY)) {
            strcpy_(path, w);
            u32 l = strlen(path);
            if (path[l - 1] != '\\')
                path[l++] = '\\';
            strcpy_(path + l, "DOSRUN.SWP");
            nls_name_to_dos(path);
        } else {
            path[0] = 0;
            for (u32 i = 2; i < 26 && !path[0]; i++)
                if (mask >> i & 1) {
                    strcpy_(path, "C:\\DOSRUN.SWP");
                    path[0] = (char)('A' + i);
                }
        }
        si = path[0] ? (u32)path : 0;
    }
    k32_vcall(0x320, &b, &c, &d, &si, NULL);
}

/* what the last handover did, for tests and measurements: flags (1 it
 * happened, 2 the image was on disk, 4 the file failed), the switches out
 * and back in microseconds, the desktop's memory and its image in KiB,
 * the memory free for the program, the count since boot, XMS memory the
 * program left (KiB) */
EXPORT BOOL WINAPI W98RW_DosRunInfo(DWORD info[8])
{
    u32 si = (u32)info;
    return k32_have_vendor() && !k32_vcall(0x321, NULL, NULL, NULL, &si, NULL);
}

/* INT 21h AX=4B00h: path and command tail in the transfer buffer */
/* The running process is a GUI program (no console of its own) */
static int cur_is_gui(void)
{
    if (!cur || !cur->exe)
        return 0;
    const u8 *b = (const u8 *)cur->exe->base;
    const IMAGE_NT_HEADERS32 *nt = (const IMAGE_NT_HEADERS32 *)(b + ((const IMAGE_DOS_HEADER *)b)->e_lfanew);
    return nt->OptionalHeader.Subsystem == IMAGE_SUBSYSTEM_WINDOWS_GUI;
}

/* A DOS program (prog with its command tail) that a GUI program starts
 * runs in a DOS window, as in Windows 98: DOSPRMPT.EXE in a process of
 * its own, whose handle the caller gets; the window closes when the
 * program ends. NULL: not this way (W98RW_DOSRUN on, a console program,
 * no DOSPRMPT.EXE), the caller runs it in VM 1 as before. */
static struct proc *dos_window(const char *prog, const char *args)
{
    static char dp[MAX_PATH], line[300], sp[MAX_PATH];
    if (dosrun_on() || !cur_is_gui() || !find_program(dp, "DOSPRMPT.EXE"))
        return NULL;
    if (!GetShortPathNameA(prog, sp, sizeof sp))
        strcpy_(sp, prog);
    u32 pl = strlen(sp), al = strlen(args);
    if (13 + pl + al >= sizeof line)
        return NULL;
    strcpy_(line, "DOSPRMPT.EXE ");
    strcpy_(line + 13, sp);
    if (al) {
        line[13 + pl] = ' ';
        strcpy_(line + 14 + pl, args);
    }
    return proc_spawn(dp, line);
}

static int dos_exec(const char *path, const char *tail, DWORD *code)
{
    u32 pl = strlen(path), tl = strlen(tail);
    if (pl >= 128 || tl > 126) {
        SETERR(ERROR_FILENAME_EXCED_RANGE);
        return 0;
    }
    u8 *p = xb, *t = xb + 128, *blk = xb + 256;
    memcpy(p, path, pl + 1);
    t[0] = (u8)(tl + (tl ? 1 : 0));     /* DOS wants a leading blank */
    u32 at = 1;
    if (tl) t[at++] = ' ';
    memcpy(t + at, tail, tl);
    t[at + tl] = '\r';
    memset(blk, 0, 14);
    /* our DOS environment, by segment: the DPMI host has put a selector
     * into our PSP, so "0 = the caller's" would hand DOS garbage */
    *(u16 *)(blk + 0) = boot.envseg;
    *(u16 *)(blk + 2) = xb_off(t);
    *(u16 *)(blk + 4) = boot.rmseg;
    *(u16 *)(blk + 6) = 0xFFFF;         /* FCBs: none */
    *(u16 *)(blk + 8) = 0xFFFF;
    *(u16 *)(blk + 10) = 0xFFFF;
    *(u16 *)(blk + 12) = 0xFFFF;
    dos_screen(1);
    k32_break_restore();
    struct rm r = { 0 };
    r.eax = 0x4B00; r.edx = xb_off(p); r.ebx = xb_off(blk);
    u8 fpu[108];
    __asm__ volatile("fnsave %0" : "=m"(fpu));   /* a DOS program may change the FPU's state */
    dosrun_arm(1);
    int fail = dos(&r);
    u32 err = r.eax;
    dosrun_arm(0);
    __asm__ volatile("frstor %0" :: "m"(fpu));
    if (!fail) {
        struct rm c = { 0 };
        c.eax = 0x4D00;
        dos(&c);
        *code = c.eax & 0xFF;
    }
    if (user_break)
        break_set(0);
    dos_screen(0);
    if (fail) {
        SETERR(dos_err(err));
        return 0;
    }
    return 1;
}

/* an NE image (MZ header whose e_lfanew points at "NE"): a 16-bit
 * Windows program or DLL */
static int is_ne(const char *p)
{
    HANDLE h = CreateFileA(p, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    u8 b[64];
    DWORD got = 0;
    int ne = 0;
    if (ReadFile(h, b, sizeof b, &got, NULL) && got == sizeof b && b[0] == 'M' && b[1] == 'Z') {
        u32 o = *(u32 *)(b + 0x3C);
        /* the target system at 36h: 2 Windows, 4 Windows/386, 0 not given
         * (early Windows programs); 1 (OS/2) and the rest run their DOS
         * part, as on Windows 9x: Borland's 16-bit DPMI programs are NE
         * files for OS/2 with a stub that loads RTM.EXE (Dune Runner's
         * INSTALL.EXE) */
        if (o >= 0x40 && SetFilePointer(h, (LONG)o, NULL, FILE_BEGIN) == o && ReadFile(h, b, 0x38, &got, NULL) &&
            got == 0x38 && b[0] == 'N' && b[1] == 'E' && (b[0x36] == 0 || b[0x36] == 2 || b[0x36] == 4))
            ne = 1;
    }
    CloseHandle(h);
    return ne;
}

/* A program information file (.PIF, Windows 3.x/9x) names a DOS program;
 * starting the PIF starts that program. Its basic section (the first 171h
 * bytes) holds the program at 24h (63 bytes), the start folder at 65h (64)
 * and the parameters at A5h (64), each ended by a zero or padded with
 * blanks. A program or folder that starts with "\" is on the PIF's drive;
 * a bare program name is looked for next to the PIF first. With no start
 * folder the program's own folder is used. line gets the command line
 * (the program quoted, then tail, else the PIF's parameters), dir the
 * folder; 0 if the file is no PIF or names no program. */
static void pif_field(char *out, const u8 *b, u32 at, u32 len)
{
    u32 n = 0;
    while (n < len && b[at + n] && b[at + n] != '\r' && b[at + n] != '\n') {
        out[n] = (char)b[at + n];
        n++;
    }
    while (n && out[n - 1] == ' ')
        n--;
    out[n] = 0;
}

static int pif_has_dir(const char *p)
{
    for (; *p; p++)
        if (*p == '\\' || *p == '/' || *p == ':')
            return 1;
    return 0;
}

static int pif_target(const char *pif, const char *tail, char *line, u32 linesz, char *dir)
{
    u8 b[0x171];
    char full[MAX_PATH], prog[MAX_PATH], sdir[MAX_PATH], parm[80];
    HANDLE f = CreateFileA(pif, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return 0;
    DWORD got = 0;
    BOOL rd = ReadFile(f, b, sizeof b, &got, NULL);
    CloseHandle(f);
    if (!rd || got < 0xE5 || !GetFullPathNameA(pif, sizeof full, full, NULL))
        return 0;
    pif_field(prog, b, 0x24, 63);
    pif_field(sdir, b, 0x65, 64);
    pif_field(parm, b, 0xA5, 64);
    if (!prog[0])
        return 0;
    u32 pl = strlen(full);              /* the PIF's folder, with its "\" */
    while (pl && full[pl - 1] != '\\' && full[pl - 1] != '/' && full[pl - 1] != ':')
        pl--;
    static char res[MAX_PATH];
    const char *use = prog;
    if (prog[0] == '\\' && full[1] == ':') {
        res[0] = full[0]; res[1] = ':';
        memcpy(res + 2, prog, strlen(prog) + 1);
        use = res;
    } else if (!pif_has_dir(prog) && pl + strlen(prog) < MAX_PATH) {
        memcpy(res, full, pl);
        memcpy(res + pl, prog, strlen(prog) + 1);
        if (GetFileAttributesA(res) != INVALID_FILE_ATTRIBUTES)
            use = res;
    }
    if (sdir[0] == '\\' && full[1] == ':') {
        dir[0] = full[0]; dir[1] = ':';
        memcpy(dir + 2, sdir, strlen(sdir) + 1);
    } else if (sdir[0]) {
        memcpy(dir, sdir, strlen(sdir) + 1);
    } else {
        u32 dl = strlen(use);
        while (dl && use[dl - 1] != '\\' && use[dl - 1] != ':')
            dl--;
        if (dl > 1 && use[dl - 1] == '\\' && use[dl - 2] != ':')
            dl--;                   /* "C:\GAMES\X.EXE" -> "C:\GAMES", "C:\X" -> "C:\" */
        memcpy(dir, use, dl);
        dir[dl] = 0;
    }
    const char *args = tail && *tail ? tail : parm;
    if (strlen(use) + strlen(args) + 4 >= linesz)
        return 0;
    line[0] = '"';
    strcpy_(line + 1, use);
    strcpy_(line + strlen(line), args[0] ? "\" " : "\"");
    strcpy_(line + strlen(line), args);
    return 1;
}

EXPORT BOOL WINAPI CreateProcessA(LPCSTR app, LPSTR cmd, LPSECURITY_ATTRIBUTES pa,
                                  LPSECURITY_ATTRIBUTES ta, BOOL inherit, DWORD flags,
                                  LPVOID env, LPCSTR dir, LPSTARTUPINFOA si,
                                  LPPROCESS_INFORMATION pi)
{
    (void)pa; (void)ta; (void)inherit; (void)env; (void)si;
    static char name[MAX_PATH], path[MAX_PATH], tail[260], olddir[MAX_PATH];
    const char *c = cmd ? cmd : "";
    while (*c == ' ' || *c == '\t')
        c++;
    /* the program: app, or the first (maybe quoted) word of cmd */
    u32 n = 0;
    int quoted = *c == '"';
    if (quoted) {
        for (c++; *c && *c != '"'; c++)
            if (n < MAX_PATH - 1) name[n++] = *c;
        if (*c) c++;
    } else {
        for (; *c && *c != ' ' && *c != '\t'; c++)
            if (n < MAX_PATH - 1) name[n++] = *c;
    }
    name[n] = 0;
    if (app && *app) {
        n = strlen(app);
        if (n >= MAX_PATH) n = MAX_PATH - 1;
        memcpy(name, app, n);
        name[n] = 0;
    }
    while (*c == ' ' || *c == '\t')
        c++;
    n = strlen(c);
    if (n >= sizeof tail) n = sizeof tail - 1;
    memcpy(tail, c, n);
    tail[n] = 0;
    if (!name[0]) {
        SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    int cd = 0;
    if (dir && *dir) {
        if (!GetCurrentDirectoryA(sizeof olddir, olddir) || !SetCurrentDirectoryA(dir))
            return FALSE;
        cd = 1;
    }
    DWORD code = 0;
    int ok = 0;
    struct proc *child = NULL;
    int found = find_program(path, name);
    /* An unquoted name with blanks ("C:\GAMES\GRAND THEFT AUTO.EXE /X"):
     * as in Windows, the first word, then the first two, and so on, until
     * one names a program; the rest is the command tail */
    while (!found && !quoted && !(app && *app) && *c) {
        u32 at = strlen(name);
        const char *w = c;
        while (*w && *w != ' ' && *w != '\t')
            w++;
        if (at + 1 + (u32)(w - c) >= MAX_PATH)
            break;
        name[at++] = ' ';
        memcpy(name + at, c, (u32)(w - c));
        name[at + (w - c)] = 0;
        c = w;
        while (*c == ' ' || *c == '\t')
            c++;
        found = find_program(path, name);
        if (found) {
            n = strlen(c);
            if (n >= sizeof tail) n = sizeof tail - 1;
            memcpy(tail, c, n);
            tail[n] = 0;
        }
    }
    static int pif_depth;
    char pif_line[MAX_PATH + 300], pif_dir[MAX_PATH];
    int pif = 0;
    if (!found) {
        SETERR(ERROR_FILE_NOT_FOUND);
    } else if (!stricmp_(ext_of(path), ".PIF")) {
        pe_probe_end();
        pif = pif_depth < 2 && pif_target(path, tail, pif_line, sizeof pif_line, pif_dir);
        if (!pif)
            SETERR(ERROR_BAD_FORMAT);
    } else if (!stricmp_(ext_of(path), ".BAT")) {
        static char comspec[MAX_PATH], args[260];
        pe_probe_end();
        if (!GetEnvironmentVariableA("COMSPEC", comspec, sizeof comspec))
            strcpy_(comspec, "COMMAND.COM");
        u32 pl = strlen(path), tl = strlen(tail);
        if (pl + tl + 5 >= sizeof args) {
            SETERR(ERROR_FILENAME_EXCED_RANGE);
        } else {
            strcpy_(args, "/C ");
            strcpy_(args + 3, path);
            if (tl) { args[3 + pl] = ' '; strcpy_(args + 4 + pl, tail); }
            child = dos_window(comspec, args);
            ok = child ? 1 : dos_exec(comspec, args, &code);
        }
    } else if (prog_kind == 1) {
        /* its command line as given, or the program's name */
        const char *line = cmd && *cmd ? cmd : app;
        while (*line == ' ' || *line == '\t')
            line++;
        child = proc_spawn(path, line);
        ok = child != NULL;
        DWORD pc = flags & (IDLE_PRIORITY_CLASS | BELOW_NORMAL_PRIORITY_CLASS | NORMAL_PRIORITY_CLASS |
                           ABOVE_NORMAL_PRIORITY_CLASS | HIGH_PRIORITY_CLASS | REALTIME_PRIORITY_CLASS);
        if (child && pc)
            proc_prio_set(child, pc);
    } else if (is_ne(path)) {
        /* a 16-bit Windows program: W16RUN.EXE (in the Windows folder)
         * runs it as a Win16 task in a process of its own (w16/task16.c) */
        static char run[MAX_PATH], line[MAX_PATH + 300];
        if (strlen(path) + strlen(tail) + 16 >= sizeof line) {
            SETERR(ERROR_FILENAME_EXCED_RANGE);
        } else if (!find_program(run, "W16RUN.EXE") || prog_kind != 1) {
            SETERR(ERROR_BAD_EXE_FORMAT);
        } else {
            strcpy_(line, "W16RUN \"");
            strcpy_(line + strlen(line), path);
            strcpy_(line + strlen(line), tail[0] ? "\" " : "\"");
            strcpy_(line + strlen(line), tail);
            child = proc_spawn(run, line);
            ok = child != NULL;
        }
    } else {
        child = dos_window(path, tail);
        ok = child ? 1 : dos_exec(path, tail, &code);
    }
    if (!child)
        pe_probe_end();         /* else the child's loader takes the open file */
    if (cd) {
        DWORD e = last_error;
        SetCurrentDirectoryA(olddir);
        last_error = e;
    }
    if (pif) {
        /* the PIF's program, as if it had been named (a PIF naming a PIF
         * goes one level, no further) */
        pif_depth++;
        BOOL r = CreateProcessA(NULL, pif_line, pa, ta, inherit, flags, env,
                                pif_dir[0] ? pif_dir : NULL, si, pi);
        pif_depth--;
        return r;
    }
    if (!ok)
        return FALSE;
    u16 ref = child ? (u16)(child - procs + 1) : 0;
    HANDLE h = h_new(H_PROC, ref);
    if (h == INVALID_HANDLE_VALUE) {
        SETERR(ERROR_TOO_MANY_OPEN_FILES);
        return FALSE;           /* a child runs anyway, without a handle */
    }
    handles[(u32)h / 4].code = code;
    if (child)
        child->refs++;
    if (pi) {
        pi->hProcess = h;
        pi->hThread = h_new(H_PROC, ref);
        if (pi->hThread != INVALID_HANDLE_VALUE) {
            handles[(u32)pi->hThread / 4].code = code;
            if (child)
                child->refs++;
        }
        pi->dwProcessId = child ? child->pid : 0x1000 + (u32)h;
        pi->dwThreadId = child ? child->pid + 1 : 0x1001 + (u32)h;
    } else {
        CloseHandle(h);
    }
    SETERR(0);
    return TRUE;
}

EXPORT UINT WINAPI WinExec(LPCSTR cmd, UINT show)
{
    (void)show;
    static char line[MAX_PATH + 260];
    u32 n = strlen(cmd);
    if (n >= sizeof line) return ERROR_FILENAME_EXCED_RANGE;
    memcpy(line, cmd, n + 1);
    PROCESS_INFORMATION pi;
    if (!CreateProcessA(NULL, line, NULL, NULL, FALSE, 0, NULL, NULL, NULL, &pi))
        return last_error == ERROR_FILE_NOT_FOUND ? 2 : last_error == ERROR_PATH_NOT_FOUND ? 3 : 11;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return 33;
}

/* LoadModule (the Win16 way to start a program, kept in Win32): the
 * parameter block's command tail is a counted string (a length byte, the
 * characters, maybe a CR). As WinExec: above 31 is success. */
struct loadparms32 { LPSTR env; LPSTR cmdline; LPWORD show; DWORD reserved; };

EXPORT DWORD WINAPI LoadModule(LPCSTR name, LPVOID block)
{
    const struct loadparms32 *lp = block;
    static char line[MAX_PATH + 260];
    u32 n = strlen(name);
    if (n + 3 >= sizeof line) return ERROR_FILENAME_EXCED_RANGE;
    line[0] = '"';
    memcpy(line + 1, name, n);
    line[++n] = '"';
    line[++n] = 0;
    if (lp && lp->cmdline) {
        u32 k = (u8)lp->cmdline[0];
        const char *t = lp->cmdline + 1;
        while (k && (t[k - 1] == '\r' || t[k - 1] == '\n'))
            k--;
        if (k && n + 1 + k < sizeof line) {
            line[n++] = ' ';
            memcpy(line + n, t, k);
            line[n + k] = 0;
        }
    }
    STARTUPINFOA si;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    if (lp && lp->show && lp->show[0] == 2) {
        si.dwFlags = STARTF_USESHOWWINDOW;
        si.wShowWindow = lp->show[1];
    }
    PROCESS_INFORMATION pi;
    if (!CreateProcessA(NULL, line, NULL, NULL, FALSE, 0, lp ? lp->env : NULL, NULL, &si, &pi))
        return last_error == ERROR_FILE_NOT_FOUND ? 2 : last_error == ERROR_PATH_NOT_FOUND ? 3 : 11;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return 33;
}


EXPORT VOID WINAPI GetSystemTimeAsFileTime(LPFILETIME ft)
{
    SYSTEMTIME st;
    GetSystemTime(&st);
    SystemTimeToFileTime(&st, ft);
}

EXPORT VOID WINAPI GetSystemInfo(LPSYSTEM_INFO si)
{
    memset(si, 0, sizeof *si);
    si->dwPageSize = 4096;
    si->lpMinimumApplicationAddress = (LPVOID)0x400000;
    si->lpMaximumApplicationAddress = (LPVOID)0x7FFFFFFF;
    si->dwActiveProcessorMask = 1;
    si->dwNumberOfProcessors = 1;
    si->dwProcessorType = PROCESSOR_INTEL_PENTIUM;
    si->dwAllocationGranularity = 0x10000;
    si->wProcessorLevel = 5;
}

/* code pages and locales: nls.c */

EXPORT int WINAPI lstrlenA(LPCSTR s) { return s ? (int)strlen(s) : 0; }
EXPORT LPSTR WINAPI lstrcpyA(LPSTR d, LPCSTR s) { return strcpy_(d, s); }
EXPORT LPSTR WINAPI lstrcatA(LPSTR d, LPCSTR s) { strcpy_(d + strlen(d), s); return d; }

EXPORT LPSTR WINAPI lstrcpynA(LPSTR d, LPCSTR s, int n)
{
    int i = 0;
    for (; i < n - 1 && s[i]; i++)
        d[i] = s[i];
    if (n > 0)
        d[i] = 0;
    return d;
}

EXPORT int WINAPI lstrcmpA(LPCSTR a, LPCSTR b)
{
    while (*a && *a == *b)
        a++, b++;
    int c = (u8)*a - (u8)*b;
    return c < 0 ? -1 : c > 0;
}

EXPORT VOID WINAPI OutputDebugStringA(LPCSTR s) { dbg("%s", s); }
EXPORT BOOL WINAPI IsDebuggerPresent(void) { return FALSE; }
EXPORT VOID WINAPI DebugBreak(void) { }

/* Each page of the range is touched, a fault answers TRUE (k32_probe_copy) */
EXPORT BOOL WINAPI IsBadReadPtr(const VOID *p, UINT_PTR n)
{
    if (!n)
        return FALSE;
    u32 a = (u32)p, end = a + n - 1;
    if (!a || end < a)
        return TRUE;
    u8 t;
    for (u32 x = a;; x = (x & ~0xFFFu) + 0x1000) {
        if (k32_probe_copy(&t, (const void *)x, 1))
            return TRUE;
        if ((x & ~0xFFFu) == (end & ~0xFFFu))
            break;
    }
    return k32_probe_copy(&t, (const void *)end, 1);
}

EXPORT BOOL WINAPI IsBadWritePtr(LPVOID p, UINT_PTR n)
{
    if (!n)
        return FALSE;
    u32 a = (u32)p, end = a + n - 1;
    if (!a || end < a)
        return TRUE;
    u8 t;
    for (u32 x = a;; x = (x & ~0xFFFu) + 0x1000) {
        if (k32_probe_copy(&t, (const void *)x, 1) || k32_probe_copy((void *)x, &t, 1))
            return TRUE;
        if ((x & ~0xFFFu) == (end & ~0xFFFu))
            break;
    }
    return k32_probe_copy(&t, (const void *)end, 1) || k32_probe_copy((void *)end, &t, 1);
}
EXPORT BOOL WINAPI IsBadCodePtr(FARPROC p) { return !p; }
EXPORT BOOL WINAPI IsBadStringPtrA(LPCSTR p, UINT_PTR n) { return !p && n; }

EXPORT BOOL WINAPI IsProcessorFeaturePresent(DWORD f) { (void)f; return FALSE; }

/* exceptions: exc.c */

/* threads, TLS, synchronisation: thread.c */

/* ----------------------------------------------------- process start */

/* DOS's extended break checking (BREAK ON, which FreeDOS starts with) has
 * DOS ask the BIOS for a key on every call, and that costs more than most
 * of the calls themselves. Win32 programs get Ctrl+C from the console, not
 * from DOS, so it is off while we run; DOS programs and the DOS we return
 * to get the user's setting back. */
static void break_set(u32 on)
{
    struct rm r = {0};
    r.eax = 0x3301;
    r.edx = on;
    dos(&r);
}

static void break_off(void)
{
    struct rm r = {0};
    r.eax = 0x3300;
    dos(&r);
    user_break = r.edx & 1;
    if (user_break)
        break_set(0);
}

void k32_break_restore(void)
{
    if (user_break)
        break_set(1);
}

void k32_exit_to_dos(u32 code)
{
    /* WDM devices are the kernel's and outlive W32RUN: what is open is
     * closed, the newest first (a KS pin before its filter) */
    for (u32 i = h_top; i-- > 4;)
        if (handles[i].type == H_FILE && handles[i].code == WDM)
            CloseHandle((HANDLE)(i * 4));
    k32_break_restore();
    k32_unwind(code);
}

/* DOS gives a program 20 file handles, five of them taken, and all Win32
 * processes are one DOS program: ask for a larger table (INT 21h AH=67h).
 * How many files can really be open is still FILES= in CONFIG.SYS. */
#define DOS_HANDLES 100

void k32_init_api(void)
{
    break_off();
    struct rm r = {0};
    r.eax = 0x6700;
    r.ebx = DOS_HANDLES;
    dos(&r);                        /* refused: the 20 stay */
    proc_init();
    cwd_owner = procs;              /* DOS is where the first process starts */
    cwd_on = 1;
    pe_init_self();
    for (u32 i = 0; i < 3; i++) {
        handles[i + 1].type = H_FILE;
        handles[i + 1].dos = (u16)i;
        std_h[i] = (HANDLE)((i + 1) * 4);
    }
    con_init();
    for (u32 i = 0; i < 3; i++) {   /* the console device: a real console */
        HANDLE c = con_std(i);
        if (c)
            std_h[i] = c;
    }
    const char *c = (const char *)boot.cmdline;
    while (*c == ' ')
        c++;
    u32 n = strlen(c);
    if (n >= sizeof cur->cmdline)
        n = sizeof cur->cmdline - 1;
    memcpy(cur->cmdline, c, n);
    cur->cmdline[n] = 0;
    env_block = (char *)((u32)boot.envseg << 4);    /* DOS's own block */
    /* what Windows 98 puts in the environment: windir (setup
     * programs look the Windows folder up there) and,
     * unless AUTOEXEC.BAT set them, TEMP and TMP in the Windows folder */
    char w[MAX_PATH], t[MAX_PATH + 8];
    if (GetWindowsDirectoryA(w, sizeof w - 6)) {
        if (!GetEnvironmentVariableA("windir", t, sizeof t))
            SetEnvironmentVariableA("windir", w);
        if (!GetEnvironmentVariableA("TEMP", t, sizeof t) && !GetEnvironmentVariableA("TMP", t, sizeof t)) {
            u32 l = strlen(w);
            memcpy(t, w, l);
            if (w[l - 1] == '\\')
                memcpy(t + l, "TEMP", 5);
            else
                memcpy(t + l, "\\TEMP", 6);
            CreateDirectoryA(t, NULL);
            SetEnvironmentVariableA("TEMP", t);
            SetEnvironmentVariableA("TMP", t);
        }
    }
}

u32 k32_run_exe(struct module *m)
{
    IMAGE_NT_HEADERS32 *nt = (IMAGE_NT_HEADERS32 *)(m->base + ((IMAGE_DOS_HEADER *)m->base)->e_lfanew);
    if (nt->OptionalHeader.Subsystem != IMAGE_SUBSYSTEM_WINDOWS_CUI &&
        nt->OptionalHeader.Subsystem != IMAGE_SUBSYSTEM_WINDOWS_GUI)
        return 254;
    /* the stack is address space of the size the program reserves; the
     * part it commits (at least 64 KiB) is sure to have memory */
    u32 ss = (nt->OptionalHeader.SizeOfStackReserve + 0xFFF) & ~0xFFFu;
    if (ss < 0x10000) ss = 0x10000;
    if (ss > 0x400000) ss = 0x400000;
    u32 sc = (nt->OptionalHeader.SizeOfStackCommit + 0xFFF) & ~0xFFFu;
    if (sc < 0x10000) sc = 0x10000;
    if (sc > ss) sc = ss;
    u32 h, st = dpmi_reserve(0, ss, &h);
    if (st && !k32_commit(st + ss - sc, sc, 1)) {
        dpmi_free(h);
        st = 0;
    }
    if (!st)
        return 252;
    struct teb *t = &k32_self()->teb;
    t->seh = (void *)-1;
    t->stack_top = st + ss;
    t->stack_low = st;
    dbg("k32: starting %s at %x, stack %x\n", m->name, m->entry, st + ss);
    u32 code = k32_call_on_stack(m->entry, st + ss - 16);
    ExitProcess(code);
}
