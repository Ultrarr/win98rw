/* AMSTREAM.DLL for win98rw: what its files share. amstream.c: the
 * multimedia stream and its video; audio.c: its sound as samples.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef AMS_H
#define AMS_H
#define COBJMACROS
#include "../lib/com.h"
#include "../lib/openmedia.h"
#include <ddraw.h>
#include <mmstream.h>
#include <amstream.h>
#include <ddstream.h>
#include <austream.h>
#include <mmreg.h>
#include <msacm.h>

struct mms;

/* the primary streams live and die with their multimedia stream */
struct vstream {
    IDirectDrawMediaStream i;
    struct mms *m;
    int added;
    IDirectDraw *dd;
    DDPIXELFORMAT pf;           /* SetFormat's, or 0 bits for the display's */
};

struct convert {                /* one step of the ACM, its buffers in h */
    HACMSTREAM acm;             /* 0: not needed */
    ACMSTREAMHEADER h;
    u32 size, kept;             /* room for its source; bytes in there that wait for more */
    u32 have, at;               /* bytes it made, those taken of them */
    int fresh;                  /* the source starts anew */
};

struct sound {
    IAudioMediaStream i;
    struct mms *m;
    int added;
    WAVEFORMATEX fmt;           /* of the samples: SetFormat's before the file is open, else the file's PCM */
    /* the file's sound; NULL without one */
    PAVISTREAM as;
    u32 unit;                   /* bytes of one of its samples, 0: they differ */
    LONG next;                  /* the next of them to read */
    struct convert step[2];     /* to PCM, and to the format of SetFormat */
    /* what the samples were given since the last seek */
    STREAM_TIME base;
    u64 given;
    int ended;
};

struct mms {
    IAMMultiMediaStream i;
    LONG ref;
    CRITICAL_SECTION cs;
    int inited;
    struct vstream v;
    struct sound a;
    IMediaStream *streams[2];   /* the primary ones in the order they were added */
    int nstreams;
    int audio;                  /* AMMSF_ADDDEFAULTRENDERER for the sound */
    /* the file */
    PAVIFILE file;
    PAVISTREAM vs;
    PGETFRAME gf;
    int bpp, r565;              /* the format asked of it: bits, 5-6-5; 0 its own */
    int noclock;                /* AMMSF_NOCLOCK: every frame, as soon as it is asked for */
    LONG frames, next;          /* frames, the next one an Update gives */
    DWORD rate, scale, length;  /* length in ms */
    int vw, vh;
    UINT snd;                   /* MCI device for the sound */
    /* the clock */
    STREAM_STATE state;
    DWORD base_ms, t0;
    HANDLE eos;
};

static inline STREAM_TIME st(DWORD ms) { return (STREAM_TIME)ms * 10000; }
DWORD now_ms(struct mms *m);
void check_end(struct mms *m);  /* the end-of-stream event, once every stream is through */

/* audio.c; the caller holds the multimedia stream's lock */
void sound_init(struct mms *m);
int sound_open(struct mms *m);  /* the file's sound for the stream; 0: none that can be read */
void sound_close(struct sound *a);
void sound_seek(struct sound *a, DWORD ms);
HRESULT audio_data_create(REFIID iid, void **out);
#endif
