/* What DSHWTEST.EXE and DSDRV.VXD tell each other.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef DSDRV_H
#define DSDRV_H

/* DeviceIoControl codes */
#define DSDRV_REGISTER 1                /* in: struct dsdrv_setup */
#define DSDRV_REMOVE 2
#define DSDRV_LOOK 3                    /* out: struct dsdrv_state */

#define DSDRV_BUFS 16

struct dsdrv_setup {
    unsigned node;                      /* the card's device node */
    unsigned flags;                     /* DSDDESC_* */
    unsigned voices;                    /* sound buffers it mixes */
    unsigned max_rate;
};

struct dsdrv_buf {                      /* a sound buffer */
    unsigned used, flags, bytes, rate, playing, looping;
    unsigned left, right;               /* the last SetVolumePan */
    int volume, pan;
    unsigned unlocked, unlocks;         /* the bytes of the last Unlock, and how many there were */
};

struct dsdrv_state {
    unsigned open, primaries, live, made, last;     /* sound buffers now, since REGISTER; the newest in b */
    unsigned primary_rate;
    struct dsdrv_buf b[DSDRV_BUFS];
};
#endif
