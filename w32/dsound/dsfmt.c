/* The formats of sound buffers, and the format the card plays for one
 * (docs/directx/dsound.md, "Buffer formats").
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "ds.h"

void pcm(WAVEFORMATEX *f, u32 rate, int bits, int ch)
{
    f->wFormatTag = WAVE_FORMAT_PCM;
    f->nChannels = (WORD)ch;
    f->nSamplesPerSec = rate;
    f->wBitsPerSample = (WORD)bits;
    f->nBlockAlign = (WORD)(ch * bits / 8);
    f->nAvgBytesPerSec = rate * f->nBlockAlign;
    f->cbSize = 0;
}

/* 1 for 32-bit float samples (a format fmt_check took) */
int fmt_float(const WAVEFORMATEX *f)
{
    return f->wFormatTag == WAVE_FORMAT_FLOAT_ ||
           (f->wFormatTag == WAVE_FORMAT_EXTENSIBLE && same_guid(&((const DSWAVEFMTX *)f)->SubFormat, &SUBTYPE_FLOAT));
}

/* A PCM format a buffer takes, as DirectSound 8 checks it: 8, 16, 24 or
 * 32 bits, 1 to 8 channels, as WAVEFORMATEX (one or two channels only:
 * more need WAVEFORMATEXTENSIBLE; the primary then says DSERR_ALLOCATED)
 * or WAVEFORMATEXTENSIBLE with the PCM subformat and no more valid bits
 * than bits. The card plays the nearest it can and the mixer converts. */
HRESULT fmt_check(const WAVEFORMATEX *f, int primary)
{
    if (!f)
        return DSERR_INVALIDPARAM;
    /* the primary takes any format tag (GetFormat gives it back; the card
     * plays PCM of its size) */
    if (!primary && f->wFormatTag != WAVE_FORMAT_PCM && f->wFormatTag != WAVE_FORMAT_EXTENSIBLE &&
        f->wFormatTag != WAVE_FORMAT_FLOAT_)
        return DSERR_INVALIDPARAM;
    if (f->wFormatTag == WAVE_FORMAT_FLOAT_ && (f->wBitsPerSample != 32 || f->nChannels > 2))
        return DSERR_INVALIDPARAM;
    if (!(f->wBitsPerSample == 8 || f->wBitsPerSample == 16 || f->wBitsPerSample == 24 || f->wBitsPerSample == 32) ||
        f->nChannels < 1 || f->nChannels > 8 ||
        f->nSamplesPerSec < DSBFREQUENCY_MIN || f->nSamplesPerSec > DSBFREQUENCY_MAX ||
        f->nBlockAlign != f->nChannels * f->wBitsPerSample / 8 || !f->nAvgBytesPerSec)
        return DSERR_INVALIDPARAM;
    if (f->wFormatTag == WAVE_FORMAT_EXTENSIBLE) {
        const DSWAVEFMTX *x = (const DSWAVEFMTX *)f;
        int fl = same_guid(&x->SubFormat, &SUBTYPE_FLOAT);
        if (f->cbSize < sizeof(DSWAVEFMTX) - sizeof(WAVEFORMATEX) || (!fl && !same_guid(&x->SubFormat, &SUBTYPE_PCM)) ||
            (fl && f->wBitsPerSample != 32) || x->Samples.wValidBitsPerSample > f->wBitsPerSample)
            return DSERR_INVALIDPARAM;
    } else if (f->nChannels > 2) {
        return primary ? DSERR_ALLOCATED : DSERR_INVALIDPARAM;
    }
    return DS_OK;
}

/* the program's format as GetFormat gives it back: the WAVEFORMATEX, or
 * the whole WAVEFORMATEXTENSIBLE; returns its size */
u32 fmt_keep(DSWAVEFMTX *dst, const WAVEFORMATEX *f)
{
    u32 n = f->wFormatTag == WAVE_FORMAT_EXTENSIBLE ? sizeof(WAVEFORMATEX) + f->cbSize : sizeof(WAVEFORMATEX);
    if (n > sizeof *dst)
        n = sizeof *dst;
    memcpy(dst, f, n);
    if (f->wFormatTag != WAVE_FORMAT_EXTENSIBLE)
        dst->Format.cbSize = 0;
    return n;
}

/* the card format closest to f: the same, else more bits and channels
 * before fewer, the lowest rate above f's before the highest below (an
 * AC'97 codec without variable rate plays only 48 kHz 16-bit stereo) */
static int try_at(const WAVEFORMATEX *f, u32 rate, WAVEFORMATEX *o)
{
    static const u8 bc[][2] = { { 0, 0 }, { 16, 0 }, { 16, 2 }, { 8, 0 }, { 8, 2 }, { 16, 1 }, { 8, 1 } };
    for (u32 j = 0; j < sizeof bc / sizeof bc[0]; j++) {
        pcm(o, rate, bc[j][0] ? bc[j][0] : f->wBitsPerSample, bc[j][1] ? bc[j][1] : f->nChannels);
        if (snd.supports(o))
            return 1;
    }
    return 0;
}

void nearest_hw(const WAVEFORMATEX *f, WAVEFORMATEX *o)
{
    static const u32 rates[] = { 8000, 11025, 16000, 22050, 32000, 44100, 48000 };
    const u32 n = sizeof rates / sizeof rates[0], r = f->nSamplesPerSec;
    if (try_at(f, r, o))
        return;
    for (u32 i = 0; i < n; i++)
        if (rates[i] > r && try_at(f, rates[i], o))
            return;
    for (u32 i = n; i--;)
        if (rates[i] < r && try_at(f, rates[i], o))
            return;
    pcm(o, 22050, 8, 1);
}

/* GetFormat: src (n bytes) into the program's f of `size` bytes */
HRESULT format_out(const WAVEFORMATEX *src, DWORD n, LPWAVEFORMATEX f, DWORD size, LPDWORD written)
{
    if ((!f && !written) || (f && size < 16))
        return DSERR_INVALIDPARAM;
    if (f) {
        n = size < n ? size : n;
        memcpy(f, src, n);
    }
    if (written)
        *written = n;
    return DS_OK;
}
