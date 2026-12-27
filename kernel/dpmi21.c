/* SPDX-License-Identifier: GPL-2.0-or-later
 * INT 21h translation for 16-bit clients, part of the DPMI host (dpmi.h).
 *
 * A 16-bit client of a DOS VM calls DOS in protected mode with pointers
 * that are selector:offset, as under Windows, whose DPMI host translates
 * these calls (the "MS-DOS" extensions; Borland's RTM passes its
 * program's file calls on unchanged when it finds them). The host copies
 * what a call reads to a buffer in the client's private DOS memory
 * (privseg:0000, XB bytes), runs DOS on it there and copies what DOS
 * wrote back. Reads and writes bigger than the buffer go in parts. Calls
 * without pointers go to DOS as they are. The DTA set with 1Ah stays the
 * client's: find calls copy DOS's DTA to it (and from it, 4Fh). */
#include "dpmi.h"
#include "kfs.h"
#include "bootinfo.h"

#define XB 0x1000u
#define XB2 0x200u                  /* the second buffer of calls that take two */
enum { X_DOLLAR = 1, X_STR_DX, X_STR_SI, X_READ, X_WRITE, X_CWD, X_FIND, X_FNEXT, X_RENAME,
       X_TEMP, X_TRUENAME, X_COUNTRY, X_PARSE, X_IOBLK, X_LFIND, X_LFNEXT, X_LSHORT,
       X_LCWD, X_LVOL, X_LINFO, X_EXEC };
#define P_DX 1
#define P_SI 2
#define P_DI 4
/* the registers each kind holds pointers in (the client keeps its own) */
static const u8 xl_ptrs[] = {
    0, P_DX, P_DX, P_SI, P_DX, P_DX, P_SI, P_DX, 0, P_DX | P_DI,
    P_DX, P_SI | P_DI, P_DX, P_SI | P_DI, P_DX, P_DX | P_DI, P_DI, P_SI | P_DI,
    P_SI, P_DI, P_DX, P_DX };

static uptr xb(void) { return (uptr)H->cl.privseg << 4; }

/* n bytes of the client at sel:off to or from lin; 0 if it cannot */
static int xl_copy(u16 sel, u32 off, uptr lin, u32 n, int out)
{
    uptr c = sel_ptr(sel, off);
    if (!n)
        return 1;
    if (!client_mem(c, n, out))
        return 0;
    if (out)
        memcpy((void *)c, (const void *)lin, n);
    else
        memcpy((void *)lin, (const void *)c, n);
    return 1;
}

/* an ASCIZ string (at most max bytes with the NUL, or up to a '$') */
static int xl_str(u16 sel, u32 off, uptr lin, u32 max, char end)
{
    uptr c = sel_ptr(sel, off);
    for (u32 i = 0; i < max; i++) {
        if (!client_mem(c + i, 1, 0))
            return 0;
        u8 b = peek8(c + i);
        poke8(lin + i, b);
        if (b == (u8)end)
            return 1;
    }
    poke8(lin + max - 1, (u8)end);
    return 1;
}

/* a string DOS wrote to lin back to the client (with its NUL) */
static void xl_str_out(u16 sel, u32 off, uptr lin, u32 max)
{
    u32 n = 0;
    while (n < max - 1 && peek8(lin + n))
        n++;
    xl_copy(sel, off, lin, n + 1, 1);
}

static uptr dos_dta(void)
{
    if (!boot.sda_seg)
        return 0;
    u32 d = peek32(((uptr)boot.sda_seg << 4) + boot.sda_off + 0x0C);
    return ((d >> 16) << 4) + (d & 0xFFFF);
}

