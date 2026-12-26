/* What the DSOUND.DLLs of all processes know of each other while they
 * share the sound card (docs/directx/dsound.md, "Several programs"). It
 * is WINMM's memory (w32/winmm/sndapi.c), in the shared arena. DSOUND
 * reads it as it likes and changes only the fields that say so: a
 * program's thread can be interrupted at any point there, one inside
 * WINMM cannot.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef SNDSHARE_H
#define SNDSHARE_H

#define SND_PROCS 32                    /* processes with DirectSound open */
#define SND_WRITEPRIMARY 4              /* DSSCL_WRITEPRIMARY */
#define SND_OBJS 64                     /* DirectSound objects with a level */

/* a DirectSound object after SetCooperativeLevel */
struct sndobj {
    DWORD pid;                          /* 0: free */
    const void *obj;                    /* the program's address of it */
    DWORD tid;                          /* the thread of its window */
    DWORD level;                        /* DSSCL_* */
    DWORD playing;                      /* Play on its primary buffer; DSOUND writes it */
};

struct sndshare {
    DWORD users;                        /* how many processes */
    DWORD pids[SND_PROCS];
    DWORD open;                         /* the card plays our ring now */
    DWORD epoch;                        /* counts the times it was opened: another ring, another format */
    DWORD leader;                       /* the process whose primary format the card has: the last in front */
    DWORD wants;                        /* a process that waits for the owner to close the card, or 0 */
    /* ring bytes since the open: up to where somebody mixed, and up to
     * where there is silence behind that. DSOUND writes them while its
     * process is the only one */
    DWORD written, silenced;
    DWORD played;                       /* what the card had taken of them at anybody's last look (W98RW_SndPlayed, SndHeard) */
    DWORD foreign;                      /* a program wrote the ring itself (DSSCL_WRITEPRIMARY); DSOUND sets it */
    LONG volume;                        /* the primary buffer's, hundredths of dB; DSOUND writes it */
    DWORD nobjs;                        /* one past the highest entry in use */
    struct sndobj objs[SND_OBJS];
};
#endif
