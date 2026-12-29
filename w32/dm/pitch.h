/* Music values and MIDI notes: what a value of a sequence or a style
 * means under a chord, by play mode (DMUS_PLAYMODE_FLAGS). Plain
 * arithmetic, also built for the host (tests/host/pitchtest.c).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef DM_PITCH_H
#define DM_PITCH_H

struct pitch_chord {                    /* one subchord and the key */
    unsigned chord, scale;              /* 24 bits up from the root; scale 0: major */
    unsigned char root, scale_root, key;
};

enum pitch_result {
    PITCH_OK,
    PITCH_UP,                           /* raised by octaves to reach 0 */
    PITCH_DOWN,                         /* lowered by octaves to 127 */
    PITCH_NONE,                         /* the chord has no such note */
    PITCH_BAD,                          /* not a mode, not a note */
};

enum { PM_KEY = 1, PM_CHORD = 2, PM_SCALE_STEPS = 4, PM_CHORD_STEPS = 8 };

enum pitch_result pitch_to_midi(const struct pitch_chord *c, unsigned mode, unsigned short value, int *midi);
enum pitch_result pitch_from_midi(const struct pitch_chord *c, unsigned mode, unsigned midi, unsigned short *value);
#endif
