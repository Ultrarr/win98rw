/* KERNEL32.DLL for win98rw: a DOS program that a program started, from the
 * side of the process that runs it (DOSPRMPT.EXE, dos_window in start.c).
 *
 * The DOS program is in a DOS machine of its own (dosvm.c). When a console
 * program started it, this process was given the standard handles the DOS
 * program is to have, and the kernel (kernel/dosstd.c) asks here for what
 * the program reads from them and hands over what it writes. So a pipe or
 * a file works as for any other child, the file pointer is the one the
 * handle's other owners see, and nothing is read ahead from a pipe. At the
 * end the console gets the program's text screen back and the process ends
 * with the DOS program's exit code.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "k32.h"
#include "../../common/vendor/dosstd.h"

struct serve {
    HANDLE h[3];
    struct dosstd_attach at;
    struct dosstd_step st;
    u8 in[0x10000];
    u8 out[DOSSTD_OUT_MAX];
    u16 cells[DOSSTD_COLS * DOSSTD_ROWS];
    u8 scr[16 + 132 * 60 * 2];
};

/* What std handle h is for the DOS program. Without a position a file
 * would start at its beginning. */
static unsigned kind_of(HANDLE h, unsigned *pos, unsigned *size)
{
    if (!h || h == INVALID_HANDLE_VALUE || con_obj(h) >= 0)
        return DOSSTD_CON;
    DWORD t = GetFileType(h);
    if (t == FILE_TYPE_UNKNOWN)
        return DOSSTD_CON;
    if (t != FILE_TYPE_DISK)
        return DOSSTD_PIPE;
    *pos = SetFilePointer(h, 0, NULL, FILE_CURRENT);
    *size = GetFileSize(h, NULL);
    if (*pos == INVALID_SET_FILE_POINTER || *size == INVALID_FILE_SIZE)
        return DOSSTD_PIPE;
    return DOSSTD_FILE;
}

/* What the program wrote: records in the order it wrote them */
static void put_out(struct serve *s)
{
    for (u32 at = 0; at + sizeof(struct dosstd_rec) <= s->st.out_n;) {
        struct dosstd_rec r;
        DWORD done = 0;
        memcpy(&r, s->out + at, sizeof r);
        at += sizeof r;
        HANDLE h = s->h[r.h];
        if (r.seek)
            SetFilePointer(h, (LONG)r.pos, NULL, FILE_BEGIN);
        if (r.n ? !WriteFile(h, s->out + at, r.n, &done, NULL) || done != r.n
                : s->at.kind[r.h] == DOSSTD_FILE && !SetEndOfFile(h))
            s->st.bad |= 1u << r.h;     /* the reader has gone, the disk is full: the program's next write fails */
        at += r.n;
    }
}

/* The input the program waits for, into s->in: how many bytes; *end: there
 * is no more */
static u32 get_in(struct serve *s, u32 want, int *end)
{
    HANDLE h = s->h[0];
    DWORD got = 0;
    u32 n = s->st.in_n, k = 0;
    if (n > sizeof s->in)
        n = sizeof s->in;
    *end = 0;
    if (s->at.kind[0] == DOSSTD_FILE) {
        SetFilePointer(h, (LONG)s->st.in_pos, NULL, FILE_BEGIN);
        if (!ReadFile(h, s->in, n, &got, NULL))
            got = 0;
        *end = got < n;
        return got;
    }
    if (want == DOSSTD_WANT_PEEK && pipe_is(h)) {
        DWORD there = 0;
        if (!PeekNamedPipe(h, NULL, 0, NULL, &there, NULL)) {
            *end = 1;
            return 0;
        }
        if (!there)
            return 0;
    }
    /* a line comes a byte at a time: what is after it is for whoever reads next */
    do {
        if (!ReadFile(h, s->in + k, want == DOSSTD_WANT_LINE ? 1 : n, &got, NULL) || !got) {
            *end = 1;
            break;
        }
        k += got;
    } while (want == DOSSTD_WANT_LINE && s->in[k - 1] != '\r' && k < 255);
    return k;
}

/* DOSPRMPT: DOSCON_* of k32.h, what started this process */
EXPORT DWORD WINAPI W98RW_DosVmConsole(void) { return cur->dos_con; }

/* Runs the program of a VM made by W98RW_DosVmRun until it has ended:
 * its exit code. The caller ends then; the VM is about to. */
EXPORT DWORD WINAPI W98RW_DosVmServe(DWORD vm)
{
    struct serve *s = VirtualAlloc(NULL, sizeof *s, MEM_COMMIT, PAGE_READWRITE);
    u32 b = vm, key = 0, si, n, code = 1, ended = 0;
    if (!s)
        return 1;
    if (cur->dos_con & DOSCON_CHILD)
        for (u32 i = 0; i < 3; i++) {
            s->h[i] = cur->std_h[i];
            s->at.kind[i] = kind_of(s->h[i], &s->at.pos[i], &s->at.size[i]);
        }
    int lent = (cur->dos_con & DOSCON_SHARED) && con_lend(s->cells, &s->at.cx, &s->at.cy);
    if (lent)
        s->at.cells = s->cells;
    si = (u32)&s->at;
    if (k32_vcall(W98RW_DOSSTD_ATTACH, &b, &key, NULL, &si, NULL))
        goto out;
    s->st.out = s->out;
    for (;;) {
        u32 seen = k32_dosstd();
        b = vm;
        si = (u32)&s->st;
        if (k32_vcall(W98RW_DOSSTD_STEP, &b, &key, NULL, &si, NULL))
            break;
        u32 what = s->st.what;
        if (s->st.out_n)
            put_out(s);
        if (what & DOSSTD_GONE)
            break;
        if (what & (DOSSTD_WANT_READ | DOSSTD_WANT_LINE | DOSSTD_WANT_PEEK)) {
            int end;
            n = get_in(s, what & (DOSSTD_WANT_READ | DOSSTD_WANT_LINE | DOSSTD_WANT_PEEK), &end);
            u32 di = (u32)end;
            b = vm;
            si = (u32)s->in;
            if (k32_vcall(W98RW_DOSSTD_INPUT, &b, &key, &n, &si, &di)) {
                n = 0;                  /* no memory for it: the input ends, the program goes on */
                di = 1;
                k32_vcall(W98RW_DOSSTD_INPUT, &b, &key, &n, &si, &di);
            }
        } else if (what & DOSSTD_ENDED) {
            code = s->st.code;
            for (u32 i = 0; i < 3; i++)
                if (s->st.at[i] != ~0u)
                    SetFilePointer(s->h[i], (LONG)s->st.at[i], NULL, FILE_BEGIN);
            if (lent && W98RW_DosVmScreen(vm, s->scr, sizeof s->scr) && (s->scr[3] & 1) &&
                s->scr[1] == DOSSTD_COLS && s->scr[2] == DOSSTD_ROWS)
                con_return(s->cells, s->at.cx, s->at.cy, (const u16 *)(s->scr + 16), s->scr[4], s->scr[5]);
            /* it ends by itself now, and another process may have a VM of the
             * same number before this one is gone */
            dosvm_disown(vm);
            b = vm;
            k32_vcall(W98RW_DOSSTD_DONE, &b, &key, NULL, NULL, NULL);
            /* whoever waits for this process finds the machine gone, with
             * its memory and its open files */
            ended = 1;
        } else if (ended || !s->st.out_n) {
            k32_wait_dosstd(seen);
        }
    }
out:
    VirtualFree(s, 0, MEM_RELEASE);
    return code;
}
