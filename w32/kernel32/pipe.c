/* KERNEL32.DLL for win98rw: anonymous pipes (CreatePipe), as Windows 98
 * has them: a byte stream between a write end and a read end, most often
 * a child's standard output read by its parent.
 *
 * A pipe is a ring buffer in the shared arena, so every process sees the
 * same bytes; its handles are H_PIPE with the pipe's number (+ PIPE_W for
 * the write end). ReadFile returns what is there, waiting only while the
 * pipe is empty and a write end is still open (then ERROR_BROKEN_PIPE,
 * 0 bytes: the writer has gone). WriteFile waits while the pipe is full
 * and fails with ERROR_NO_DATA once no read end is left. Named pipes
 * are Windows NT's: Windows 98 cannot make them either, only open another
 * machine's over the network, which we do not have.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "k32.h"

#define MAX_PIPES 64
#define PIPE_W 0x8000u              /* the handle's reference: the write end */
#define PIPE_DEFAULT 4096           /* the buffer when CreatePipe is asked for 0 */
#define PIPE_MAX 0x10000u

static struct pipe {
    u32 rrefs, wrefs;               /* handles to each end */
    u32 size, head, count;          /* the ring: where reading starts, bytes in it */
    u8 *buf;
    u32 mem_h;
} pipes[MAX_PIPES];

static struct pipe *pipe_of(u16 ref)
{
    u32 i = (ref & ~PIPE_W) - 1u;
    return i < MAX_PIPES && pipes[i].buf ? &pipes[i] : NULL;
}

void pipe_addref(u16 ref)
{
    struct pipe *p = pipe_of(ref);
    if (p) {
        if (ref & PIPE_W)
            p->wrefs++;
        else
            p->rrefs++;
    }
}

void pipe_release(u16 ref)
{
    struct pipe *p = pipe_of(ref);
    if (!p)
        return;
    u32 *n = (ref & PIPE_W) ? &p->wrefs : &p->rrefs;
    if (*n)
        --*n;
    if (!p->rrefs && !p->wrefs) {
        dpmi_free(p->mem_h);
        memset(p, 0, sizeof *p);
    }
    k32_wake(0);                    /* a reader or writer waiting on the other end looks again */
}

