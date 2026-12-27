/* SPDX-License-Identifier: GPL-2.0-or-later
 * A DOS program that a Win32 process runs in a DOS VM of its own: standard
 * handles that are the process's (files, pipes) and the exit code
 * (docs/testing/dos.md, common/vendor/dosstd.h).
 *
 * Windows 98 runs the DOS programs of a console program in the console's
 * DOS machine, where DOS knows the redirected handles. Here every such
 * program has a VM and a Win32 process that shows its screen (DOSPRMPT).
 * That process has the handles; the VM's first program (dosvm.asm) has an
 * entry of DOS's file table for each, marked as ours, and DOS hands reads
 * and writes of it to the redirector (dstd_redir).
 *
 * The process is a Win32 one, in VM 1, and can only work while no other VM
 * is inside DOS. So a DOS call never waits for it there: before the VM's
 * INT 21h enters DOS, what the call will read is fetched and room is made
 * for what it will write (dstd_int21). Until then the VM waits at the
 * instruction, out of the scheduler, as for a Windows program it starts
 * (winexec.c), and a DPMI client's call goes through the same stub.
 * Output is buffered and taken in the order it was written; the VM does
 * not end before the process has it all. */
#include "kernel.h"
#include "kfs.h"
#include "kfsint.h"
#include "dpmi.h"
#include "../common/vendor/dosstd.h"

#define SFT_STD 0x5453                  /* "ST" at SFT+09h: at +07h which handle of which VM */
#define FILE_AHEAD 4096                 /* read of a file at once */

struct dstd {
    u32 key;
    u8 kind[3];
    u8 bad;                             /* bit per handle that cannot be written */
    u8 fn;                              /* AH of the INT 21h that was let in last */
    u8 req, how;                        /* input: 1 asked for, 2 the process reads it, 3 it is there; DOSSTD_WANT_* */
    u8 eof;                             /* the input ends where the buffer does */
    u8 has_read;
    u8 ended;                           /* 1 the program ended, 2 the process knows */
    u16 code;
    u32 sft[3];                         /* the entries of DOS's file table */
    u32 pos[3], size[3], next[3];
    u32 want;
    u8 *in;                             /* the input buffer: in_n bytes, of a file from in_pos on, of a pipe read up to in_off */
    u32 in_n, in_pos, in_off;
    u8 *out;
    u32 out_n, rec;                     /* bytes in it; the last record's offset + 1, 0 none */
};

enum { RUNS, WAIT_ROOM, WAIT_INPUT, WAIT_HOST };    /* vm.std_wait */
static u32 keys;

static void kick(void)
{
    sched_hint.dosstd++;
    sched_hint.alone = 0;
    vm_wake_next = &vms[0];
}

/* the VM does not run until the process has done its part */
static void hold(struct vm *v, u8 why)
{
    v->std_wait = why;
    kick();
}

/* which of the VM's streams SFT entry s is, or -1 */
static int stream(const struct vm *v, u32 s)
{
    if (!s || !(peek16(V(s + 5)) & 0x8000) || peek16(V(s + 9)) != SFT_STD)
        return -1;
    u32 i = peek16(V(s + 7));
    return i / 4 == v->id && i % 4 < 3 && v->std ? (int)(i % 4) : -1;
}

/* ---------------------------------------------------- before the call */

/* The input an INT 21h is about to read: 0 none, else DOSSTD_WANT_* and
 * how many bytes */
static u32 reads(const struct regs *r, const struct vm *v, u32 *n)
{
    u8 ah = (u8)(r->eax >> 8), al = (u8)r->eax, dl = (u8)r->edx;
    int file = v->std->kind[0] == DOSSTD_FILE;
    *n = 1;
    if (ah == 0x3F) {
        *n = r->ecx & 0xFFFF;
        return *n && stream(v, kfs_lfn_sft(r->ebx & 0xFFFF)) == 0 ? DOSSTD_WANT_READ : 0;
    }
    if (ah == 0x44)                     /* input status: a file's DOS works out itself */
        return al == 6 && !file && stream(v, kfs_lfn_sft(r->ebx & 0xFFFF)) == 0 ? DOSSTD_WANT_PEEK : 0;
    if (ah == 0x0C)                     /* flushes the keyboard, then one of the others */
        ah = al;
    if (ah != 0x01 && (ah < 0x06 || ah > 0x0B) && ah != 0x0A)
        return 0;
    if (ah == 0x09 || (ah == 0x06 && dl != 0xFF) || stream(v, kfs_lfn_sft(0)) != 0)
        return 0;
    if (ah == 0x0A)
        return DOSSTD_WANT_LINE;
    if (ah == 0x06 || ah == 0x0B)
        return file ? 0 : DOSSTD_WANT_PEEK;
    return DOSSTD_WANT_READ;
}

