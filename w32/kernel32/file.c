/* KERNEL32.DLL for win98rw: files, directories and drives.
 *
 * A file is a DOS handle behind a Win32 handle, or the kernel's own
 * handle on the drives whose FAT the kernel serves itself. Devices of WDM
 * drivers and VxDs, which CreateFileA also opens, are in device.c.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "k32.h"
#include "../../common/vendor/devices.h"
#include "../../common/vendor/files.h"

LOCALCALL DWORD dos_err(u32 ax)
{
    switch (ax & 0xFFFF) {
    case 2: return ERROR_FILE_NOT_FOUND;
    case 3: return ERROR_PATH_NOT_FOUND;
    case 4: return ERROR_TOO_MANY_OPEN_FILES;
    case 5: return ERROR_ACCESS_DENIED;
    case 6: return ERROR_INVALID_HANDLE;
    case 8: return ERROR_NOT_ENOUGH_MEMORY;
    case 0x12: return ERROR_NO_MORE_FILES;
    case 0x27: return ERROR_DISK_FULL;
    case 0x50: return ERROR_FILE_EXISTS;
    default: return ax & 0xFFFF;
    }
}

/* a file name for DOS into the transfer buffer at at: its short form, in
 * the DOS code page; 0 when it is too long */
LOCALCALL int xb_put_name(const char *s, u32 at)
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
#define KIO_CHUNK 0x8000            /* bytes per kernel call: interrupts wait while it runs */
#define KIO_TURN_MS 10              /* our choice: a long write that did not wait for the disk goes on so long */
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
        mask = k32_have_vendor() && !k32_vcall(W98RW_FS_DRIVES, &b, NULL, NULL, NULL, NULL) ? b : 0;
        known = 1;
        drives_last = ~0u;          /* GetLogicalDrives asks again: one that has gone may be back by then */
    }
    return mask;
}

/* the kernel's drives whose medium can be changed */
u32 kio_removable(void)
{
    u32 b = 0, c = 0;
    return k32_have_vendor() && !k32_vcall(W98RW_FS_DRIVES, &b, &c, NULL, NULL, NULL) ? c : 0;
}

/* k32_vcall for a file call. When it needs a disk that is not in its drive
 * the user is asked for it, and the call is made again. */
LOCALCALL u32 kio_vcall(u32 fn, u32 *ebx, u32 *ecx, u32 *edx, u32 *esi, u32 *edi)
{
    u32 *const reg[5] = { ebx, ecx, edx, esi, edi };
    u32 was[5];
    for (int i = 0; i < 5; i++)
        was[i] = reg[i] ? *reg[i] : 0;
    for (;;) {
        u32 now[5];
        for (int i = 0; i < 5; i++)
            now[i] = was[i];
        u32 e = k32_vcall(fn, &now[0], &now[1], &now[2], &now[3], &now[4]);
        if (e != W98RW_E_DISK) {
            for (int i = 0; i < 5; i++)
                if (reg[i])
                    *reg[i] = now[i];
            return e;
        }
        if (!k32_ask_disk(now[0], now[1], (const char *)&now[2]))
            fn &= ~KIO_MAYWAIT;         /* nobody to ask: without that disk */
    }
}

LOCALCALL u32 kio_call(u32 fn, u32 *ebx, u32 *ecx, u32 *edx, const void *esi, void *edi)
{
    u32 si = (u32)esi, di = (u32)edi, access = ebx ? *ebx : 0;   /* the call returns the handle in ebx */
    u32 e = kio_vcall(fn, ebx, ecx, edx, &si, &di);
    fn &= ~KIO_MAYWAIT;
    if (e == 0x0F)
        kio_drives(1);              /* locked by a DOS program, or gone: DOS from now on */
    if (fn == W98RW_FS_PATH || fn == W98RW_FS_RENAME || (fn == W98RW_FS_OPEN && (access & 3)))
        lfn_changed_at(esi, fn == W98RW_FS_RENAME ? edi : NULL);    /* the directories may have changed */
    return e;
}

/* name as a full path on a kernel drive, in the DOS code page (out: KIO_PATH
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
    int slash0 = is_sep(p[0]);
    if (slash0 && is_sep(p[1]))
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
        if (!is_sep(p[0]) && x != d)
            return 0;               /* that drive's own current directory: DOS knows it */
        d = x;
    }
    if (d < 'A' || d > 'Z' || !(mask & (1u << (d - 'A'))))
        return 0;
    u32 o = 0;
    if (is_sep(p[0])) {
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
    if (o + l >= KIO_PATH)
        return 0;
    memcpy(out + o, p, l + 1);
    return 1;
}

LOCALCALL int kio_path(const char *name, char *out) { return kio_path_as(name, out, 1); }

/* The module loader's reads (pe.c), by a DOS name: a kernel handle, 0 if
 * DOS is to open it, KIO_SHARED if another open of the file forbids it */
u32 kio_open_ro(const char *dos_name)
{
    char full[KIO_PATH];
    if (!kio_path_as(dos_name, full, 0))
        return 0;
    u32 b = 0x20, c = 1, d = 0;     /* read, deny write; open only */
    u32 e = kio_call(W98RW_FS_OPEN, &b, &c, &d, full, NULL);
    return e == ERROR_SHARING_VIOLATION ? KIO_SHARED : e ? 0 : b;
}