static int xl_kind(const struct regs *r)
{
    u8 ah = (u8)(r->eax >> 8), al = (u8)r->eax;
    switch (ah) {
    case 0x09: return X_DOLLAR;
    case 0x29: return X_PARSE;
    case 0x38: return LO16(r->edx) != 0xFFFF ? X_COUNTRY : 0;
    case 0x39: case 0x3A: case 0x3B: case 0x3C: case 0x3D: case 0x41: case 0x43: case 0x5B:
        return X_STR_DX;
    case 0x3F: return X_READ;
    case 0x40: return X_WRITE;
    case 0x44:
        return al == 2 || al == 4 ? X_READ : al == 3 || al == 5 ? X_WRITE :
               al == 0x0C || al == 0x0D ? X_IOBLK : 0;
    case 0x47: return X_CWD;
    case 0x4B: return al == 0 ? X_EXEC : 0;
    case 0x4E: return X_FIND;
    case 0x4F: return X_FNEXT;
    case 0x56: return X_RENAME;
    case 0x5A: return X_TEMP;
    case 0x60: return X_TRUENAME;
    case 0x6C: return X_STR_SI;
    case 0x71:
        switch (al) {
        case 0x39: case 0x3A: case 0x3B: case 0x41: case 0x43: return X_STR_DX;
        case 0x47: return X_LCWD;
        case 0x4E: return X_LFIND;
        case 0x4F: return X_LFNEXT;
        case 0x56: return X_RENAME;
        case 0x60: return X_LSHORT;
        case 0x6C: return X_STR_SI;
        case 0xA0: return X_LVOL;
        case 0xA6: return X_LINFO;
        }
    }
    return 0;
}

static void xl_finish(struct regs *r, u32 ax, int cf)
{
    SET16(r->eax, ax);
    set_cf(r, cf);
    if (H->xl.stub)
        pm_pop_iret(r, 0);
}

static void done_xl(struct regs *r, const struct regs *v, struct ctx *c);

/* the next part of a read or write; 0 if DOS could not be called */
static int xl_part(struct regs *r)
{
    u32 n = H->xl.total - H->xl.done;
    if (n > XB)
        n = XB;
    H->xl.chunk = n;
    if (H->xl.op == X_WRITE && !xl_copy((u16)r->ds, LO16(r->edx) + H->xl.done, xb(), n, 0))
        return -1;
    if (!reflect_int(r, 0x21, done_xl))
        return 0;
    SET16(r->ecx, n);
    SET16(r->edx, 0);
    dstd_int21_entry(r);            /* as reflect21 */
    return 1;
}