/* the bytes the program can read now, at *p */
static u32 there(const struct dstd *s, const u8 **p)
{
    u32 off = s->in_off;
    if (s->kind[0] == DOSSTD_FILE) {
        off = peek32(V(s->sft[0] + 0x15)) - s->in_pos;
        if (off > s->in_n)
            return 0;
    }
    *p = s->in + off;
    return s->in_n - off;
}

/* the buffer covers the program's place in the file up to its end */
static int at_end(const struct dstd *s)
{
    return s->eof && (s->kind[0] != DOSSTD_FILE ||
                      peek32(V(s->sft[0] + 0x15)) - s->in_pos <= s->in_n);
}

static int enough(const struct dstd *s, u32 how, u32 n)
{
    const u8 *p = NULL;
    u32 k = there(s, &p);
    if (at_end(s))
        return 1;
    if (how == DOSSTD_WANT_LINE) {
        for (u32 i = 0; i < k; i++)
            if (p[i] == '\r' || i >= 254)
                return 1;
        return 0;
    }
    return k >= (s->kind[0] == DOSSTD_FILE ? n : 1);
}

/* the most the call writes to our files; 0: nothing */
static u32 writes(const struct regs *r, const struct vm *v)
{
    u8 ah = (u8)(r->eax >> 8);
    if (ah == 0x40)
        return stream(v, kfs_lfn_sft(r->ebx & 0xFFFF)) > 0 ? (r->ecx & 0xFFFF) + (u32)sizeof(struct dosstd_rec) : 0;
    if (ah == 0x01 || ah == 0x02 || ah == 0x06 || ah == 0x09 || ah == 0x0A || ah == 0x0C)
        return stream(v, kfs_lfn_sft(1)) > 0 ? DOSSTD_OUT_MAX / 2 : 0;
    return 0;
}

/* INT 21h AX=4400h of a pipe: a character device's answer, as on Windows
 * 98 SE (DOS would tell a file's, as the entry is a network file's) */
static int device_info(const struct regs *r, const struct vm *v)
{
    int k = (u16)r->eax == 0x4400 ? stream(v, kfs_lfn_sft(r->ebx & 0xFFFF)) : -1;
    return k >= 0 && v->std->kind[k] == DOSSTD_PIPE ? k : -1;
}

/* V86 INT 21h instruction (r at it): 1 if taken */
int dstd_int21(struct regs *r)
{
    struct vm *v = vm_cur;
    struct dstd *s = v ? v->std : NULL;
    u32 n, how, k;
    if (!s || v->close_req)
        return 0;
    int dev = device_info(r, v);
    if (dev >= 0) {
        SET16(r->eax, dev == 1 ? 0x80E2 : dev == 2 ? 0x80A0 : 0x80A1);
        SET16(r->edx, r->eax);
        r->eflags &= ~EFL_CF;
        r->eip = (u16)(r->eip + 2);
        return 1;
    }
    k = writes(r, v);
    if (k && s->out_n && s->out_n + k > DOSSTD_OUT_MAX) {
        hold(v, WAIT_ROOM);
        vm_yield(r);
        return 1;
    }
    how = reads(r, v, &n);
    if (how && s->req != 3 && !enough(s, how, n)) {
        if (!s->req) {
            s->req = 1;
            s->how = (u8)how;
            s->want = n;
        }
        hold(v, WAIT_INPUT);
        vm_yield(r);
        return 1;
    }
    s->req = 0;
    s->fn = (u8)(r->eax >> 8);
    if (s->fn == 0x0C)
        s->fn = (u8)r->eax;
    if (how && s->kind[0] == DOSSTD_PIPE) {     /* DOS goes by the size when asked for the status */
        const u8 *p;
        u32 pos = peek32(V(s->sft[0] + 0x15));
        poke32(V(s->sft[0] + 0x11), pos + there(s, &p));
    }
    return 0;
}

/* At DOS's INT 21h handler (a DPMI client's call): one that may have to
 * wait is made again at an INT 21h instruction */