u32 kio_read(u32 kh, void *dst, u32 n)
{
    u32 done = 0;
    while (done < n) {
        u32 b = kh, c = n - done > KIO_CHUNK ? KIO_CHUNK : n - done, want = c;
        if (kio_call(W98RW_FS_READ, &b, &c, NULL, (u8 *)dst + done, NULL))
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
    return kio_call(W98RW_FS_SEEK, &kh, &c, &d, NULL, NULL) ? -1 : 0;
}

/* W98RW_FS_INFO's record; cms: 10 ms units on top of cdatetime */
struct kinfo { u32 attr, size, datetime, drive, serial, index, cdatetime, adate, cms; };

static int kio_info(u32 kh, struct kinfo *ki)
{
    return (int)kio_call(W98RW_FS_INFO, &kh, NULL, NULL, ki, NULL);
}

/* size and DOS date << 16 | time */
int kio_stat(u32 kh, u32 *size, u32 *datetime)
{
    struct kinfo ki = { 0 };
    if (kio_info(kh, &ki))
        return -1;
    *datetime = ki.datetime;
    *size = ki.size;
    return 0;
}

/* a kernel handle behind h, or 0 */
static u32 kio_of(HANDLE h)
{
    struct hobj *o = h_file(h, KIO);
    return o ? o->dos : 0;
}

u32 k32_kio_handle(HANDLE h) { return kio_of(h); }   /* mapping.c */

/* a path call (428h with op), or -1 when DOS is to answer */
LOCALCALL int kio_pathop(LPCSTR name, u32 op, u32 *ecx, u32 *edx, u32 *edi, u32 wait)
{
    char full[KIO_PATH], nw[MAX_PATH];
    struct k32_lname ln;        /* its own: others may run during the call */
    u32 di = 0;
    if (op == 3 && lfn_new(name, nw, sizeof nw, &ln)) {
        name = nw;                  /* a directory with a long name */
        di = (u32)&ln;
    }
    if (!kio_path(name, full))
        return -1;
    u32 b = op, c = ecx ? *ecx : 0, d = 0;
    u32 si = (u32)full;
    u32 e = kio_vcall(W98RW_FS_PATH | wait, &b, &c, &d, &si, &di);
    if (e == 0x0F) {
        kio_drives(1);
        return -1;
    }
    if (e == KFS_DOS)
        return -1;
    if (op >= 1 && op <= 4 && !e) {
        ini_changed();
        lfn_changed_at(full, NULL); /* the directory listing and change notifications */
        FLUSH_BEHIND(wait);
    }
    if (ecx) *ecx = c;
    if (edx) *edx = d;
    if (edi) *edi = di;
    return (int)e;
}

LOCALCALL void close_ahead(HANDLE h, u32 wait)
{
    struct hobj *o = h_file(h, KIO);
    if (o) {
        u32 b = o->dos, d = W98RW_COMMIT_CLOSE;
        kio_call(W98RW_FS_COMMIT | wait, &b, NULL, &d, NULL, NULL);
    }
}

LOCALCALL void flush_behind(u32 wait)
{
    u32 b = 0, d = W98RW_COMMIT_CLOSE;
    kio_call(W98RW_FS_COMMIT | wait, &b, NULL, &d, NULL, NULL);
}

int kio_close(u32 kh)
{
    u32 c = 0;
    k32_vcall(W98RW_FS_CLOSE, &kh, &c, NULL, NULL, NULL);
    return (int)c;
}

/* Locked byte ranges (kernel/kfsrange.c): op on n bytes from at on */
u32 kio_range(u32 kh, u32 op, u32 at, u32 n)
{
    return k32_vcall(W98RW_FS_RANGE, &kh, &op, NULL, &at, &n);
}

/* A transfer in several parts of *part bytes is refused as a whole, before
 * the first one, or made in one part where only that can be refused so */
static u32 kio_refused(u32 kh, u32 op, u32 n, u32 *part)
{
    u32 e = n > KIO_CHUNK ? kio_range(kh, op, 0, n) : 0;
    *part = e == W98RW_RANGE_WHOLE ? n : KIO_CHUNK;
    return e == W98RW_RANGE_WHOLE ? 0 : e;
}

static HANDLE create_file(LPCSTR name, DWORD access, DWORD share, DWORD disp, DWORD flags, u32 wait);

/* FILE_FLAG_DELETE_ON_CLOSE. The original record holds the absolute
 * path until the last duplicate closes, even across processes. Normal
 * opens and closes touch no path buffers. */
static struct pending_delete {
    struct pending_delete *next, *original;
    HANDLE h;
    u32 refs;
    char path[];
} *deletes;

static HANDLE open_temporary(LPCSTR name, DWORD access, DWORD share, DWORD disp, DWORD flags, u32 wait)
{
    char path[MAX_PATH];
    DWORD n = GetFullPathNameA(name, sizeof path, path, NULL);
    if (!n || n >= sizeof path) {
        if (n)
            SETERR(ERROR_FILENAME_EXCED_RANGE);
        return INVALID_HANDLE_VALUE;
    }
    HANDLE heap = W98RW_SharedHeap();
    struct pending_delete *d = HeapAlloc(heap, 0, sizeof *d + n + 1);
    if (!d)
        return fail_handle(ERROR_NOT_ENOUGH_MEMORY);
    HANDLE h = create_file(name, access, share, disp, flags, wait);
    if (h == INVALID_HANDLE_VALUE || handles[(u32)h / 4].type != H_FILE) {
        DWORD e = GetLastError();
        HeapFree(heap, 0, d);
        SETERR(e);
        return h;
    }
    d->h = h;
    d->original = d;
    d->refs = 1;
    memcpy(d->path, path, n + 1);
    d->next = deletes;
    deletes = d;
    return h;
}

LOCALCALL int file_duplicated(HANDLE h, HANDLE copy)
{
    for (struct pending_delete *d = deletes; d; d = d->next)
        if (d->h == h) {
            struct pending_delete *c = HeapAlloc(W98RW_SharedHeap(), 0, sizeof *c);
            if (!c)
                return 0;
            c->h = copy;
            c->original = d->original;
            c->original->refs++;
            c->next = deletes;
            deletes = c;
            break;
        }
    return 1;
}

/* A duplicate may put even the same kernel file back at the same
 * handle. Observe the close itself before that slot can be reused. */
/* Several writers may be paused on one handle. A profile transfer
 * owns its private handle. An ordinary WriteFile only borrows it. */
static u32 io_watches;

static void unwatch(struct thread *t)
{
    t->io_file = 0;
    io_watches--;
}

LOCALCALL void file_reap_io(struct thread *t)
{
    if (t->io_owned)
        CloseHandle((HANDLE)(u32)t->io_file);
    else
        unwatch(t);
}

LOCALCALL void file_closed(HANDLE h)
{
    if (io_watches)
        for (u32 i = 0; i < threads_top; i++)
            if (threads[i].io_file == (u32)h)
                unwatch(&threads[i]);
    for (struct pending_delete **p = &deletes; *p; p = &(*p)->next) {
        struct pending_delete *d = *p;
        if (d->h != h)
            continue;
        *p = d->next;
        struct pending_delete *orig = d->original;
        HANDLE heap = W98RW_SharedHeap();
        if (d != orig)
            HeapFree(heap, 0, d);
        if (!--orig->refs) {
            DeleteFileA(orig->path);
            HeapFree(heap, 0, orig);
        }
        break;
    }
}

__attribute__((noinline)) EXPORT HANDLE WINAPI CreateFileA(LPCSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa,
                                 DWORD disp, DWORD flags, HANDLE tmpl)
{
    (void)tmpl;
    HANDLE h;
    u32 wait = K32_WAITS();
    /* Device opens pass this flag to the VxD loader itself. */
    if ((flags & FILE_FLAG_DELETE_ON_CLOSE) && name && !(name[0] == '\\' && name[1] == '\\'))
        h = open_temporary(name, access, share, disp, flags, wait);
    else
        h = create_file(name, access, share, disp, flags, wait);
    if (disp != OPEN_EXISTING)
        FLUSH_BEHIND(wait);
    struct hobj *o = sa ? h_file(h, KIO) : NULL;
    if (o)
        o->inherit = sa->bInheritHandle != 0;
    return h;
}

static HANDLE create_file(LPCSTR name, DWORD access, DWORD share, DWORD disp, DWORD flags, u32 wait)
{
    if (!name || !xb_put_name(name, 0))
        return fail_handle(ERROR_INVALID_PARAMETER);
    if (!name[0])
        return fail_handle(ERROR_BAD_PATHNAME);
    u32 mode = (access & GENERIC_WRITE) ? ((access & GENERIC_READ) ? 2 : 1) : 0;
    mode |= share & FILE_SHARE_WRITE ? (share & FILE_SHARE_READ ? 0x40 : 0x30) : share & FILE_SHARE_READ ? 0x20 : 0x10;
    DWORD last = GetLastError();        /* only the two dispositions that may create or open say something */
    if (!stricmp_(name, "CON") || !stricmp_(name, "CONOUT$") || !stricmp_(name, "CONIN$"))
        return con_open(name, access);
    HANDLE slot;
    if (slot_open(name, access, flags, &slot))
        return slot;
    if (pipe_name(name))
        return fail_handle(ERROR_BAD_NETPATH);
    if (name[0] == '\\' && name[1] == '\\' && name[2] == '.' && name[3] == '\\') {
        HANDLE h = vxd_open(name + 4, flags);
        if (h != INVALID_HANDLE_VALUE || GetLastError() != ERROR_FILE_NOT_FOUND)
            return h;
    }
    if (name[0] == '\\' && name[1] == '\\' && (name[2] == '.' || name[2] == '?') && name[3] == '\\')
        return wdm_open(name + 4);
    if (k32_port(name) == PORT_ABSENT)
        return fail_handle(ERROR_FILE_NOT_FOUND);
    if (name_tail(name))
        return fail_handle(ERROR_PATH_NOT_FOUND);
    /* INT 21h/6Ch: action 1 open, 2 truncate, 10h create */
    u32 action;
    switch (disp) {
    case CREATE_NEW: action = 0x10; break;
    case CREATE_ALWAYS: action = 0x12; break;
    case OPEN_EXISTING: action = 0x01; break;
    case OPEN_ALWAYS: action = 0x11; break;
    case TRUNCATE_EXISTING: action = 0x02; break;
    default: return fail_handle(ERROR_INVALID_PARAMETER);
    }
    char full[KIO_PATH];
    static struct k32_lname ln;
    static char nw[MAX_PATH];
    struct k32_lname *lp = NULL;
    if ((action & 0xF0) == 0x10 && lfn_new(name, nw, sizeof nw, &ln) && kio_path(nw, full))
        lp = &ln;                   /* a new file with a long name */
    if (lp || kio_path(name, full)) {
        u32 b = mode, c = action, d = flags & 0x27;
        u32 e = kio_call(W98RW_FS_OPEN | (lp ? 0 : wait), &b, &c, &d, full, lp);
        if (!e) {
            if ((mode & 3) || c != 1)
                ini_changed();
            HANDLE h = h_new_code(H_FILE, (u16)b, KIO);
            if (h == INVALID_HANDLE_VALUE) {
                kio_close(b);
                return h;
            }
            SETERR(disp != OPEN_ALWAYS && disp != CREATE_ALWAYS ? last : c != 2 ? ERROR_ALREADY_EXISTS : 0);
            return h;
        }
        if (e != 0x0F && e != KFS_DOS)
            return fail_handle(dos_err(e));
    }
    if (no_floppy_b(name))
        return fail_handle(ERROR_INVALID_DRIVE);
    struct rm r = { 0 };
    r.eax = 0x6C00;
    r.ebx = mode;
    r.ecx = 0;
    r.edx = action;
    r.esi = xb_off(xb);
    if (dos(&r))
        return fail_handle(dos_err(r.eax));
    u32 existed = (r.ecx & 0xFFFF) == 1;
    HANDLE h = h_new(H_FILE, (u16)r.eax);
    if (h == INVALID_HANDLE_VALUE) {
        struct rm c = { 0 };
        c.eax = 0x3E00; c.ebx = r.eax & 0xFFFF;
        dos(&c);
        return h;
    }
    SETERR(disp != OPEN_ALWAYS && disp != CREATE_ALWAYS ? last : existed ? ERROR_ALREADY_EXISTS : 0);
    return h;
}

/* An OVERLAPPED given for a disk file, opened with FILE_FLAG_OVERLAPPED
 * or not, says where to read or write (Jet 3.5 reads its pages so); the
 * call is finished when it returns. Pipes, the console and devices take
 * no position. */
static int at_offset(HANDLE h, const OVERLAPPED *ov)
{
    if (!ov || con_obj(h) >= 0 || pipe_is(h))
        return 0;
    struct hobj *o = h_get(h, H_FILE);
    return o && o->code <= KIO && SetFilePointer(h, (LONG)ov->Offset, NULL, FILE_BEGIN) != INVALID_SET_FILE_POINTER;
}

static BOOL at_end(OVERLAPPED *ov, BOOL ok, DWORD count, DWORD *out)
{
    DWORD err = GetLastError();
    ov->Internal = ok ? 0 : err;
    ov->InternalHigh = count;
    if (out)
        *out = count;
    if (ov->hEvent)
        SetEvent(ov->hEvent);
    SETERR(err);
    return ok;
}

/* the object of a file's handle, NULL for a console's, a pipe's or a
 * mailslot's, which the calls below look for only then */
static struct hobj *file_obj(HANDLE h)
{
    struct hobj *o = h_at(h);
    return o && o->type == H_FILE ? o : NULL;
}

/* A buffer in video memory (a locked
 * DirectDraw surface: Worms Armageddon reads its background straight into
 * one). The mapping lies among the kernel's own, where the disk code takes
 * no buffer (W98RW_E_BUFFER), and a banked card's pages come and go. So the
 * data takes a detour through ordinary memory, and the copy is made here,
 * where the program itself could make it. */
#define DEVICE_ARENA 0xC0000000u

static BOOL read_file(HANDLE h, LPVOID buf, DWORD n, LPDWORD got, u32 wait, int profile);
static BOOL write_from_device(HANDLE h, const u8 *buf, DWORD n, LPDWORD put, int profile, u32 wait);

static BOOL read_to_device(HANDLE h, u8 *buf, DWORD n, LPDWORD got, u32 wait, int profile)
{
    if ((u32)buf < DEVICE_ARENA || IsBadWritePtr(buf, n))
        return fail(ERROR_NOACCESS);
    u8 *tmp = HeapAlloc(GetProcessHeap(), 0, n < KIO_CHUNK ? n : KIO_CHUNK);
    if (!tmp)
        return fail(ERROR_NOT_ENOUGH_MEMORY);
    BOOL ok = TRUE;
    for (DWORD done = 0, c = 0, want; ok && done < n; done += c) {
        if (done) {
            k32_pass();
            if (profile && !k32_self()->io_file) {
                ok = FALSE;
                break;
            }
        }
        want = n - done < KIO_CHUNK ? n - done : KIO_CHUNK;
        ok = read_file(h, tmp, want, &c, wait, profile);
        memcpy(buf + done, tmp, c);
        if (got)
            *got = done + c;
        if (c < want)
            break;
    }
    DWORD err = GetLastError();
    HeapFree(GetProcessHeap(), 0, tmp);
    SETERR(err);
    return ok;
}

/* The public entry knows whether its caller may be switched out. Keep
 * that decision across wrappers such as _lread and CopyFileA. */
static BOOL read_file(HANDLE h, LPVOID buf, DWORD n, LPDWORD got, u32 wait, int profile)
{
    struct hobj *o = file_obj(h);
    if (!o) {
        int c = con_obj(h);
        if (c >= 0)
            return con_read_file(c, buf, n, got);
        if (pipe_is(h))
            return pipe_read(h, buf, n, got);
        fail(ERROR_INVALID_HANDLE);
    }
    if (got)
        *got = 0;
    if (!o)
        return FALSE;
    if (o->code == WDM)
        return wdm_rw(o, W98RW_WDM_READ, buf, n, got);
    if (o->code == VXD)
        return fail(ERROR_INVALID_FUNCTION);
    DWORD done = 0;
    if (o->code == KIO) {
        u32 part, no = kio_refused(o->dos, W98RW_RANGE_READ, n, &part);
        if (no)
            return fail(dos_err(no));
        while (done < n) {
            if (done) {
                k32_pass();
                if ((profile && !k32_self()->io_file) || !(o = h_get(h, H_FILE)) || o->code != KIO)
                    return FALSE;
            }
            u32 b = o->dos, c = n - done > part ? part : n - done, want = c, all = n;
            u32 e = kio_call(W98RW_FS_READ | wait, &b, &c, &all, (u8 *)buf + done, NULL);
            if (e == W98RW_E_BUFFER && !done)
                return read_to_device(h, buf, n, got, wait, profile);
            done += c;
            if (got)
                *got = done;
            if (e)
                return fail(e == W98RW_E_BUFFER ? ERROR_NOACCESS : dos_err(e));
            if (c < want)
                break;
        }
        return TRUE;
    }
    while (done < n) {
        u32 want = n - done > XB_DATA ? XB_DATA : n - done;
        struct rm r = { 0 };
        r.eax = 0x3F00; r.ebx = o->dos; r.ecx = want; r.edx = xb_off(xb);
        if (dos(&r))
            return fail(dos_err(r.eax));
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

__attribute__((noinline)) EXPORT BOOL WINAPI ReadFile(HANDLE h, LPVOID buf, DWORD n, LPDWORD got, LPOVERLAPPED ov)
{
    watch_touch(buf, n);
    if (!file_obj(h) && slot_is(h))
        return slot_read(h, buf, n, got, ov);
    DWORD c = 0;
    if (!at_offset(h, ov))
        return read_file(h, buf, n, got, K32_WAITS(), 0);
    BOOL ok = read_file(h, buf, n, &c, K32_WAITS(), 0);
    if (ok && n && !c) {
        SETERR(ERROR_HANDLE_EOF);
        ok = FALSE;
    }
    return at_end(ov, ok, c, got);
}

/* A write in several pieces that did not all fit: the file gets its old
 * size back and nothing counts as written, as on Windows 98 */
static void write_undo(u32 kh, u32 done, u32 size)
{
    u32 b = kh, c = 0, d = 1, start;
    if (kio_call(W98RW_FS_SEEK, &b, &c, &d, NULL, NULL))
        return;
    start = c - done;
    if (c > size && !kio_seek(kh, size)) {
        b = kh, c = 0;
        kio_call(W98RW_FS_WRITE, &b, &c, NULL, NULL, NULL);
    }
    kio_seek(kh, start);
}

static BOOL write_file(HANDLE h, LPCVOID buf, DWORD n, LPDWORD put, int profile, u32 wait)
{
    struct hobj *o = file_obj(h);
    if (!o) {
        int c = con_obj(h);
        if (c >= 0)
            return con_write_file(c, buf, n, put);
        if (pipe_is(h))
            return pipe_write(h, buf, n, put);
        fail(ERROR_INVALID_HANDLE);
    }
    if (put)
        *put = 0;
    if (!o)
        return FALSE;
    if (o->code == WDM)
        return wdm_rw(o, W98RW_WDM_WRITE, buf, n, put);
    if (o->code == VXD)
        return fail(ERROR_INVALID_FUNCTION);
    DWORD done = 0;
    if (o->code == KIO) {
        u32 size = 0, stamp, part, no = kio_refused(o->dos, W98RW_RANGE_WRITE, n, &part);
        if (no)
            return fail(dos_err(no));
        if (n)
            ini_changed();
        if (n > KIO_CHUNK && kio_stat(o->dos, &size, &stamp))
            size = ~0u;
        u32 since = n > KIO_CHUNK ? k32_ms() : 0;
        while (done < n) {
            /* The others' turn after a while, not after every part that
             * waited for the disk: a pass costs a busy thread's whole time
             * slice, several times what the part took. */
            if (done && k32_ms() - since >= KIO_TURN_MS) {
                if (!profile) {
                    struct thread *t = k32_self();
                    if (t->io_file)
                        return fail(ERROR_BUSY);
                    t->io_file = (u16)(u32)h;
                    t->io_owned = 0;
                    io_watches++;
                }
                k32_pass();
                struct thread *t = k32_self();
                if (!t->io_file)
                    return fail(ERROR_INVALID_HANDLE);
                if (!profile)
                    unwatch(t);
                o = h_get(h, H_FILE);
                if (!o || o->code != KIO)
                    return FALSE;
                since = k32_ms();
            }
            u32 b = o->dos, c = n - done > part ? part : n - done, want = c, all = n;
            u32 e = kio_call(W98RW_FS_WRITE | wait, &b, &c, &all, (const u8 *)buf + done, NULL);
            /* A rejected request can leave ECX at the requested length.
             * A shorter count was committed and advanced the position. */
            if (e && c >= want)
                c = 0;
            if (e == W98RW_E_BUFFER && !done)
                return write_from_device(h, buf, n, put, profile, wait);
            if (all == 1)
                since = k32_ms();   /* it waited for the disk while the others ran */
            done += c;
            if (put)
                *put = done;
            if (e)
                return fail(e == W98RW_E_BUFFER ? ERROR_NOACCESS : dos_err(e));
            if (c < want) {
                if (n > KIO_CHUNK) {
                    write_undo(o->dos, done, size);
                    if (put)
                        *put = 0;
                }
                return fail(ERROR_DISK_FULL);
            }
            /* The cache made room for more data. Between chunks we
             * already pass. At the end only a direct caller can yield,
             * after publishing the count and releasing all pointers. */
            if (wait && !all && done == n)
                k32_pass();
        }
        return TRUE;
    }
    do {
        u32 want = n - done > XB_DATA ? XB_DATA : n - done;
        memcpy(xb, (const u8 *)buf + done, want);
        struct rm r = { 0 };
        r.eax = 0x4000; r.ebx = o->dos; r.ecx = want; r.edx = xb_off(xb);
        if (dos(&r))
            return fail(dos_err(r.eax));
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

/* The way back from video memory, in one piece: a write that does not fit counts as nothing written */
static BOOL write_from_device(HANDLE h, const u8 *buf, DWORD n, LPDWORD put, int profile, u32 wait)
{
    if ((u32)buf < DEVICE_ARENA || IsBadReadPtr(buf, n))
        return fail(ERROR_NOACCESS);
    u8 *tmp = HeapAlloc(GetProcessHeap(), 0, n);
    if (!tmp)
        return fail(ERROR_NOT_ENOUGH_MEMORY);
    memcpy(tmp, buf, n);
    BOOL ok = write_file(h, tmp, n, put, profile, wait);
    DWORD err = GetLastError();
    HeapFree(GetProcessHeap(), 0, tmp);
    SETERR(err);
    return ok;
}

__attribute__((noinline)) EXPORT BOOL WINAPI WriteFile(HANDLE h, LPCVOID buf, DWORD n, LPDWORD put, LPOVERLAPPED ov)
{
    if (!file_obj(h) && slot_is(h))
        return slot_write(h, buf, n, put, ov);
    u32 wait = 0;
    DWORD c = 0;
#if !defined(K32_WRITE_PASS) || K32_WRITE_PASS
    wait = K32_WAITS();             /* Only direct callers below the shared arena. */
#endif
    if (!at_offset(h, ov))
        return write_file(h, buf, n, put, 0, wait);
    BOOL ok = write_file(h, buf, n, &c, 0, wait);
    return at_end(ov, ok, c, put);
}

/* Consume the handle from profile.c. Only multi-chunk kernel transfers
 * can switch. Keep no handle or thread table pointer across a switch. */
LOCALCALL BOOL profile_io(HANDLE h, void *buf, DWORD size, int write)
{
    int watch = size > KIO_CHUNK && kio_of(h);
    DWORD done;
    if (watch) {
        struct thread *t = k32_self();
        if (t->io_file) {
            CloseHandle(h);
            return fail(ERROR_BUSY);
        }
        t->io_file = (u16)(u32)h;
        t->io_owned = 1;
        io_watches++;
    }
    BOOL ok = write ? write_file(h, buf, size, &done, watch, 0)
                    : read_file(h, buf, size, &done, 0, watch);
    DWORD err = ok ? (write ? ERROR_WRITE_FAULT : ERROR_READ_FAULT) : GetLastError();
    if (watch && !k32_self()->io_file)
        return fail(ERROR_INVALID_HANDLE);
    CloseHandle(h);
    if (!ok || done != size)
        return fail(err);
    return TRUE;
}

__attribute__((noinline)) EXPORT DWORD WINAPI SetFilePointer(HANDLE h, LONG dist, PLONG high, DWORD how)
{
    struct hobj *o = h_get(h, H_FILE);
    if (!o)
        return INVALID_SET_FILE_POINTER;
    if (high && *high && *high != -1)
        return fail_all(ERROR_INVALID_PARAMETER);
    if (o->code == KIO) {
        u32 b = o->dos, c = (u32)dist, d = how & 3;
        u32 e = how > 2 ? 1 : kio_call(W98RW_FS_SEEK | K32_WAITS(), &b, &c, &d, NULL, NULL);
        if (e)
            return fail_all(dos_err(e));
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
    if (dos(&r))
        return fail_all(dos_err(r.eax));
    if (high)
        *high = 0;
    SETERR(0);
    return (r.edx & 0xFFFF) << 16 | (r.eax & 0xFFFF);
}

/* file was opened with write access, as far as the kernel knows */
int kio_writable(HANDLE file)
{
    struct kinfo ki = { 0 };
    u32 kh = kio_of(file), mode = 2;
    return !kh || kio_call(W98RW_FS_INFO, &kh, NULL, &mode, &ki, NULL) || (mode & 3);
}

/* W98RW_INFO_CD, W98RW_INFO_FSD or 0 */
u32 kio_reader(u32 kh)
{
    struct kinfo ki = { 0 };
    u32 mode = 0;
    kio_call(W98RW_FS_INFO, &kh, NULL, &mode, &ki, NULL);
    return mode & (W98RW_INFO_CD | W98RW_INFO_FSD);
}

__attribute__((noinline)) EXPORT DWORD WINAPI GetFileSize(HANDLE h, LPDWORD high)
{
    u32 kh = kio_of(h);
    if (kh) {
        struct kinfo ki = { 0 };
        if (kio_call(W98RW_FS_INFO | K32_WAITS(), &kh, NULL, NULL, &ki, NULL))
            return fail_all(ERROR_INVALID_HANDLE);
        if (high)
            *high = 0;
        if (ki.size == INVALID_FILE_SIZE)
            SETERR(0);              /* a size, not a failure; else the last error stays */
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

__attribute__((noinline)) EXPORT BOOL WINAPI SetEndOfFile(HANDLE h)
{
    struct hobj *o = h_get(h, H_FILE);
    if (!o)
        return FALSE;
    if (o->code == KIO) {
        u32 b = o->dos, c = 0;
        u32 e = kio_call(W98RW_FS_WRITE | K32_WAITS(), &b, &c, NULL, NULL, NULL);
        return no_error(dos_err(e));
    }
    struct rm r = { 0 };
    r.eax = 0x4000; r.ebx = o->dos; r.ecx = 0; r.edx = xb_off(xb);
    return !dos(&r);
}

__attribute__((noinline)) EXPORT BOOL WINAPI FlushFileBuffers(HANDLE h)
{
    struct hobj *o = h_get(h, H_FILE);
    if (!o)
        return FALSE;
    if (o->code == KIO) {
        /* others may run until the disk is done, and close h: o is not
         * looked at again */
        u32 b = o->dos;
        u32 e = kio_call(W98RW_FS_COMMIT | K32_WAITS(), &b, NULL, NULL, NULL, NULL);
        return no_error(dos_err(e));
    }
    struct rm r = { 0 };
    r.eax = 0x6800; r.ebx = o->dos;
    /* error 1: a redirected drive without a commit, as a CD-ROM's */
    return !dos(&r) || (r.eax & 0xFFFF) == 1;
}

EXPORT DWORD WINAPI GetFileType(HANDLE h)
{
    if (con_obj(h) >= 0)
        return FILE_TYPE_CHAR;
    if (pipe_is(h))
        return FILE_TYPE_PIPE;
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

EXPORT BOOL WINAPI GetFileTime(HANDLE h, LPFILETIME c, LPFILETIME a, LPFILETIME w)
{
    struct hobj *o = h_get(h, H_FILE);
    if (!o)
        return FALSE;
    FILETIME ft;
    if (o->code == KIO) {
        struct kinfo ki = { 0 };
        FILETIME made, used;
        if (kio_info(o->dos, &ki))
            return fail(ERROR_INVALID_HANDLE);
        file_times(ki.datetime, ki.cdatetime, ki.cms, ki.adate, &made, &used, &ft);
        if (c) *c = made;
        if (a) *a = used;
        if (w) *w = ft;
        return TRUE;
    }
    struct rm r = { 0 };            /* DOS tells the write time only */
    r.eax = 0x5700; r.ebx = o->dos;
    if (dos(&r))
        return fail(dos_err(r.eax));
    dos_to_ft((u16)r.edx, (u16)r.ecx, &ft);
    if (c) *c = ft;
    if (a) *a = ft;
    if (w) *w = ft;
    return TRUE;
}

/* Time ft for a directory entry: *dt date << 16 | time, *ms the 10 ms units
 * on top (up: none, to the next two seconds). 0 with the error set if DOS
 * has no such time. */
static int entry_time(const FILETIME *ft, int up, u32 *dt, u32 *ms)
{
    FILETIME l;
    WORD date, time;
    FileTimeToLocalFileTime(ft, &l);
    if (!FileTimeToDosDateTime(&l, &date, &time))
        return 0;                   /* before it goes up: not the last second of 1979 */
    u64 t = (u64)l.dwHighDateTime << 32 | l.dwLowDateTime;
    u32 rest = (u32)(t % 20000000u) / 100000;
    if (up && rest)
        t += 20000000u, rest = 0;
    l.dwLowDateTime = (DWORD)t;
    l.dwHighDateTime = (DWORD)(t >> 32);
    if (!FileTimeToDosDateTime(&l, &date, &time))
        return 0;
    *dt = (u32)date << 16 | time;
    *ms = rest;
    return 1;
}

/* As on Windows 98 SE (docs/testing/win32.md, "The times of a file"): the
 * times are set one by one up to the first bad one, 0 changes nothing, and
 * the write time goes up to the next two seconds */
EXPORT BOOL WINAPI SetFileTime(HANDLE h, const FILETIME *c, const FILETIME *a, const FILETIME *w)
{
    static const u8 which[3] = { FT_MADE, FT_USED, FT_WRITTEN };
    const FILETIME *ft[3] = { c, a, w };
    struct hobj *o = h_get(h, H_FILE);
    if (!o)                         /* h_get's error if it is no handle at all */
        return (o = h_at(h)) && o->type ? fail(ERROR_ACCESS_DENIED) : FALSE;
    u32 code = o->code, kh = o->dos;
    if (code == KIO && !kio_writable(h))
        return fail(ERROR_ACCESS_DENIED);
    for (int i = 0; i < 3; i++) {
        u32 dt, ms, e = 0;
        if (!ft[i] || (!ft[i]->dwLowDateTime && !ft[i]->dwHighDateTime))
            continue;
        if (!entry_time(ft[i], which[i] == FT_WRITTEN, &dt, &ms))
            return FALSE;
        if (code == KIO) {
            u32 b = kh, dx = which[i];
            e = kio_call(W98RW_FS_SET_TIME, &b, &dt, &dx, (void *)ms, NULL);
        } else if (which[i] == FT_WRITTEN) {    /* DOS takes no other */
            struct rm r = { 0 };
            r.eax = 0x5701; r.ebx = kh; r.ecx = (u16)dt; r.edx = dt >> 16;
            e = dos(&r) ? r.eax & 0xFFFF : 0;
        }
        if (e)
            return fail(dos_err(e));
    }
    return TRUE;
}

/* For W16HOST: INT 21h AH=57h (al) for a Win16 program's file. The rules
 * are DOS's: a handle that only reads may set the times, and they are given
 * as the directory has them. *dt: date << 16 | time, *ms the 10 ms units.
 * 0 or DOS's error. */
EXPORT DWORD WINAPI W98RW_DosFileTime(HANDLE h, DWORD al, DWORD *dt, DWORD *ms)
{
    struct hobj *o = h_get(h, H_FILE);
    if (!o)
        return ERROR_INVALID_HANDLE;
    u32 kh = o->dos, dx = al | FT_DOS, t = *dt;
    if (o->code != KIO) {           /* DOS knows the last write only */
        struct rm r = { 0 };
        if (al > 1)
            return ERROR_INVALID_FUNCTION;
        r.eax = 0x5700 | al; r.ebx = kh; r.ecx = (u16)t; r.edx = t >> 16;
        if (dos(&r))
            return r.eax & 0xFFFF;
        if (!al)
            *dt = r.edx << 16 | (u16)r.ecx;
        return 0;
    }
    u32 e = kio_call(W98RW_FS_SET_TIME, &kh, &t, &dx, (void *)*ms, NULL);
    if (al & 1)                     /* a CD's file: its last write stays what it is, and no error */
        return e == ERROR_INVALID_FUNCTION && al == FT_WRITTEN ? 0 : e;
    if (!e) {
        *dt = t;
        *ms = dx;
    }
    return e;
}

__attribute__((noinline)) EXPORT BOOL WINAPI CopyFileA(LPCSTR from, LPCSTR to, BOOL fail_if_exists)
{
    u32 wait = K32_WAITS();
    HANDLE s = create_file(from, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, OPEN_EXISTING, 0, wait);
    if (s == INVALID_HANDLE_VALUE) {
        if (no_floppy_b(from) || GetLastError() == ERROR_NOT_READY)
            SETERR(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    DWORD attr = GetFileAttributesA(from);
    HANDLE d = create_file(to, GENERIC_WRITE, 0, fail_if_exists ? CREATE_NEW : CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, wait);
    if (d == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        CloseHandle(s);
        return fail(e);
    }
    /* 256 KiB at a time: a transfer that big goes between this buffer and
     * the disk directly, past the kernel's cache (docs/cleanroom/disk.md) */
    DWORD bs = 262144;
    u8 *buf = alloc(bs);
    if (!buf)
        buf = alloc(bs = 32768);
    DWORD error = buf ? 0 : ERROR_NOT_ENOUGH_MEMORY;
    DWORD got, put;
    while (!error) {
        if (!read_file(s, buf, bs, &got, wait, 0)) {
            error = GetLastError();
            if (!error)
                error = ERROR_READ_FAULT;
            break;
        }
        if (!got)
            break;
        if (!write_file(d, buf, got, &put, 0, wait)) {
            error = GetLastError();
            if (!error)
                error = ERROR_WRITE_FAULT;
        } else if (put != got)
            error = ERROR_DISK_FULL;
    }
    release(buf);
    FILETIME ft;
    if (!error && GetFileTime(s, NULL, NULL, &ft))
        SetFileTime(d, NULL, NULL, &ft);
    CloseHandle(s);
    CLOSE_AHEAD(d, wait);
    CloseHandle(d);
    if (error)
        DeleteFileA(to);
    else if (attr != INVALID_FILE_ATTRIBUTES)
        SetFileAttributesA(to, attr & ~FILE_ATTRIBUTE_DIRECTORY);
    FLUSH_BEHIND(wait);
    if (error)
        return fail(error);
    SETERR(0);
    return TRUE;
}

/* ----------------------------------------------- the 16-bit file calls */

static DWORD of_access(UINT mode)
{
    switch (mode & 3) {
    case OF_WRITE: return GENERIC_WRITE;
    case OF_READWRITE: return GENERIC_READ | GENERIC_WRITE;
    }
    return GENERIC_READ;
}

static DWORD of_share(UINT mode)
{
    switch (mode & 0x70) {
    case OF_SHARE_EXCLUSIVE: return 0;
    case OF_SHARE_DENY_WRITE: return FILE_SHARE_READ;
    case OF_SHARE_DENY_READ: return FILE_SHARE_WRITE;
    }
    return FILE_SHARE_READ | FILE_SHARE_WRITE;
}

__attribute__((noinline)) EXPORT HFILE WINAPI _lopen(LPCSTR name, int mode)
{
    HANDLE h = create_file(name, of_access((UINT)mode), of_share((UINT)mode), OPEN_EXISTING, 0, K32_WAITS());
    return h == INVALID_HANDLE_VALUE ? HFILE_ERROR : (HFILE)(UINT_PTR)h;
}

EXPORT HFILE WINAPI _lcreat(LPCSTR name, int attr)
{
    HANDLE h = CreateFileA(name, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                           CREATE_ALWAYS, attr ? (DWORD)attr : FILE_ATTRIBUTE_NORMAL, NULL);
    return h == INVALID_HANDLE_VALUE ? HFILE_ERROR : (HFILE)(UINT_PTR)h;
}

EXPORT LONG WINAPI _llseek(HFILE h, LONG off, int origin)
{
    DWORD r = SetFilePointer((HANDLE)(UINT_PTR)h, off, NULL, (DWORD)origin);
    return r == INVALID_SET_FILE_POINTER ? HFILE_ERROR : (LONG)r;
}

static long legacy_read(HFILE h, LPVOID buf, DWORD n, u32 wait)
{
    DWORD got;
    return read_file((HANDLE)(UINT_PTR)h, buf, n, &got, wait, 0) ? (long)got : HFILE_ERROR;
}

__attribute__((noinline)) EXPORT long WINAPI _hread(HFILE h, LPVOID buf, long n)
{
    return legacy_read(h, buf, (DWORD)n, K32_WAITS());
}

__attribute__((noinline)) EXPORT UINT WINAPI _lread(HFILE h, LPVOID buf, UINT n)
{
    return (UINT)legacy_read(h, buf, n, K32_WAITS());
}

EXPORT long WINAPI _hwrite(HFILE h, LPCCH buf, long n)
{
    DWORD put;
    if (!n)     /* a zero-length write sets the end of the file */
        return SetEndOfFile((HANDLE)(UINT_PTR)h) ? 0 : HFILE_ERROR;
    return WriteFile((HANDLE)(UINT_PTR)h, buf, (DWORD)n, &put, NULL) ? (long)put : HFILE_ERROR;
}

EXPORT UINT WINAPI _lwrite(HFILE h, LPCCH buf, UINT n) { return (UINT)_hwrite(h, buf, (long)n); }

__attribute__((noinline)) EXPORT HFILE WINAPI _lclose(HFILE h)
{
    u32 wait = K32_WAITS();
    CLOSE_AHEAD((HANDLE)(UINT_PTR)h, wait);
    BOOL ok = CloseHandle((HANDLE)(UINT_PTR)h);
    FLUSH_BEHIND(wait);
    return ok ? 0 : HFILE_ERROR;
}

/* OpenFile looks for a name that does not start with a drive, a
 * backslash or a dot where SearchPath does, "DIR\FILE" too (SE; in
 * docs/cleanroom/disk.md). Verite's display driver opens its microcode so. */
static int of_find(const char *name, char *full)
{
    if (!*name || *name == '\\' || *name == '/' || *name == '.' || name[1] == ':')
        return 0;
    return path_find(name, NULL, full);
}

/* a call that failed leaves all but nErrCode as it was (SE) */
static void of_fill(LPOFSTRUCT of, const char *full)
{
    of->cBytes = sizeof *of;
    of->fFixedDisk = 1;
    of->nErrCode = 0;
    u32 n = strlen(full);
    if (n >= sizeof of->szPathName)
        n = sizeof of->szPathName - 1;
    memcpy(of->szPathName, full, n);
    of->szPathName[n] = 0;
}

EXPORT HFILE WINAPI OpenFile(LPCSTR name, LPOFSTRUCT of, UINT style)
{
    char full[MAX_PATH];
    if (!of)
        return HFILE_ERROR;
    if (style & OF_REOPEN)
        name = of->szPathName;
    if ((style & (OF_CREATE | OF_PARSE | OF_REOPEN)) || !of_find(name, full))
        if (!GetFullPathNameA(name, sizeof full, full, NULL))
            strcpy_(full, name);
    if (style & OF_PARSE) {
        of_fill(of, full);
        return 0;
    }
    if (style & OF_DELETE) {
        if (DeleteFileA(full)) {
            of_fill(of, full);
            return 1;
        }
        of->nErrCode = (WORD)GetLastError();
        return HFILE_ERROR;
    }
    HANDLE h;
    if (style & OF_CREATE)
        h = CreateFileA(full, GENERIC_READ | GENERIC_WRITE, of_share(style), NULL, CREATE_ALWAYS,
                        FILE_ATTRIBUTE_NORMAL, NULL);
    else
        h = CreateFileA(full, of_access(style), of_share(style), NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        if (no_floppy_b(full))
            SETERR(ERROR_ACCESS_DENIED);
        of->nErrCode = (WORD)GetLastError();
        return HFILE_ERROR;
    }
    of_fill(of, full);
    FILETIME ft, lt;
    WORD dd, dt;
    if (GetFileTime(h, NULL, NULL, &ft) && FileTimeToLocalFileTime(&ft, &lt) && FileTimeToDosDateTime(&lt, &dd, &dt)) {
        of->Reserved1 = dd;
        of->Reserved2 = dt;
    }
    if (style & OF_EXIST) {     /* only asks: the file is closed again */
        CloseHandle(h);
        return 1;
    }
    return (HFILE)(UINT_PTR)h;
}

/* Byte ranges, as on Windows 98 SE (docs/cleanroom/disk.md): offsets of 32
 * bits, a range of no bytes is always free. DOS's own drives have no locks
 * (no SHARE is loaded): every one is taken there. */
static BOOL range_op(HANDLE h, u32 op, DWORD lo, DWORD hi, DWORD nlo, DWORD nhi)
{
    struct hobj *o = h_get(h, H_FILE);
    if (!o)
        return FALSE;
    if (o->code > KIO)
        return fail(ERROR_INVALID_HANDLE);
    if (hi || nhi)
        return fail(ERROR_INVALID_PARAMETER);
    u32 e = o->code == KIO && nlo ? kio_range(o->dos, op, lo, nlo) : 0;
    return !e || fail(dos_err(e));
}
EXPORT BOOL WINAPI LockFile(HANDLE h, DWORD lo, DWORD hi, DWORD nlo, DWORD nhi)
{
    return range_op(h, W98RW_RANGE_LOCK, lo, hi, nlo, nhi);
}
EXPORT BOOL WINAPI UnlockFile(HANDLE h, DWORD lo, DWORD hi, DWORD nlo, DWORD nhi)
{
    return range_op(h, W98RW_RANGE_UNLOCK, lo, hi, nlo, nhi);
}

EXPORT DWORD WINAPI GetFileAttributesW(LPCWSTR p) { return fail_all(ERROR_CALL_NOT_IMPLEMENTED); }
EXPORT HANDLE WINAPI CreateFileW(LPCWSTR p, DWORD a, DWORD s, LPSECURITY_ATTRIBUTES sa, DWORD c, DWORD f, HANDLE t)
{
    return fail_handle(ERROR_CALL_NOT_IMPLEMENTED);
}

EXPORT BOOL WINAPI GetFileInformationByHandle(HANDLE h, LPBY_HANDLE_FILE_INFORMATION i)
{
    DWORD hi = 0, lo = GetFileSize(h, &hi);
    u32 kh = kio_of(h);
    struct kinfo ki = { 0 };
    if (lo == INVALID_FILE_SIZE && GetLastError() != NO_ERROR)
        return FALSE;
    memset(i, 0, sizeof *i);
    i->dwFileAttributes = GetFileType(h) == FILE_TYPE_DISK ? FILE_ATTRIBUTE_ARCHIVE : FILE_ATTRIBUTE_NORMAL;
    GetFileTime(h, &i->ftCreationTime, &i->ftLastAccessTime, &i->ftLastWriteTime);
    if (kh && !kio_info(kh, &ki)) {
        i->dwFileAttributes = ki.attr ? ki.attr : FILE_ATTRIBUTE_NORMAL;
        i->dwVolumeSerialNumber = ki.serial;
        i->nFileIndexLow = ki.index;
    } else
        GetVolumeInformationA(NULL, NULL, 0, &i->dwVolumeSerialNumber, NULL, NULL, NULL, 0);
    i->nFileSizeHigh = hi;
    i->nFileSizeLow = lo;
    i->nNumberOfLinks = 1;
    return TRUE;
}

