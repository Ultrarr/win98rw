/* MPEG-1 system streams (ISO/IEC 11172-1): packs and packets, split into
 * the first video and the first audio stream. A file that starts with a
 * video sequence header is a video elementary stream; one with two audio
 * frames in a row near its start, after an ID3v2 tag if it has one, an
 * audio elementary stream. The streams
 * are kept as lists of the runs of their bytes in the file, so nothing
 * but the index is held in memory.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "mpg.h"

#ifndef MPG_HOST
int mfile_read(struct mfile *f, u32 off, void *buf, u32 n)
{
    DWORD got = 0;
    if (SetFilePointer(f->h, (LONG)off, NULL, FILE_BEGIN) == INVALID_SET_FILE_POINTER && GetLastError() != NO_ERROR)
        return 0;
    return ReadFile(f->h, buf, n, &got, NULL) && got == n;
}
#endif

u32 es_read(struct mfile *f, const struct es *e, u32 off, void *buf, u32 n)
{
    if (off >= e->size)
        return 0;
    if (n > e->size - off)
        n = e->size - off;
    /* the run holding off */
    u32 lo = 0, hi = e->n;
    while (hi - lo > 1) {
        u32 m = (lo + hi) / 2;
        if (e->pc[m].es <= off)
            lo = m;
        else
            hi = m;
    }
    u32 done = 0;
    for (u32 k = lo; k < e->n && done < n; k++) {
        const struct piece *p = &e->pc[k];
        u32 in = off + done - p->es, take = p->size - in;
        if (take > n - done)
            take = n - done;
        if (!mfile_read(f, p->file + in, (u8 *)buf + done, take))
            break;
        done += take;
    }
    return done;
}

static int add_piece(struct es *e, u32 file, u32 size)
{
    if (!size)
        return 1;
    if (e->n && e->pc[e->n - 1].file + e->pc[e->n - 1].size == file) {
        e->pc[e->n - 1].size += size;   /* contiguous: one run */
        e->size += size;
        return 1;
    }
    if (!mem_room(&e->pc, e->n, &e->cap, sizeof *e->pc, 64))
        return 0;
    e->pc[e->n++] = (struct piece){ .file = file, .es = e->size, .size = size };
    e->size += size;
    return 1;
}

struct rd {                             /* reading the file in order */
    struct mfile *f;
    u8 buf[8192];
    u32 at, n;
};

static int byte_at(struct rd *r, u32 off)
{
    if (off < r->at || off >= r->at + r->n) {
        r->at = off;
        r->n = off < r->f->fsize ? imin((int)sizeof r->buf, (int)(r->f->fsize - off)) : 0;
        if (!r->n || !mfile_read(r->f, off, r->buf, r->n)) {
            r->n = 0;
            return -1;
        }
    }
    return r->buf[off - r->at];
}

static u32 be32_at(struct rd *r, u32 off)
{
    u32 v = 0;
    for (int i = 0; i < 4; i++) {
        int b = byte_at(r, off + (u32)i);
        if (b < 0)
            return 0;
        v = v << 8 | (u32)b;
    }
    return v;
}

/* the packets of a system stream */
static int system_stream(struct mfile *f, struct rd *r)
{
    int vid = -1, aud = -1;
    u32 p = 0, end = f->fsize;
    while (p + 4 <= end) {
        u32 code = be32_at(r, p);
        if ((code >> 8) != 1) {         /* lost: find the next start code */
            p++;
            continue;
        }
        int id = (int)(code & 0xFF);
        if (id == 0xB9)                 /* ISO 11172 end code */
            break;
        if (id == 0xBA) {               /* pack header */
            int b = byte_at(r, p + 4);
            if (b < 0)
                break;
            if ((b & 0xC0) == 0x40)     /* MPEG-2 program stream: not ours */
                return 0;
            p += 12;
            continue;
        }
        if (id < 0xBB) {
            p++;
            continue;
        }
        int hi = byte_at(r, p + 4), lo = byte_at(r, p + 5);
        if (hi < 0 || lo < 0)
            break;
        u32 len = (u32)(hi << 8 | lo), q = p + 6, pend = q + len;
        if (pend > end)
            pend = end;
        if (id >= 0xC0 && id <= 0xEF) {
            /* the packet header: stuffing, STD buffer, time stamps */
            int b;
            while ((b = byte_at(r, q)) == 0xFF && q < pend)
                q++;
            if ((b & 0xC0) == 0x40)
                q += 2, b = byte_at(r, q);
            if ((b & 0xF0) == 0x20)
                q += 5;
            else if ((b & 0xF0) == 0x30)
                q += 10;
            else if (b == 0x0F)
                q += 1;
            else
                q = pend;               /* not MPEG-1 */
            if (id >= 0xE0 && (vid < 0 || vid == id)) {
                vid = id;
                if (q < pend && !add_piece(&f->ves, q, pend - q))
                    return 0;
            } else if (id < 0xE0 && (aud < 0 || aud == id)) {
                aud = id;
                if (q < pend && !add_piece(&f->aes, q, pend - q))
                    return 0;
            }
        }
        p = p + 6 + len;
    }
    return f->ves.size || f->aes.size;
}

/* where the audio frames of an elementary stream start; the end of the
 * file if it is none */
static u32 audio_start(struct rd *r)
{
    u32 at = 0;
    if ((be32_at(r, 0) >> 8) == ('I' << 16 | 'D' << 8 | '3')) {  /* the tag: 10 bytes, a size of 7 bits a byte, a footer */
        u32 n = be32_at(r, 6);
        at = 10 + ((n & 0x7F) | (n >> 1 & 0x3F80) | (n >> 2 & 0x1FC000) | (n >> 3 & 0xFE00000));
        if (byte_at(r, 5) & 0x10)
            at += 10;
    }
    for (u32 end = at + 65536; at < end && at + 4 <= r->f->fsize; at++) {
        struct mpa_hdr a, b;
        if (mpa_header(be32_at(r, at), &a) && a.size && mpa_header(be32_at(r, at + (u32)a.size), &b) && mpa_alike(&a, &b))
            return at;
    }
    return r->f->fsize;
}

int demux_open(struct mfile *f)
{
    struct rd *r = mem_alloc(sizeof *r);
    if (!r)
        return 0;
    r->f = f;
    int ok = 0;
    u32 c = be32_at(r, 0);
    if (c == 0x000001BA) {
        ok = f->system = system_stream(f, r);
    } else if (c == 0x000001B3) {
        ok = add_piece(&f->ves, 0, f->fsize);
    } else {
        u32 at = audio_start(r);
        ok = at < f->fsize && add_piece(&f->aes, at, f->fsize - at);
    }
    mem_free(r);
    return ok;
}
