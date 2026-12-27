/* The audio stream of a file: finding the frames of MPEG audio Layer II or
 * III, and reading them in any order. The decoder (../lib/mpa.c) keeps its
 * filters' state from frame to frame, and in Layer III a frame's data may
 * begin in frames before it: after a jump it starts with as many frames
 * before the one asked for as it takes to give the same samples.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "mpg.h"

/* n bytes of the stream at off, with MPA_PAD more that may be read; NULL past its end */
static const u8 *at(struct mfile *f, u32 off, u32 n)
{
    struct audio *a = &f->a;
    if (off < a->win_at || off + n > a->win_at + a->win_n) {
        a->win_at = off;
        a->win_n = es_read(f, &f->aes, off, a->win, AUDIO_WINDOW);
        memset(a->win + a->win_n, 0, MPA_PAD);
        if (a->win_n < n)
            return NULL;
    }
    return a->win + (off - a->win_at);
}

static int header_at(struct mfile *f, u32 off, struct mpa_hdr *h)
{
    const u8 *d = at(f, off, 4);
    return d && mpa_header(load_be(d), h) && h->size;
}

/* the next frame into the index; 0 at the end */
static int next_frame(struct mfile *f)
{
    struct audio *a = &f->a;
    struct mpa_hdr first = { .layer = a->layer, .rate = a->rate, .nch = a->channels }, h, after;
    while (a->scan + 4 <= f->aes.size && a->lost <= 65536) {
        u32 next;
        if (!header_at(f, a->scan, &h) || (a->frames && !mpa_alike(&h, &first)) ||
            /* after bytes that were no frame it takes two in a row */
            (next = a->scan + (u32)h.size,
             a->lost && next + 4 <= f->aes.size && !(header_at(f, next, &after) && mpa_alike(&h, &after)))) {
            a->scan++;
            a->lost++;
            continue;
        }
        if (next > f->aes.size)
            break;
        if (!mem_room(&a->at, a->frames, &a->capat, sizeof *a->at, 256))
            break;
        if (!a->frames) {
            a->layer = h.layer;
            a->rate = h.rate;
            a->channels = h.nch;
            a->samples = h.samples;
            a->side = mpa_side(&h);
            a->length = (u32)((u64)f->fsize * (u32)h.rate / ((u32)h.kbps * 125));
        }
        a->at[a->frames++] = a->scan;
        a->scan = next;
        a->lost = 0;
        return 1;
    }
    a->all = 1;
    return 0;
}

int audio_has(struct mfile *f, u32 k)
{
    while (k >= f->a.frames && !f->a.all)
        next_frame(f);
    return k < f->a.frames;
}

int audio_index(struct mfile *f)
{
    struct audio *a = &f->a;
    a->last = -1;
    if (!next_frame(f))
        return 0;
    if (f->system) {                    /* the packets are in the index already: exactly, then */
        audio_has(f, 0xFFFFFFFF);
        a->length = a->frames * (u32)a->samples;
    }
    return 1;
}

/* frame k through the decoder: silence if it is damaged */
static void decode(struct mfile *f, u32 k)
{
    struct audio *a = &f->a;
    struct mpa_hdr h;
    const u8 *d = header_at(f, a->at[k], &h) ? at(f, a->at[k], (u32)h.size) : NULL;
    if (d)
        mpa_decode(&a->dec, d, &h, a->pcm);
    else
        memset(a->pcm, 0, sizeof a->pcm);
}

int audio_frame(struct mfile *f, u32 k)
{
    struct audio *a = &f->a;
    if (a->last == (int)k)
        return 1;
    if (!audio_has(f, k))
        return 0;
    if (a->last != (int)k - 1) {
        /* a jump: the frame before fills the filters, and those before it
         * have the 511 bytes its main data can reach back */
        mpa_reset(&a->dec);
        u32 from = k ? k - 1 : 0;
        for (int have = 0; a->layer == 3 && from && have < 511; from--)
            have += imax((int)(a->at[from] - a->at[from - 1]) - a->side, 0);
        for (; from < k; from++)
            decode(f, from);
    }
    decode(f, k);
    a->last = (int)k;
    return 1;
}