static void done_xl(struct regs *r, const struct regs *v, struct ctx *c)
{
    (void)c;
    u8 op = H->xl.op;
    int cf = v->eflags & EFL_CF;
    u32 ax = LO16(v->eax);
    if (dpmi_trace > 0)
        kprintf("dpmi:  -> ax=%x bx=%x cx=%x dx=%x cf=%u (translated)\n", v->eax, v->ebx, v->ecx, v->edx, cf);
    if (op == X_READ || op == X_WRITE) {
        if (!cf) {
            if (ax > H->xl.chunk)
                ax = H->xl.chunk;
            if (op == X_READ && !xl_copy((u16)r->ds, LO16(r->edx) + H->xl.done, xb(), ax, 1)) {
                xl_finish(r, 5, 1);
                return;
            }
            H->xl.done += ax;
            int more = ax == H->xl.chunk && H->xl.done < H->xl.total && (u8)(r->eax >> 8) != 0x44;
            if (more) {
                int k = xl_part(r);
                if (k > 0)
                    return;
            }
        }
        if (cf && !H->xl.done) {
            xl_finish(r, ax, 1);
            return;
        }
        xl_finish(r, H->xl.done, 0);
        return;
    }
    u8 pr = xl_ptrs[op];
    if (op != X_EXEC)
        r->ebx = v->ebx;
    r->ecx = v->ecx;
    if (!(pr & P_DX))
        r->edx = v->edx;
    if (!(pr & P_SI))
        r->esi = v->esi;
    if (!(pr & P_DI))
        r->edi = v->edi;
    r->ebp = v->ebp;
    r->eflags = (r->eflags & ~FLAG_MASK) | (v->eflags & FLAG_MASK);
    uptr b = xb();
    u16 ds = (u16)r->ds, es = (u16)r->es;
    if (!cf)
        switch (op) {
        case X_CWD: xl_copy(ds, LO16(r->esi), b, 64, 1); break;
        case X_FIND: case X_FNEXT: {
            uptr d = dos_dta();
            if (H->dta_sel && d)
                xl_copy(H->dta_sel, H->dta_off, d, 43, 1);
            break;
        }
        case X_TEMP: xl_str_out(ds, LO16(r->edx), b, XB2); break;
        case X_TRUENAME: xl_str_out(es, LO16(r->edi), b + XB2, 128); break;
        case X_COUNTRY: xl_copy(ds, LO16(r->edx), b, 34, 1); break;
        case X_IOBLK: xl_copy(ds, LO16(r->edx), b, H->xl.total, 1); break;
        case X_LFIND: case X_LFNEXT: xl_copy(es, LO16(r->edi), b + XB2, 318, 1); break;
        case X_LSHORT: xl_str_out(es, LO16(r->edi), b + XB2, 261); break;
        case X_LCWD: xl_str_out(ds, LO16(r->esi), b, 261); break;
        case X_LVOL: xl_copy(es, LO16(r->edi), b + XB2, H->xl.total, 1); break;
        case X_LINFO: xl_copy(ds, LO16(r->edx), b, 52, 1); break;
        }
    if (op == X_PARSE) {
        xl_copy(es, LO16(r->edi), b + XB2, H->xl.fcb, 1);
        SET16(r->esi, LO16(r->esi) + LO16(v->esi));
    }
    r->eax = v->eax;
    if (H->xl.stub)
        pm_pop_iret(r, 0);
}

/* INT 21h of a 16-bit DOS client that takes pointers: translated (1),
 * done or on its way to DOS; 0 for DOS as it is. stub: the client chained
 * to the host's default handler (its IRET frame is on its stack). */
