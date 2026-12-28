/* DMIME.DLL: standard MIDI files (formats 0 and 1) read into what the
 * sequence, tempo, time signature and system exclusive tracks hold.
 * Ticks become music time (DMUS_PPQ per quarter note), note on and off
 * pairs become notes with durations, a program change carries the bank
 * selected before it on its channel, and a channel that plays notes
 * before any program change gets program 0 at the start, as a GM band
 * would set it.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "dmime.h"

struct grow {
    void *p;
    u32 n, cap, sz;
};
static void *grow_add(struct grow *g)
{
    if (g->n == g->cap) {
        u32 c = g->cap ? g->cap * 2 : 64;
        if (c <= g->cap || c > 0x7fffffffu / g->sz)
            return NULL;
        void *p = mem_grow(g->p, c * g->sz);
        if (!p)
            return NULL;
        g->p = p;
        g->cap = c;
    }
    return (u8 *)g->p + g->n++ * g->sz;
}

static u32 varlen(const u8 **p, const u8 *end)
{
    u32 v = 0;
    for (int i = 0; i < 4 && *p < end; i++) {
        u8 b = *(*p)++;
        v = v << 7 | (b & 0x7F);
        if (!(b & 0x80))
            break;
    }
    return v;
}

/* Every item starts with MUSIC_TIME. For the sequence also put
 * bank and controller changes before programs and programs before notes. */
static int ev_cmp(const void *left, const void *right, int sequence)
{
    MUSIC_TIME x = *(const MUSIC_TIME *)left, y = *(const MUSIC_TIME *)right;
    if (x != y)
        return x < y ? -1 : 1;
    if (!sequence)
        return 0;
    const struct sevt *a = left, *b = right;
    int ka = a->patch ? 1 : (a->st & 0xF0) == 0x90 ? 2 : 0;
    int kb = b->patch ? 1 : (b->st & 0xF0) == 0x90 ? 2 : 0;
    return ka - kb;
}

/* A stable merge sort across SMF tracks. Skip ordered runs. */
static int ev_sort(struct grow *g, int sequence)
{
    u8 *a = g->p, *tmp = NULL;
    u32 sz = g->sz, n = g->n;
    for (u32 w = 1; w < n; w *= 2)
        for (u32 lo = 0; lo < n - w; lo += 2 * w) {
            u32 mid = lo + w, hi = lo + 2 * w < n ? lo + 2 * w : n, i = lo, j = mid, k = 0;
            if (ev_cmp(a + (mid - 1) * sz, a + mid * sz, sequence) <= 0)
                continue;
            if (!tmp && !(tmp = mem_alloc(n * sz)))
                return 0;
            while (i < mid && j < hi) {
                u32 next = ev_cmp(a + j * sz, a + i * sz, sequence) < 0 ? j++ : i++;
                memcpy(tmp + k++ * sz, a + next * sz, sz);
            }
            /* A remaining right tail is already in place. */
            if (i < mid) {
                memcpy(tmp + k * sz, a + i * sz, (mid - i) * sz);
                k += mid - i;
            }
            memcpy(a + lo * sz, tmp, k * sz);
        }
    mem_free(tmp);
    return 1;
}

