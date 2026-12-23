/* KERNEL32.DLL for win98rw: devices behind file handles. CreateFileA's
 * \\.\NAME opens a device of a WDM driver or a VxD; ReadFile, WriteFile and
 * DeviceIoControl on such a handle come here (file.c has the files).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "k32.h"
#include "../../common/vendor/devices.h"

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

LOCALCALL HANDLE wdm_open(const char *dev)
{
    u32 b = 0, si = (u32)dev;
    u32 e = k32_have_vendor() ? k32_vcall(W98RW_WDM_OPEN, &b, NULL, NULL, &si, NULL) : ERROR_FILE_NOT_FOUND;
    if (e) {
        SETERR(e);
        return INVALID_HANDLE_VALUE;
    }
    HANDLE h = h_new(H_FILE, (u16)((b >> 2) & 0x3FFF));
    if (h == INVALID_HANDLE_VALUE) {
        k32_vcall(W98RW_WDM_CLOSE, &b, NULL, NULL, NULL, NULL);
        SETERR(ERROR_TOO_MANY_OPEN_FILES);
        return h;
    }
    handles[(u32)h / 4].code = WDM;
    SETERR(0);
    return h;
}

LOCALCALL BOOL wdm_rw(const struct hobj *o, u32 fn, const void *buf, DWORD n, LPDWORD done)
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

/* DeviceIoControl: -1 if h is no WDM device */
int wdm_ioctl(HANDLE h, DWORD code, LPVOID in, DWORD nin, LPVOID out, DWORD nout, LPDWORD got)
{
    u32 i = (u32)h / 4;
    if ((u32)h & 3 || i >= h_cap || handles[i].type != H_FILE || handles[i].code != WDM)
        return -1;
    touch(in, nin);
    touch(out, nout);
    u32 args[4] = { (u32)in, nin, (u32)out, nout };
    u32 b = wdm_handle(&handles[i]), c = code, si = (u32)args;
    u32 e = k32_vcall(W98RW_WDM_IOCTL, &b, &c, NULL, &si, NULL);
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
    u32 e = k32_vcall(W98RW_WDM_OPEN_RELATIVE, &b, &c, NULL, &si, NULL);
    if (e) {
        SETERR(e);
        return INVALID_HANDLE_VALUE;
    }
    HANDLE h = h_new(H_FILE, (u16)((b >> 2) & 0x3FFF));
    if (h == INVALID_HANDLE_VALUE) {
        k32_vcall(W98RW_WDM_CLOSE, &b, NULL, NULL, NULL, NULL);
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
    u32 e = k32_have_vendor() ? k32_vcall(W98RW_WDM_INTERFACE, NULL, &c, &d, &si, &di) : ERROR_NO_MORE_ITEMS;
    SETERR(e);
    return e == 0 || e == ERROR_INSUFFICIENT_BUFFER ? d : 0;
}

/* Overlapped requests on WDM devices: kernel streaming's reads and writes
 * of a stream finish later (ntkern/ntoskrnl/io.c, 436h and 437h); their
 * result is asked for by GetOverlappedResult. */
#define MAX_PENDING 64
static struct { LPOVERLAPPED o; u32 h, id; } pending[MAX_PENDING];

DWORD WINAPI OpenVxDHandle(HANDLE h);

int wdm_ioctl_async(HANDLE h, DWORD code, LPVOID in, DWORD nin, LPVOID out, DWORD nout, LPDWORD got,
                    LPOVERLAPPED o)
{
    u32 i = (u32)h / 4;
    if ((u32)h & 3 || i >= h_cap || handles[i].type != H_FILE || handles[i].code != WDM)
        return -1;
    touch(in, nin);
    touch(out, nout);
    /* the event is reset before the request starts and set by the kernel
     * when it ends (OpenVxDHandle: the kernel's VWIN32 handle) */
    if (o->hEvent)
        ResetEvent(o->hEvent);
    u32 args[5] = { (u32)in, nin, (u32)out, nout, o->hEvent ? OpenVxDHandle(o->hEvent) : 0 };
    u32 b = wdm_handle(&handles[i]), c = code, d = 0, si = (u32)args;
    u32 e = k32_vcall(W98RW_WDM_IOCTL_ASYNC, &b, &c, &d, &si, NULL);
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
        u32 e = k32_vcall(W98RW_WDM_RESULT, &b, &c, NULL, NULL, NULL);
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
LOCALCALL void wdm_forget(u32 kh)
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
        k32_vcall(W98RW_VXD_CLOSE, &b, NULL, NULL, NULL, NULL);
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
    HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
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
    u32 e = k32_vcall(W98RW_VXD_LOAD_OPEN, &b, &c, &d, &si, &di);
    HeapFree(GetProcessHeap(), 0, img);
    if (e) {
        SETERR(e);
        return INVALID_HANDLE_VALUE;
    }
    return vxd_handle(b);
}

LOCALCALL HANDLE vxd_open(const char *dev, DWORD flags)
{
    if (!k32_have_vendor()) {
        SETERR(ERROR_FILE_NOT_FOUND);
        return INVALID_HANDLE_VALUE;
    }
    if (has_ch(dev, '.') || has_ch(dev, '\\') || has_ch(dev, ':'))
        return vxd_load(dev, flags);
    if (strlen(dev) <= 8) {
        u32 b = 0, d = (u32)(cur - procs) << 1, si = (u32)dev;
        u32 e = k32_vcall(W98RW_VXD_OPEN, &b, NULL, &d, &si, NULL);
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

/* DeviceIoControl: -1 if h is no VxD */
int vxd_ioctl(HANDLE h, DWORD code, LPVOID in, DWORD nin, LPVOID out, DWORD nout, LPDWORD got, LPOVERLAPPED o)
{
    u32 i = (u32)h / 4;
    if ((u32)h & 3 || i >= h_cap || handles[i].type != H_FILE || handles[i].code != VXD)
        return -1;
    touch(in, nin);
    touch(out, nout);
    /* the count the program had: a VxD that fails without setting it leaves it */
    u32 args[7] = { (u32)in, nin, (u32)out, nout, (u32)o, (u32)h, got ? *got : 0 };
    u32 b = handles[i].dos, c = code, si = (u32)args;
    u32 e = k32_vcall(W98RW_VXD_IOCTL, &b, &c, NULL, &si, NULL);
    if (got)
        *got = c;
    if (o) {                        /* done before it returns (dioc.c) */
        o->Internal = e;
        o->InternalHigh = e ? 0 : c;
        if (o->hEvent)
            SetEvent(o->hEvent);
    }
    SETERR(e);
    return e == 0;
}

/* VxDs and WDM devices answer.
 * The call completes before it returns, also with an OVERLAPPED. */
EXPORT BOOL WINAPI DeviceIoControl(HANDLE h, DWORD code, LPVOID in, DWORD nin, LPVOID out, DWORD nout, LPDWORD got,
                                   LPOVERLAPPED o)
{
    DWORD n = 0;
    int v = vxd_ioctl(h, code, in, nin, out, nout, got, o);
    if (v >= 0)
        return v;
    if (o) {
        int r = wdm_ioctl_async(h, code, in, nin, out, nout, &n, o);
        if (r < 0) {
            SETERR(ERROR_NOT_SUPPORTED);
            return FALSE;
        }
        if (got)
            *got = n;
        return r;
    }
    int r = wdm_ioctl(h, code, in, nin, out, nout, &n);
    if (got)
        *got = n;
    if (r < 0) {
        SETERR(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    return r;
}