void dstd_int21_entry(struct regs *r)
{
    struct vm *v = vm_cur;
    u32 n;
    if (v && v->std && !v->close_req && (device_info(r, v) >= 0 || writes(r, v) || reads(r, v, &n)))
        winx_by_stub(r);
}

/* --------------------------------------------------- the redirector */

static int put(struct dstd *s, u32 h, u32 pos, const u8 *p, u32 n)
{
    struct dosstd_rec c;
    int seek = s->kind[h] == DOSSTD_FILE && pos != s->next[h];
    if ((s->bad >> h & 1) || !s->out)
        return E_ACC;
    if (s->rec && n) {                  /* it goes on where the last record ends */
        memcpy(&c, s->out + s->rec - 1, sizeof c);
        if (c.h == h && c.n && !seek && c.n + n <= 0xFFFF && s->out_n + n <= DOSSTD_OUT_MAX) {
            c.n = (u16)(c.n + n);
            memcpy(s->out + s->rec - 1, &c, sizeof c);
            memcpy(s->out + s->out_n, p, n);
            s->out_n += n;
            s->next[h] = pos + n;
            return 0;
        }
    }
    if (s->out_n + sizeof c + n > DOSSTD_OUT_MAX)
        return E_ACC;                   /* a call that did not come by dstd_int21 */
    if (!s->out_n) {                    /* the process takes it in its next turn, with what comes until then */
        sched_hint.dosstd++;
        sched_hint.alone = 0;
    }
    c.pos = pos;
    c.n = (u16)n;
    c.h = (u8)h;
    c.seek = (u8)seek;
    memcpy(s->out + s->out_n, &c, sizeof c);
    memcpy(s->out + s->out_n + sizeof c, p, n);
    s->rec = s->out_n + 1;
    s->out_n += (u32)sizeof c + n;
    s->next[h] = pos + n;
    return 0;
}

/* INT 2Fh AH=11h with an SFT entry at esdi (kfsdos.c): 1 if it is one of
 * ours, *k the error. dta: the program's buffer */
int dstd_redir(struct regs *r, u8 fn, u32 esdi, u32 dta, int *k)
{
    struct vm *v = vm_cur;
    if (peek16(V(esdi + 9)) != SFT_STD || !(peek16(V(esdi + 5)) & 0x8000))
        return 0;
    int h = stream(v, esdi);
    struct dstd *s = v->std;
    u32 pos = peek32(V(esdi + 0x15)), n = r->ecx & 0xFFFF;
    *k = 0;
    switch (fn) {
    case 0x06: {                        /* close */
        u16 refs = peek16(V(esdi));
        if (refs)
            poke16(V(esdi), --refs);
        if (!refs)
            poke16(V(esdi + 9), 0);
        break;
    }
    case 0x08: {                        /* read */
        const u8 *p = NULL;
        u32 got = h == 0 ? there(s, &p) : 0;
        if (got > n)
            got = n;
        if (got)
            memcpy((void *)V(dta), p, got);
        else if (n && s && (s->fn < 0x0D)) {
            /* a character function at the end of the input */
            poke8(V(dta), s->fn == 0x0A ? '\r' : 0x1A);
            SET16(r->ecx, 1);
            break;
        }
        if (h == 0) {
            s->in_off += got;
            s->has_read = 1;
        }
        poke32(V(esdi + 0x15), pos + got);
        SET16(r->ecx, got);
        break;
    }
    case 0x09:                          /* write */
        *k = v->close_req ? 0 : h <= 0 ? E_ACC : put(s, (u32)h, pos, (const u8 *)V(dta), n);
        if (*k)
            break;
        poke32(V(esdi + 0x15), pos + n);
        if (!n || pos + n > peek32(V(esdi + 0x11)))
            poke32(V(esdi + 0x11), pos + n);
        poke16(V(esdi + 5), (u16)(peek16(V(esdi + 5)) & ~0x40));
        break;
    case 0x21: {                        /* seek from the end: CX:DX */
        u32 np = peek32(V(esdi + 0x11)) + ((r->ecx & 0xFFFF) << 16 | (r->edx & 0xFFFF));
        poke32(V(esdi + 0x15), np);
        SET16(r->eax, np);
        SET16(r->edx, np >> 16);
        break;
    }
    }
    return 1;
}

/* ------------------------------------------ the VM's first program */