EXPORT BOOL WINAPI CreatePipe(PHANDLE r, PHANDLE w, LPSECURITY_ATTRIBUTES sa, DWORD size)
{
    (void)sa;
    if (!r || !w) {
        SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (!size)
        size = PIPE_DEFAULT;
    if (size > PIPE_MAX)
        size = PIPE_MAX;
    int i = 0;
    while (i < MAX_PIPES && pipes[i].buf)
        i++;
    if (i == MAX_PIPES) {
        SETERR(ERROR_TOO_MANY_OPEN_FILES);
        return FALSE;
    }
    struct pipe *p = &pipes[i];
    memset(p, 0, sizeof *p);
    p->buf = shared_alloc((size + 0xFFF) & ~0xFFFu, &p->mem_h);
    if (!p->buf) {
        SETERR(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    p->size = size;
    HANDLE hr = h_new(H_PIPE, (u16)(i + 1));
    if (hr == INVALID_HANDLE_VALUE) {
        dpmi_free(p->mem_h);
        memset(p, 0, sizeof *p);
        SETERR(ERROR_TOO_MANY_OPEN_FILES);
        return FALSE;
    }
    p->rrefs = 1;
    HANDLE hw = h_new(H_PIPE, (u16)((i + 1) | PIPE_W));
    if (hw == INVALID_HANDLE_VALUE) {
        CloseHandle(hr);
        SETERR(ERROR_TOO_MANY_OPEN_FILES);
        return FALSE;
    }
    p->wrefs = 1;
    *r = hr;
    *w = hw;
    return TRUE;
}

/* the pipe behind handle h, 0 if h is none; w: the end it is */
static struct pipe *pipe_handle(HANDLE h, int *w)
{
    int ref = h_ref(h, H_PIPE);
    if (ref <= 0)
        return NULL;
    *w = (ref & PIPE_W) != 0;
    struct pipe *p = pipe_of((u16)ref);
    if (!p)
        SETERR(ERROR_INVALID_HANDLE);
    return p;
}

int pipe_is(HANDLE h)
{
    return h_ref(h, H_PIPE) > 0;
}

static void pipe_copy_out(const struct pipe *p, u8 *to, u32 n)
{
    u32 a = p->size - p->head < n ? p->size - p->head : n;
    memcpy(to, p->buf + p->head, a);
    memcpy(to + a, p->buf, n - a);
}

BOOL pipe_read(HANDLE h, LPVOID buf, DWORD n, LPDWORD got)
{
    int w;
    struct pipe *p = pipe_handle(h, &w);
    if (got)
        *got = 0;
    if (!p)
        return FALSE;
    if (w) {
        SETERR(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    if (!n)
        return TRUE;
    while (!p->count) {
        if (!p->wrefs) {
            SETERR(ERROR_BROKEN_PIPE);
            return FALSE;
        }
        k32_wait(100, 0);
        if (!(p = pipe_handle(h, &w)))
            return FALSE;           /* closed meanwhile */
    }
    u32 k = p->count < n ? p->count : n;
    pipe_copy_out(p, buf, k);
    p->head = (p->head + k) % p->size;
    p->count -= k;
    if (got)
        *got = k;
    k32_wake(0);                    /* room for a waiting writer */
    return TRUE;
}

BOOL pipe_write(HANDLE h, LPCVOID buf, DWORD n, LPDWORD put)
{
    int w;
    struct pipe *p = pipe_handle(h, &w);
    if (put)
        *put = 0;
    if (!p)
        return FALSE;
    if (!w) {
        SETERR(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    DWORD done = 0;
    while (done < n) {
        if (!p->rrefs) {
            SETERR(ERROR_NO_DATA);
            return FALSE;
        }
        u32 room = p->size - p->count;
        if (!room) {
            k32_wait(100, 0);
            if (!(p = pipe_handle(h, &w)))
                return FALSE;
            continue;
        }
        u32 k = n - done < room ? n - done : room;
        u32 at = (p->head + p->count) % p->size;
        u32 a = p->size - at < k ? p->size - at : k;
        memcpy(p->buf + at, (const u8 *)buf + done, a);
        memcpy(p->buf, (const u8 *)buf + done + a, k - a);
        p->count += k;
        done += k;
        if (put)
            *put = done;
        k32_wake(0);                /* data for a waiting reader */
    }
    return TRUE;
}

EXPORT BOOL WINAPI PeekNamedPipe(HANDLE h, LPVOID buf, DWORD n, LPDWORD rd, LPDWORD avail, LPDWORD left)
{
    int w;
    struct pipe *p = pipe_handle(h, &w);
    if (!p) {
        if (h_ref(h, H_PIPE) < 0)
            SETERR(ERROR_INVALID_HANDLE);
        return FALSE;
    }
    if (!w && !p->count && !p->wrefs) {
        SETERR(ERROR_BROKEN_PIPE);
        return FALSE;
    }
    u32 k = buf ? (p->count < n ? p->count : n) : 0;
    if (k)
        pipe_copy_out(p, buf, k);
    if (rd)
        *rd = k;
    if (avail)
        *avail = p->count;
    if (left)
        *left = 0;                  /* byte mode: no messages */
    return TRUE;
}

/* ----------------------------------------------------- named pipes
 * The client's calls, as they fail on Windows 98 SE where no server
 * answers (tools/apiprobe, group "pipes"). */

static BOOL no(DWORD err)
{
    SETERR(err);
    return FALSE;
}

/* a pipe's name, on this machine (\\.\pipe\x) or another (\\host\pipe\x):
 * CreateFile answers ERROR_BAD_NETPATH */
int pipe_name(LPCSTR s)
{
    if (s[0] != '\\' || s[1] != '\\')
        return 0;
    for (s += 2; *s && *s != '\\'; s++)
        ;
    return *s && !cfg_strnicmp(s + 1, "pipe\\", 5);
}

EXPORT BOOL WINAPI WaitNamedPipeA(LPCSTR name, DWORD ms)
{
    return no(name && name[0] == '\\' && name[1] == '\\' ? ERROR_BAD_NETPATH : 253);
}

EXPORT BOOL WINAPI CallNamedPipeA(LPCSTR name, LPVOID in, DWORD nin, LPVOID out, DWORD nout, LPDWORD got, DWORD ms)
{
    return no(name ? ERROR_BAD_NETPATH : ERROR_PATH_NOT_FOUND);
}

/* an anonymous pipe's handle: rd at its read end, wr at its write end; any
 * other handle: ERROR_INVALID_HANDLE */
static BOOL end_error(HANDLE h, DWORD rd, DWORD wr)
{
    int w = 0;
    return pipe_handle(h, &w) ? no(w ? wr : rd) : no(ERROR_INVALID_HANDLE);
}

EXPORT BOOL WINAPI GetNamedPipeInfo(HANDLE h, LPDWORD flags, LPDWORD out, LPDWORD in, LPDWORD max)
{
    return end_error(h, ERROR_INVALID_ACCESS, ERROR_ACCESS_DENIED);
}
EXPORT BOOL WINAPI GetNamedPipeHandleStateA(HANDLE h, LPDWORD state, LPDWORD n, LPDWORD max, LPDWORD ms, LPSTR user,
                                            DWORD size)
{
    return end_error(h, ERROR_INVALID_ACCESS, ERROR_ACCESS_DENIED);
}
EXPORT BOOL WINAPI SetNamedPipeHandleState(HANDLE h, LPDWORD mode, LPDWORD max, LPDWORD ms)
{
    return end_error(h, ERROR_ACCESS_DENIED, ERROR_INVALID_ACCESS);
}
EXPORT BOOL WINAPI TransactNamedPipe(HANDLE h, LPVOID in, DWORD nin, LPVOID out, DWORD nout, LPDWORD got,
                                     LPOVERLAPPED o)
{
    return end_error(h, ERROR_ACCESS_DENIED, ERROR_ACCESS_DENIED);
}