HRESULT smf_parse(const u8 *mem, u32 size, struct smf *out)
{
    memset(out, 0, sizeof *out);
    if (size < 14 || memcmp(mem, "MThd", 4) || be32(mem + 4) < 6)
        return DMUS_E_UNSUPPORTED_STREAM;
    u32 hlen = be32(mem + 4);
    if (hlen > size - 8)
        return DMUS_E_INVALIDFILE;
    u16 ntrk = be16(mem + 10), div = be16(mem + 12);
    u32 ppq = div;
    int smpte = 0;
    if (div & 0x8000) {
        /* SMPTE frames: ticks per second, played as quarter notes at 120 */
        u32 fps = (u32)(-(signed char)(div >> 8)), tpf = div & 0xFF;
        ppq = fps * tpf / 2;
        smpte = 1;
    }
    if (!ppq)
        return DMUS_E_INVALIDFILE;
    struct grow ev = { .sz = sizeof(struct sevt) }, lk = { .sz = sizeof(u32) }, tp = { .sz = sizeof(DMUS_IO_TEMPO_ITEM) },
                ts = { .sz = sizeof(DMUS_IO_TIMESIGNATURE_ITEM) }, sx = { .sz = sizeof(struct sysx) };
    u32 pos = 8 + hlen;
    MUSIC_TIME len = 0;
    for (u32 t = 0; t < ntrk && size - pos >= 8; t++) {
        u32 clen = be32(mem + pos + 4);
        const u8 *p = mem + pos + 8, *end = p + (clen < size - pos - 8 ? clen : size - pos - 8);
        int isTrk = !memcmp(mem + pos, "MTrk", 4);
        pos = (u32)(end - mem);
        if (!isTrk) {
            t--;
            continue;
        }
        /* open notes per channel and key: event index + 1, the newest
         * first, older ones chained through lk */
        u32 open[16][128];
        memset(open, 0, sizeof open);
        u64 tick = 0;
        u8 run = 0;
        while (p < end) {
            tick += varlen(&p, end);
            MUSIC_TIME mt = (MUSIC_TIME)(tick * DMUS_PPQ / ppq);
            if (p >= end)
                break;
            u8 st = *p;
            if (st & 0x80)
                p++;
            else if (run)
                st = run;
            else
                break;
            if (st == 0xFF) {
                if (p >= end)
                    break;
                u8 type = *p++;
                u32 n = varlen(&p, end);
                if (n > (u32)(end - p))
                    n = (u32)(end - p);
                if (type == 0x51 && n >= 3 && !smpte) {
                    u32 us = (u32)p[0] << 16 | (u32)p[1] << 8 | p[2];
                    DMUS_IO_TEMPO_ITEM *e = us ? grow_add(&tp) : NULL;
                    if (us && !e)
                        goto oom;
                    if (e) {
                        e->lTime = mt;
                        e->dblTempo = 60000000.0 / us;
                    }
                } else if (type == 0x58 && n >= 2) {
                    DMUS_IO_TIMESIGNATURE_ITEM *e = grow_add(&ts);
                    if (!e)
                        goto oom;
                    e->lTime = mt;
                    e->bBeatsPerMeasure = p[0] ? p[0] : 4;
                    e->bBeat = (u8)(p[1] < 8 ? 1 << p[1] : 4);
                    e->wGridsPerBeat = 4;
                } else if (type == 0x2F)
                    n = end - p;
                p += n;
                if (mt > len)
                    len = mt;
                continue;
            }
            if (st == 0xF0 || st == 0xF7) {
                u32 n = varlen(&p, end);
                if (n > (u32)(end - p))
                    n = (u32)(end - p);
                struct sysx *e = grow_add(&sx);
                if (!e)
                    goto oom;
                e->mt = mt;
                e->len = n + (st == 0xF0);
                e->data = mem_alloc(e->len);
                if (!e->data)
                    goto oom;
                u8 *d = e->data;
                if (st == 0xF0)
                    *d++ = 0xF0;
                memcpy(d, p, n);
                p += n;
                run = 0;
                continue;
            }
            if (st >= 0xF0)                 /* other system messages do not belong in files */
                break;
            run = st;
            u8 ch = st & 15, kind = st & 0xF0;
            u8 b1 = p < end ? *p++ & 0x7F : 0, b2 = 0;
            if (kind != 0xC0 && kind != 0xD0)
                b2 = p < end ? *p++ & 0x7F : 0;
            if (mt > len)
                len = mt;
            if (kind == 0x80 || (kind == 0x90 && !b2)) {
                u32 k = open[ch][b1];
                if (k) {
                    struct sevt *e = (struct sevt *)ev.p + (k - 1);
                    e->dur = mt - e->mt > 0 ? mt - e->mt : 1;
                    open[ch][b1] = ((u32 *)lk.p)[k - 1];
                }
                continue;
            }
            struct sevt *e = grow_add(&ev);
            u32 *l = grow_add(&lk);
            if (!e || !l)
                goto oom;
            *l = 0;
            memset(e, 0, sizeof *e);
            e->mt = mt;
            e->pch = ch;
            e->st = (u8)(kind | ch);
            e->b1 = b1;
            e->b2 = b2;
            if (kind == 0x90) {
                e->dur = -1;
                *l = open[ch][b1];
                open[ch][b1] = ev.n;
            } else if (kind == 0xC0)
                e->patch = 1;
        }
        /* notes never ended: to the end of the track */
        MUSIC_TIME tend = (MUSIC_TIME)(tick * DMUS_PPQ / ppq);
        for (u32 c = 0; c < 16; c++)
            for (u32 k = 0; k < 128; k++)
                for (u32 i = open[c][k]; i; i = ((u32 *)lk.p)[i - 1]) {
                    struct sevt *e = (struct sevt *)ev.p + (i - 1);
                    e->dur = tend - e->mt > 0 ? tend - e->mt : 1;
                }
        if (tend > len)
            len = tend;
    }
    mem_free(lk.p);
    lk.p = NULL;
    /* Merge by time before applying channel state. Bank selection
     * follows stream order for messages at the same tick. */
    if ((ntrk > 1 && !ev_sort(&ev, 0)) || !ev_sort(&tp, 0) || !ev_sort(&ts, 0) || !ev_sort(&sx, 0))
        goto oom;
    u8 bank[16][2] = { { 0 } };
    /* Find the earliest note or program per channel by time, independent
     * of file order. At equal times the program takes effect first. */
    struct sevt *e = ev.p;
    u32 first[16] = { 0 };
    for (u32 i = 0; i < ev.n; i++) {
        if (e[i].dur < 0)
            e[i].dur = 1;
        u32 ch = e[i].pch & 15;
        if ((e[i].st & 0xF0) == 0xB0 && (e[i].b1 == 0 || e[i].b1 == 32))
            bank[ch][e[i].b1 == 32] = e[i].b2;
        if (e[i].patch) {
            e[i].msb = bank[ch][0];
            e[i].lsb = bank[ch][1];
        } else if ((e[i].st & 0xF0) != 0x90)
            continue;
        if (!first[ch] || ev_cmp(&e[i], &e[first[ch] - 1], 1) < 0)
            first[ch] = i + 1;
    }
    for (u32 ch = 0; ch < 16; ch++)
        if (first[ch] && !((struct sevt *)ev.p)[first[ch] - 1].patch) {
            struct sevt *a = grow_add(&ev);
            if (!a)
                goto oom;
            memset(a, 0, sizeof *a);
            a->pch = ch;
            a->st = (u8)(0xC0 | ch);
            a->patch = 1;
        }
    if (!ev_sort(&ev, 1))
        goto oom;
    out->l[TK_SEQ] = (struct list){ ev.p, ev.n };
    out->l[TK_TEMPO] = (struct list){ tp.p, tp.n };
    out->l[TK_SIG] = (struct list){ ts.p, ts.n };
    out->l[TK_SYSEX] = (struct list){ sx.p, sx.n };
    out->length = len;
    return S_OK;
oom:
    mem_free(lk.p);
    mem_free(ev.p);
    mem_free(tp.p);
    mem_free(ts.p);
    free_sysex(sx.p, sx.n);
    mem_free(sx.p);
    return E_OUTOFMEMORY;
}