/* INT 2Fh AX=D919h-D91Bh, from dosvm.asm: 0 or an error for AX
 *   19h waits (8: not yet) until the VM's process has said what the
 *       standard handles are: BX = bit per handle that is not the VM's own
 *   1Ah BX = a handle just opened, CX = 0-2: it becomes that standard
 *       handle, for the programs run from here on
 *   1Bh BX = the program's exit code: waits (8) until the process has it */
u32 dstd_api(u32 fn, struct regs *r)
{
    struct vm *v = vm_cur;
    struct dstd *s = v->std;
    if (v->id == 1)
        return 1;
    if (fn == 0x19) {
        u32 m = 0;
        if (!s) {
            hold(v, WAIT_HOST);
            return 8;
        }
        for (u32 i = 0; i < 3; i++)
            m |= (u32)(s->kind[i] != DOSSTD_CON) << i;
        SET16(r->ebx, m);
        return 0;
    }
    if (!s)
        return 0;                       /* its process is gone */
    if (fn == 0x1A) {
        static const char *const names[3] = { "C:\\STDIN", "C:\\STDOUT", "C:\\STDERR" };
        u32 h = r->ebx & 0xFFFF, i = r->ecx & 0xFFFF, e = kfs_lfn_sft(h);
        if (!e || i > 2 || s->sft[i])
            return 6;
        uptr psp = (uptr)vm_psp() << 4, own = psp + 0x18;
        u32 jft = LIN(peek16(V(psp + 0x36)), peek16(V(psp + 0x34)));
        if (jft != own) {               /* a table elsewhere may be VM 1's too: 20 handles of its own */
            for (u32 k = 0; k < 20; k++)
                poke8(V(own + k), h == k || peek16(V(psp + 0x32)) <= k ? 0xFF : peek8(V(jft + k)));
            poke8(V(own + i), peek8(V(jft + h)));
            poke8(V(jft + h), 0xFF);
            poke16(V(psp + 0x32), 20);
            poke16(V(psp + 0x34), 0x18);
            poke16(V(psp + 0x36), (u16)(psp >> 4));
        } else {
            /* what was there stays open: VM 1 counts on it */
            poke8(V(own + i), peek8(V(own + h)));
            poke8(V(own + h), 0xFF);
        }
        kfs_sft_fill(e, names[i], 2, SFT_STD, v->id * 4 + i, 0x20, 0, s->size[i]);
        poke32(V(e + 0x15), s->pos[i]);
        s->sft[i] = e;
        return 0;
    }
    if (s->ended == 2 || v->close_req)
        return 0;
    s->ended = 1;
    s->code = (u16)r->ebx;
    hold(v, WAIT_HOST);
    return 8;
}

/* The VM ends: whatever its programs left open is closed */
void dstd_vm_gone(struct vm *v)
{
    struct dstd *s = v->std;
    v->std_wait = RUNS;
    if (!s)
        return;
    for (u32 i = 0; i < 3; i++)
        if (s->sft[i] && stream(v, s->sft[i]) == (int)i) {
            poke16(V(s->sft[i]), 0);
            poke16(V(s->sft[i] + 9), 0);
        }
    v->std = NULL;
    if (s->in)
        heap_free(s->in);
    if (s->out)
        heap_free(s->out);
    heap_free(s);
    kick();
}

/* ------------------------------------------------------- the process */

static u32 attach(struct vm *v, const struct dosstd_attach *a, u32 *key)
{
    if (v->std)
        return E_ACC;
    if (a->cells && !mm_user_ok((uptr)a->cells, DOSSTD_COLS * DOSSTD_ROWS * 2, 0))
        return 87;
    struct dstd *s = heap_alloc(sizeof *s, 1);
    if (!s)
        return 8;
    int out = 0;
    for (u32 i = 0; i < 3; i++) {
        s->kind[i] = a->kind[i] > DOSSTD_PIPE ? DOSSTD_CON : (u8)a->kind[i];
        if (s->kind[i] == DOSSTD_FILE) {
            s->pos[i] = s->next[i] = a->pos[i];
            s->size[i] = a->size[i];
        }
        out |= i && s->kind[i];
    }
    if (out && !(s->out = heap_alloc(DOSSTD_OUT_MAX, 0))) {
        heap_free(s);
        return 8;
    }
    if (a->cells)
        vm_text_start(v, a->cells, a->cx, a->cy);
    *key = s->key = ++keys;
    v->std = s;
    v->std_wait = RUNS;
    vm_wake_next = v;
    return 0;
}

