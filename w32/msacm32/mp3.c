/* The ACM driver for MPEG audio Layer III (WAVE_FORMAT_MPEGLAYER3, "MP3"),
 * decoding only. Windows 98 SE has none of its own: programs brought
 * the codec of Fraunhofer IIS along, or found it installed by another.
 * The format is that of mmreg.h, MPEGLAYER3WAVEFORMAT: 12 bytes after the
 * WAVEFORMATEX, wID MPEGLAYER3_ID_MPEG. The other fields programs fill in
 * with what they like, so nothing but the average bytes a second is used
 * of them, and that only to say how large a buffer has to be.
 *
 * The source is a stream of bytes: the program may cut it anywhere. What
 * is given is taken whole, as long as there is room for the sound, and an
 * incomplete frame at its end is kept for the next call.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "acm.h"
#include "../lib/mpa.h"
#include <stddef.h>

struct mp3 {
    struct mpa dec;
    u8 in[MPA_MAX_FRAME + MPA_PAD];     /* the frame, or its start */
    u32 have;                           /* bytes of it */
    u32 lost;                           /* bytes since the last frame that were none */
    s16 pcm[1152 * 2];
};
static struct mp3 *mp3_of(struct astream *s) { return (struct mp3 *)(s + 1); }

static int is_mp3(const WAVEFORMATEX *w)
{
    static const u16 rates[] = { 44100, 48000, 32000, 22050, 24000, 16000, 11025, 12000, 8000 };
    if (w->wFormatTag != WAVE_FORMAT_MPEGLAYER3 || (w->nChannels != 1 && w->nChannels != 2) || !w->nAvgBytesPerSec ||
        w->cbSize < MPEGLAYER3_WFX_EXTRA_BYTES || ((const MPEGLAYER3WAVEFORMAT *)w)->wID != MPEGLAYER3_ID_MPEG)
        return 0;
    for (int i = 0; i < 9; i++)
        if (w->nSamplesPerSec == rates[i])
            return 1;
    return 0;
}

static int mp3_can(const WAVEFORMATEX *s, const WAVEFORMATEX *d) { return is_mp3(s) && decodes_to(s, d); }
static int mp3_suggest(const WAVEFORMATEX *s, WAVEFORMATEX *d, DWORD f) { return is_mp3(s) && decoder_suggest(s, d, f); }

static const WORD tags[] = { WAVE_FORMAT_PCM, WAVE_FORMAT_MPEGLAYER3 };
const struct acmdrv drv_mp3 = {
    "MPEG Layer-3", "MPEG Layer-3 decoder", MM_FRAUNHOFER_IIS, MM_FHGIIS_MPEGLAYER3_DECODE, ACMDRIVERDETAILS_SUPPORTF_CODEC,
    tags, 2, mp3_can, mp3_suggest, sizeof(struct mp3),
};

static int frame_samples(const WAVEFORMATEX *w) { return w->nSamplesPerSec >= 32000 ? 1152 : 576; }

void mp3_fill(WAVEFORMATEX *w, int i)
{
    static const struct { u16 rate; u8 ch, kbps; } f[MP3_FORMATS] = {
        { 8000, 1, 8 }, { 11025, 1, 16 }, { 16000, 1, 24 }, { 22050, 1, 32 }, { 22050, 2, 56 }, { 24000, 2, 56 }, { 44100, 1, 64 }, { 44100, 2, 128 },
    };
    MPEGLAYER3WAVEFORMAT *m = (MPEGLAYER3WAVEFORMAT *)w;
    memset(m, 0, sizeof *m);
    w->wFormatTag = WAVE_FORMAT_MPEGLAYER3;
    w->nChannels = f[i].ch;
    w->nSamplesPerSec = f[i].rate;
    w->nAvgBytesPerSec = f[i].kbps * 125;
    w->nBlockAlign = 1;
    w->cbSize = MPEGLAYER3_WFX_EXTRA_BYTES;
    m->wID = MPEGLAYER3_ID_MPEG;
    m->fdwFlags = MPEGLAYER3_FLAG_PADDING_OFF;
    m->nBlockSize = (WORD)(w->nAvgBytesPerSec * (u32)frame_samples(w) / w->nSamplesPerSec);
    m->nFramesPerBlock = 1;
}

void mp3_start(struct astream *s)
{
    struct mp3 *m = mp3_of(s);
    mpa_reset(&m->dec);
    m->have = m->lost = 0;
}

/* a frame's samples in the stream's format, whatever its channels are */
static void give(const struct mpa_hdr *h, const WAVEFORMATEX *d, const s16 *p, u8 *o)
{
    if (h->nch == d->nChannels && d->wBitsPerSample == 16) {
        memcpy(o, p, (u32)(h->samples * h->nch) * 2);
        return;
    }
    for (int i = 0; i < h->samples; i++, p += h->nch) {
        int l = p[0], r = p[h->nch - 1];
        if (d->nChannels == 1)
            l = (l + r) >> 1;
        for (int c = 0; c < d->nChannels; c++, l = r)
            if (d->wBitsPerSample == 16)
                *(s16 *)o = (s16)l, o += 2;
            else
                *o++ = (u8)((l >> 8) + 128);
    }
}

void mp3_run(struct astream *s, const u8 *src, u32 sn, u8 *dst, u32 dn, u32 *used, u32 *made)
{
    struct mp3 *m = mp3_of(s);
    const WAVEFORMATEX *si = &s->src.w, *di = &s->dst.w;
    u32 u = 0, o = 0;
    for (;;) {
        for (; m->have < 4 && u < sn; m->have++)
            m->in[m->have] = src[u++];
        if (m->have < 4)
            break;
        /* The rate has to be the stream's, unless there is nothing of that
         * for long: the format can be wrong, too. */
        struct mpa_hdr h;
        if (!mpa_header(load_be(m->in), &h) || h.layer != 3 || !h.size || (h.rate != (int)si->nSamplesPerSec && m->lost < 8192)) {
            memmove(m->in, m->in + 1, --m->have);
            m->lost++;
            continue;
        }
        u32 n = (u32)h.size - m->have, out = (u32)h.samples * di->nBlockAlign;
        if ((int)n > 0) {
            n = n < sn - u ? n : sn - u;
            memcpy(m->in + m->have, src + u, n);
            u += n;
            m->have += n;
        }
        if (m->have < (u32)h.size || dn - o < out)
            break;
        memset(m->in + m->have, 0, MPA_PAD);
        mpa_decode(&m->dec, m->in, &h, m->pcm);
        give(&h, di, m->pcm, dst + o);
        o += out;
        m->have = 0;
        m->lost = m->lost >= 8192 ? 8192 : 0;
    }
    *used = u;
    *made = o;
}

u32 mp3_size(const struct astream *s, u32 n, int from_dst)
{
    u32 samples = (u32)frame_samples(&s->src.w), out = samples * s->dst.w.nBlockAlign;
    u32 in = (u32)((u64)s->src.w.nAvgBytesPerSec * samples / s->src.w.nSamplesPerSec);
    in = in < 24 ? 24 : in;             /* the smallest frame: 8 kbit/s at 24 kHz */
    /* and room for a frame that was begun in the call before */
    return from_dst ? n / out * in : ((n + in - 1) / in + 1) * out;
}
