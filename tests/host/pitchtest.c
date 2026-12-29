/* Music values and MIDI notes under a chord (w32/dm/pitch.c) against what
 * MusicToMIDI and MIDIToMusic of Windows 98 SE returned.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../../w32/dm/pitch.h"

#define MAJ 0xAB5AB5
static const struct pitch_chord chords[] = {
    { 0x91, MAJ, 0, 0, 0 }, { 0x491, MAJ, 7, 0, 0 }, { 0x89, MAJ, 9, 0, 0 }, /* C, G7, A minor */
    { 0x4491, MAJ, 14, 14, 2 }, { 0x91, MAJ, 1, 0, 1 }, /* D9 in D, C sharp over C major */
};
static const unsigned short values[] = { 0x4000, 0x4010, 0x4100, 0x4200, 0x4201, 0x430F, 0x0000, 0xF000 };
static const int notes[] = { 36, 40, 43, 46, 60, 61, 127 };
/* by chord and mode: hexadecimal notes; u: brought up by octaves, --: the chord has none */
static const struct { int chord, mode; const char *notes; } to_midi[] = {
    { 0, 4, "30 32 34 37 38 3a 00 00u" },
    { 0, 5, "30 32 34 37 38 3a 00 00u" },
    { 0, 6, "24 26 28 2b 2c 2e 00u 00u" },
    { 0, 8, "30 32 34 37 38 -- 00 00u" },
    { 0, 9, "30 32 34 37 38 -- 00 00u" },
    { 0, 14, "24 26 28 2b 2c 2e 00u 00u" },
    { 1, 4, "30 32 34 37 38 3a 00 00u" },
    { 1, 5, "30 32 34 37 38 3a 00 00u" },
    { 1, 6, "2b 2d 2f 32 33 34 07u 07u" },
    { 1, 8, "30 32 34 37 38 39 00 00u" },
    { 1, 9, "2f 30 32 35 36 36 0bu 0bu" },
    { 1, 14, "2b 2d 2f 32 33 34 07u 07u" },
    { 2, 4, "30 32 34 37 38 3a 00 00u" },
    { 2, 5, "30 32 34 37 38 3a 00 00u" },
    { 2, 6, "2d 2f 30 34 35 36 09u 09u" },
    { 2, 8, "30 32 33 37 38 -- 00 00u" },
    { 2, 9, "30 32 34 39 3a -- 00 00u" },
    { 2, 14, "2d 2f 30 34 35 36 09u 09u" },
    { 3, 4, "31 32 34 37 38 3a 01 01u" },
    { 3, 5, "32 34 36 39 3a 3c 02 02u" },
    { 3, 6, "32 34 36 39 3a 3c 02 02u" },
    { 3, 8, "30 32 34 37 38 39 00 00u" },
    { 3, 9, "32 34 36 39 3a 3b 02 02u" },
    { 3, 14, "32 34 36 39 3a 3b 02 02u" },
    { 4, 4, "30 32 34 37 38 3a 00 00u" },
    { 4, 5, "32 34 35 39 3a 3b 02 02u" },
    { 4, 6, "26 28 29 2d 2e 2f 02u 02u" },
    { 4, 8, "30 32 34 37 38 -- 00 00u" },
    { 4, 9, "31 34 35 38 39 -- 01 01u" },
    { 4, 14, "25 28 29 2c 2d 2f 01u 01u" },
};
static const struct { int chord, mode; const char *values; } from_midi[] = {
    { 0, 6, "4000 4100 4200 430f 6000 6001 b200" },
    { 0, 14, "4000 4100 4200 4211 6000 6001 b200" },
    { 1, 6, "3110 3210 4000 410f 5110 520f b000" },
    { 1, 14, "3110 3210 4000 410f 5110 520f b000" },
    { 2, 6, "3100 3200 3300 4001 5100 5101 a300" },
    { 2, 14, "3100 3200 3220 4001 5100 5101 a220" },
    { 4, 14, "3220 4010 4110 4202 5220 6000 b110" },
};

int main(void)
{
    char text[80];
    for (unsigned i = 0; i < sizeof to_midi / sizeof *to_midi; i++) {
        char *p = text;
        for (unsigned k = 0; k < sizeof values / sizeof *values; k++) {
            int midi = 0;
            enum pitch_result r = pitch_to_midi(&chords[to_midi[i].chord], (unsigned)to_midi[i].mode, values[k], &midi);
            p += r == PITCH_NONE ? sprintf(p, "-- ") : sprintf(p, "%02x%s ", midi, r == PITCH_UP ? "u" : "");
        }
        p[-1] = 0;
        if (strcmp(text, to_midi[i].notes)) {
            printf("pitchtest: chord %d mode %d: %s, not %s\n", to_midi[i].chord, to_midi[i].mode, text, to_midi[i].notes);
            return 1;
        }
    }
    for (unsigned i = 0; i < sizeof from_midi / sizeof *from_midi; i++) {
        char *p = text;
        for (unsigned k = 0; k < sizeof notes / sizeof *notes; k++) {
            unsigned short v = 0;
            pitch_from_midi(&chords[from_midi[i].chord], (unsigned)from_midi[i].mode, (unsigned)notes[k], &v);
            p += sprintf(p, "%04x ", v);
        }
        p[-1] = 0;
        if (strcmp(text, from_midi[i].values)) {
            printf("pitchtest: chord %d mode %d: %s, not %s\n", from_midi[i].chord, from_midi[i].mode, text,
                   from_midi[i].values);
            return 1;
        }
    }
    /* every note survives the way there and back */
    for (unsigned c = 0; c < sizeof chords / sizeof *chords; c++)
        for (unsigned n = 24; n < 128; n++) {
            unsigned short v;
            int back;
            assert(pitch_from_midi(&chords[c], 14, n, &v) == PITCH_OK);
            assert(pitch_to_midi(&chords[c], 14, v, &back) == PITCH_OK && back == (int)n);
        }
    int m;
    assert(pitch_to_midi(&chords[0], 16, 0x4000, &m) == PITCH_BAD);
    assert(pitch_to_midi(&chords[1], 2, 60, &m) == PITCH_OK && m == 67);
    assert(pitch_to_midi(&chords[1], 0, 200, &m) == PITCH_DOWN && m == 116);
    puts("pitchtest: ok");
    return 0;
}