int xl_call(struct regs *r, int stub)
{
    if (!DOSHOST || H->cl.bits32 || !H->cl.privseg)
        return 0;
    u8 ah = (u8)(r->eax >> 8);
    H->xl.stub = (u8)stub;
    if (ah == 0x1A) {               /* set DTA: the client's own */
        H->dta_sel = (u16)r->ds;
        H->dta_off = LO16(r->edx);
        if (stub)
            pm_pop_iret(r, 0);
        return 1;
    }
    if (ah == 0x2F) {               /* get DTA */
        if (H->dta_sel) {
            r->es = H->dta_sel;
            SET16(r->ebx, H->dta_off);
        } else if (boot.sda_seg) {
            u32 d = peek32(((uptr)boot.sda_seg << 4) + boot.sda_off + 0x0C);
            u16 sel = seg_sel((u16)(d >> 16));
            r->es = sel ? sel | 3 : 0;
            SET16(r->ebx, d);
        }
        if (stub)
            pm_pop_iret(r, 0);
        return 1;
    }
    int op = xl_kind(r);
    if (!op)
        return 0;
    H->xl.op = (u8)op;
    uptr b = xb();
    u16 ds = (u16)r->ds, es = (u16)r->es;
    u32 dx = LO16(r->edx), si = LO16(r->esi), di = LO16(r->edi);
    if (op == X_READ || op == X_WRITE) {
        H->xl.total = LO16(r->ecx);
        H->xl.done = 0;
        int k = xl_part(r);
        if (k < 0)
            xl_finish(r, 5, 1);
        else if (!k)
            client_terminate(r, 0xFF);
        return 1;
    }
    int ok = 1;
    switch (op) {
    case X_DOLLAR: ok = xl_str(ds, dx, b, XB, '$'); break;
    case X_STR_DX: case X_FIND: case X_TEMP: case X_LFIND: case X_LVOL:
        ok = xl_str(ds, dx, b, XB2, 0); break;
    case X_STR_SI: case X_TRUENAME: case X_LSHORT: ok = xl_str(ds, si, b, XB2, 0); break;
    case X_RENAME: ok = xl_str(ds, dx, b, XB2, 0) && xl_str(es, di, b + XB2, XB2, 0); break;
    case X_FNEXT: {
        uptr d = dos_dta();
        if (H->dta_sel && d)
            ok = xl_copy(H->dta_sel, H->dta_off, d, 43, 0);
        break;
    }
    case X_LFNEXT: ok = xl_copy(es, di, b + XB2, 318, 0); break;
    case X_EXEC: {
        /* the parameter block's environment selector and far pointers
         * (command tail, two FCBs): their data in the buffer, the
         * environment as its segment (0: the caller's) */
        u32 pb = LO16(r->ebx), xp = b + 0x300;
        u16 w[7];
        ok = xl_str(ds, dx, b, XB2, 0) && xl_copy(es, pb, (uptr)w, sizeof w, 0);
        if (!ok)
            break;
        u64 *d = (w[0] & ~3) ? sel_desc(w[0]) : NULL;
        poke16(xp, d && desc_base(*d) < 0x100000 && !(desc_base(*d) & 15) ? (u16)(desc_base(*d) >> 4) : 0);
        static const u16 at[3] = { XB2, 0x280, 0x2C0 }, len[3] = { 128, 37, 37 };
        for (u32 k = 0; k < 3; k++) {
            uptr q = b + at[k];
            memset((void *)q, 0, len[k]);
            if (w[2 + 2 * k] & ~3) {
                u32 n = 0;      /* what of it can be read */
                while (n < len[k] && client_mem(sel_ptr(w[2 + 2 * k], w[1 + 2 * k] + n), 1, 0))
                    n++;
                xl_copy(w[2 + 2 * k], w[1 + 2 * k], q, n, 0);
            }
            poke16(xp + 2 + 4 * k, at[k]);
            poke16(xp + 4 + 4 * k, H->cl.privseg);
        }
        break;
    }
    case X_PARSE:
        ok = xl_str(ds, si, b, 0x100, 0) && xl_copy(es, di, b + XB2, 1, 0);
        H->xl.fcb = ok && peek8(b + XB2) == 0xFF ? 44 : 37;
        ok = ok && xl_copy(es, di, b + XB2, H->xl.fcb, 0);
        break;
    case X_IOBLK: {
        u32 n = 0;
        while (n < 256 && client_mem(sel_ptr(ds, dx + n), 1, 0))
            n++;
        H->xl.total = n;
        ok = xl_copy(ds, dx, b, n, 0);
        break;
    }
    }
    if (op == X_LVOL)
        H->xl.total = LO16(r->ecx) > XB - XB2 ? XB - XB2 : LO16(r->ecx);
    if (!ok) {
        xl_finish(r, op == X_LFNEXT || op == X_PARSE || op == X_IOBLK ? 9 : 3, 1);
        return 1;
    }
    if (!reflect_int(r, 0x21, done_xl)) {
        client_terminate(r, 0xFF);
        return 1;
    }
    u8 pr = xl_ptrs[op];
    if (pr & P_DX)
        SET16(r->edx, 0);
    if (pr & P_SI)
        SET16(r->esi, 0);
    if (pr & P_DI)
        SET16(r->edi, XB2);
    if (op == X_LVOL) {
        SET16(r->edx, 0);
        SET16(r->ecx, H->xl.total);
    }
    if (op == X_EXEC)
        SET16(r->ebx, 0x300);       /* ES = privseg already */
    if (ah == 0x71)
        lfn_int21_entry(r);         /* as reflect21 */
    else if (op == X_EXEC)
        winx_int21_entry(r);
    else
        dstd_int21_entry(r);
    return 1;
}