static u32 step(struct vm *v, struct dosstd_step *t)
{
    struct dstd *s = v->std;
    if (!mm_user_ok((uptr)t->out, DOSSTD_OUT_MAX, 1))
        return 87;
    s->bad = (u8)t->bad;
    t->what = 0;
    t->out_n = s->out_n;
    if (s->out_n)
        memcpy(t->out, s->out, s->out_n);
    s->out_n = s->rec = 0;
    if (v->std_wait == WAIT_ROOM)
        v->std_wait = RUNS;
    if (s->req == 1) {
        s->req = 2;
        t->what = s->how;
        t->in_n = s->want;
        t->in_pos = 0;
        if (s->kind[0] == DOSSTD_FILE) {
            t->in_pos = peek32(V(s->sft[0] + 0x15));
            if (t->in_n < FILE_AHEAD)
                t->in_n = FILE_AHEAD;
        }
    }
    if (s->ended == 1) {
        t->what |= DOSSTD_ENDED;
        t->code = s->code;
        for (u32 i = 0; i < 3; i++) {
            t->at[i] = ~0u;
            if (s->kind[i] == DOSSTD_FILE && s->sft[i]) {
                u32 pos = peek32(V(s->sft[i] + 0x15));
                if (i ? pos != s->next[i] : s->has_read || pos != s->pos[0])
                    t->at[i] = pos;
            }
        }
    }
    return 0;
}

static u32 input(struct vm *v, uptr p, u32 n, int eof)
{
    struct dstd *s = v->std;
    if (s->req != 2)
        return E_ACC;
    if (n > 0x10000 || !mm_user_ok(p, n, 0))
        return 87;
    u32 keep = 0;
    if (s->kind[0] == DOSSTD_PIPE) {    /* what is left of the last answer stays before it */
        keep = s->in_n - s->in_off;
        if (keep && s->in_off)
            for (u32 i = 0; i < keep; i++)
                s->in[i] = s->in[s->in_off + i];
        s->in_off = 0;
    }
    if (keep + n > (s->in ? heap_size(s->in) : 0)) {
        u32 room = keep + n < FILE_AHEAD ? FILE_AHEAD : keep + n;
        u8 *b = s->in ? heap_realloc(s->in, room, 0) : heap_alloc(room, 0);
        if (!b)
            return 8;
        s->in = b;
    }
    memcpy(s->in + keep, (const void *)p, n);
    s->in_n = keep + n;
    if (s->kind[0] == DOSSTD_FILE)
        s->in_pos = peek32(V(s->sft[0] + 0x15));
    s->eof = (u8)eof;
    s->req = 3;
    if (v->std_wait == WAIT_INPUT)
        v->std_wait = RUNS;
    vm_wake_next = v;
    return 0;
}

void dstd_vendor_call(struct regs *r)
{
    u32 id = r->ebx, e = 0;
    uptr p = dpmi_sel_base((u16)r->ds) + r->esi;
    struct vm *v = id > 1 && id <= MAX_VMS && vm_alive(&vms[id - 1]) ? &vms[id - 1] : NULL;
    u32 fn = r->eax;
    if (fn != W98RW_DOSSTD_ATTACH && (!v || !v->std || v->std->key != r->ecx)) {
        if (fn == W98RW_DOSSTD_STEP && mm_user_ok(p, sizeof(struct dosstd_step), 1)) {
            struct dosstd_step *t = (struct dosstd_step *)p;
            t->what = DOSSTD_GONE;
            t->out_n = 0;
        } else
            e = 6;
        r->eax = e;
        return;
    }
    switch (fn) {
    case W98RW_DOSSTD_ATTACH:
        e = !v ? 6 : !mm_user_ok(p, sizeof(struct dosstd_attach), 0) ? 87 :
            attach(v, (const struct dosstd_attach *)p, &r->ecx);
        break;
    case W98RW_DOSSTD_STEP:
        e = !mm_user_ok(p, sizeof(struct dosstd_step), 1) ? 87 : step(v, (struct dosstd_step *)p);
        break;
    case W98RW_DOSSTD_INPUT:
        e = input(v, p, r->edx, r->edi & 1);
        break;
    case W98RW_DOSSTD_DONE:
        v->std->ended = 2;
        v->std_wait = RUNS;
        vm_wake_next = v;
        break;
    default:
        e = 1;
    }
    r->eax = e;
}
