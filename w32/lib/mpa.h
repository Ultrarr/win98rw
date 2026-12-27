/* MPEG audio, Layers II and III (ISO/IEC 11172-3; Layer III also at the
 * low sample rates of ISO/IEC 13818-3 and at those of "MPEG-2.5", halved
 * once more): one frame at a time to 16-bit PCM. MPGFILE.DLL and
 * MSACM32.DLL each link their own copy; no Windows call in here but the
 * lock of the tables.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef MPA_H
#define MPA_H
#ifndef MPG_HOST
#include "mini.h"
#endif

/* a big-endian bit reader over a buffer with at least 8 zero bytes after
 * its end */
struct bits {
    const u8 *p;
    u32 pos, end;                       /* in bits */
};
static inline u32 load_be(const u8 *p)
{
    u32 v;
    __builtin_memcpy(&v, p, 4);
    return __builtin_bswap32(v);
}
static inline u32 bits_peek(const struct bits *b, int n)      /* 1 <= n <= 25 */
{
    return (load_be(b->p + (b->pos >> 3)) << (b->pos & 7)) >> (32 - n);
}
static inline void bits_skip(struct bits *b, int n) { b->pos += (u32)n; }
static inline u32 bits_get(struct bits *b, int n)
{
    u32 v = bits_peek(b, n);
    b->pos += (u32)n;
    return v;
}
static inline int bits_left(const struct bits *b) { return b->pos < b->end ? (int)(b->end - b->pos) : 0; }

struct mpa_hdr {
    int layer;                          /* 2 or 3 */
    int version;                        /* 0: MPEG-1, 1: MPEG-2, 2: MPEG-2.5 */
    int kbps, rate, nch;                /* kbps 0: free format, size not known */
    int pad, mode, ext, crc;
    int size;                           /* of the frame in bytes, with the header */
    int samples;                        /* for each channel: 1152 or 576 */
};
#define MPA_MAX_FRAME 1792              /* the largest: 1728 + 1, Layer II 384 kbit/s at 32 kHz */
#define MPA_PAD 8                       /* what a frame's buffer has room for after it */

/* the header h (its first byte highest); 0 if it is none we decode. Free
 * format is only told, not decoded. */
int mpa_header(u32 h, struct mpa_hdr *o);
/* whether they can be frames of one stream */
static inline int mpa_alike(const struct mpa_hdr *a, const struct mpa_hdr *b)
{
    return a->layer == b->layer && a->rate == b->rate && a->nch == b->nch;
}
/* the bytes of a frame before its main data */
static inline int mpa_side(const struct mpa_hdr *h)
{
    return 4 + (h->crc ? 2 : 0) + (h->layer == 2 ? 0 : h->version ? (h->nch == 1 ? 9 : 17) : h->nch == 1 ? 17 : 32);
}

struct mpa {
    float v[2][2048];                   /* the synthesis filter's state, twice */
    int voff[2];
    /* Layer III */
    float over[2][576];                 /* the second half of the last transform */
    int nover[2];                       /* subbands of it that are not 0 */
    int nres;                           /* bytes of main data kept for the next frame */
    u8 main[512 + MPA_MAX_FRAME + MPA_PAD];     /* those, then the frame's own */
    float x[2][576];                    /* the spectrum */
    float t[2][18][32];                 /* the subband samples */
    u8 sf[2][64];                       /* scale factors, kept for the second granule */
};

void mpa_reset(struct mpa *a);          /* a new stream, or another place in it */
/* The frame d (h->size bytes, MPA_PAD more may be read) to h->samples
 * samples of each channel, interleaved. 0: damaged, silence. A Layer III
 * frame whose main data starts in a frame that was not decoded here is
 * silent, too, but the next ones can use it. */
int mpa_decode(struct mpa *a, const u8 *d, const struct mpa_hdr *h, s16 *pcm);
#endif
