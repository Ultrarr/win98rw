/* Sound data for the sound tests: tones without the FPU, and PCM formats.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef TONE_H
#define TONE_H
#include <mmsystem.h>

/* sine from a 64-entry quarter table, no FPU needed */
static const short q[65] = {
    0, 804, 1608, 2410, 3212, 4011, 4808, 5602, 6393, 7179, 7962, 8739, 9512, 10278, 11039,
    11793, 12539, 13279, 14010, 14732, 15446, 16151, 16846, 17530, 18204, 18868, 19519, 20159,
    20787, 21403, 22005, 22594, 23170, 23731, 24279, 24811, 25329, 25832, 26319, 26790, 27245,
    27683, 28105, 28510, 28898, 29268, 29621, 29956, 30273, 30571, 30852, 31113, 31356, 31580,
    31785, 31971, 32137, 32285, 32412, 32521, 32609, 32678, 32728, 32757, 32767 };

static inline int sine(unsigned ph)                /* ph: 0..65535 is one period */
{
    unsigned i = (ph >> 8) & 255, k = i & 63;
    int v = (i & 64) ? q[64 - k] : q[k];
    return i & 128 ? -v : v;
}

/* n frames of a tone at hz, half as loud as the format allows; ph: where
 * the tone is, for the next piece */
static inline void tone(void *buf, unsigned n, unsigned rate, unsigned hz, int bits, int ch, unsigned *ph)
{
    unsigned step = (unsigned)((unsigned long long)hz * 65536 / rate);
    unsigned char *b = buf;
    short *s = buf;
    for (unsigned i = 0; i < n; i++, *ph += step) {
        int v = sine(*ph & 0xFFFF) / 2;
        for (int c = 0; c < ch; c++) {
            if (bits == 8)
                *b++ = (unsigned char)((v >> 8) + 128);
            else
                *s++ = (short)v;
        }
    }
}

static inline void fmt(WAVEFORMATEX *f, unsigned rate, int bits, int ch)
{
    f->wFormatTag = WAVE_FORMAT_PCM;
    f->nChannels = (WORD)ch;
    f->nSamplesPerSec = rate;
    f->wBitsPerSample = (WORD)bits;
    f->nBlockAlign = (WORD)(ch * bits / 8);
    f->nAvgBytesPerSec = rate * f->nBlockAlign;
    f->cbSize = 0;
}

#endif
