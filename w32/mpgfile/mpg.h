/* Our MPGFILE.DLL: an AVIFile file handler for MPEG-1 files (system
 * streams .MPG/.MPEG, video elementary streams .M1V, audio .MP2/.MPA and
 * .MP3).
 * It hands out the video as 24-bit DIBs and the sound as 16-bit PCM, so
 * everything that reads AVI files through AVIFIL32 (MCI avivideo, MCIWnd,
 * QUARTZ, AMSTREAM, games' own players) plays MPEG-1 too. A private DLL
 * at 70A00000h, a COM server AVIFIL32 finds through
 * HKCR\AVIFile\Extensions.
 *
 * Written from ISO/IEC 11172-1 (systems), 11172-2 (video) and 11172-3
 * (audio, ../lib/mpa.c) and the AVIFile documentation of file handlers.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef MPG_H
#define MPG_H
#ifdef MPG_HOST                         /* the decoders on the build machine (tests/host/mpgtest.c) */
#include "../../tests/host/mpghost.h"
#else
#define COBJMACROS
#include <windows.h>
#include <mmsystem.h>
#include <vfw.h>
#include "../lib/mini.h"
#endif

#include "../lib/grow.h"
#include "../lib/yuvrgb.h"
#include "../lib/mpa.h"

/* ---------------------------------------------------------- demux */

struct piece {                          /* a run of one stream's bytes in the file */
    u32 file, es, size;
};

struct es {                             /* an elementary stream inside the file */
    struct piece *pc;
    u32 n, cap;
    u32 size;                           /* bytes in all */
};

struct mfile;
/* reads n bytes of the elementary stream from offset off; the count read */
u32 es_read(struct mfile *f, const struct es *e, u32 off, void *buf, u32 n);
/* finds the streams of the file: 0 if it is not MPEG-1 */
int demux_open(struct mfile *f);

/* ---------------------------------------------------------- video */

struct pic {                            /* one coded picture */
    u32 off, size;                      /* in the video stream, from its start code */
    u32 seq;                            /* the sequence header in force */
    u8 type;                            /* 1 I, 2 P, 3 B, 4 D */
};

struct video {
    int w, h, mbw, mbh;
    DWORD rate, scale;                  /* frames a second = rate / scale */
    struct pic *pic;                    /* in coded order */
    u32 npic, cappic;
    u32 *disp;                          /* display order: the coded index of each frame */
    u32 nframes;
    u32 maxpic;                         /* the largest picture */
    /* decoding */
    u32 seq_at;                         /* the sequence header the matrices are from */
    u8 intra_q[64], inter_q[64];
    u8 *buf[3];                         /* three pictures: Y, then Cb and Cr */
    int fwd, bwd;                       /* the older and the newer anchor (I or P), -1 none */
    int fwd_c, bwd_c;                   /* their coded indices */
    int out_c, out_b;                   /* the last B picture decoded: coded index, buffer */
    u8 *data;                           /* one coded picture */
    struct yuvrgb *rgb;                 /* the conversion to RGB, and a row of its chroma */
    struct yuv_part *chroma;
};

/* indexes the video stream; 0 if it has no sequence header */
int video_index(struct mfile *f);
/* the frame (display order) as a bottom-up DIB of w x h; 0 on error */
int video_frame(struct mfile *f, u32 frame, u8 *dib, enum yuv_out out);
static inline int yuv_bits(enum yuv_out out) { return out == YUV_24 ? 24 : out == YUV_32 ? 32 : 16; }
/* the bytes of a row of that DIB */
static inline u32 video_line(const struct video *v, enum yuv_out out) { return ((u32)v->w * (u32)yuv_bits(out) / 8 + 3) & ~3u; }
void video_free(struct video *v);

/* ---------------------------------------------------------- audio */

#define AUDIO_WINDOW 8192                /* bytes of the stream read at a time */

struct audio {
    int layer, rate, channels, samples; /* of the first frame; samples: in a frame, of each channel */
    int side;                           /* bytes before a frame's main data */
    u32 length;                         /* samples of each channel in all, as far as it is known (below) */
    u32 *at;                            /* offset of each frame in the stream, found when it is asked for */
    u32 frames, capat;
    u32 scan, lost;                     /* where the next frame is looked for; bytes that were none */
    int all;                            /* every frame is found */
    u32 win_at, win_n;                  /* the piece of the stream in win */
    u8 win[AUDIO_WINDOW + MPA_PAD];
    /* decoding */
    int last;                           /* the frame in pcm, -1 none */
    s16 pcm[1152 * 2];
    struct mpa dec;
};

/* The format and the length of the audio stream; 0 if it is not MPEG audio.
 * In a file with nothing else the frames are looked for only as they are
 * read, so that a long file opens at once, and the length is that of the
 * whole file at the bit rate of its first frame. */
int audio_index(struct mfile *f);
/* whether there is a frame k */
int audio_has(struct mfile *f, u32 k);
/* the samples (interleaved) of frame k into pcm; 0 if there is none */
int audio_frame(struct mfile *f, u32 k);

/* ---------------------------------------------------------- the file */

struct mfile {
    HANDLE h;
    CRITICAL_SECTION cs;
    u32 fsize;
    struct es ves, aes;                 /* video and audio, size 0 if none */
    int system;                         /* they come from a system stream */
    struct video v;
    struct audio a;
    int has_video, has_audio;
};

void mfile_close(struct mfile *f);
int mfile_read(struct mfile *f, u32 off, void *buf, u32 n);

#endif
