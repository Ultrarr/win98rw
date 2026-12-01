/* Our AVIFIL32.DLL: reading AVI files through the AVIFile interfaces
 * (IAVIFile, IAVIStream, IGetFrame) and the AVIFile and AVIStream
 * functions. A private DLL at 70200000h; decompression goes through our
 * MSVFW32.DLL.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef AVI_H
#define AVI_H
#define COBJMACROS
#include <windows.h>
#include <mmsystem.h>
#include <vfw.h>
#include "../lib/mini.h"

#define FCC(a, b, c, d) ((DWORD)(u8)(a) | (DWORD)(u8)(b) << 8 | (DWORD)(u8)(c) << 16 | (DWORD)(u8)(d) << 24)
/* the C calls of the interfaces (vfw.h has no COBJMACROS for them) */
#define IAVIFile_AddRef(p) (p)->lpVtbl->AddRef(p)
#define IAVIFile_Release(p) (p)->lpVtbl->Release(p)
#define IAVIFile_Info(p, a, b) (p)->lpVtbl->Info(p, a, b)
#define IAVIFile_GetStream(p, a, b, c) (p)->lpVtbl->GetStream(p, a, b, c)
#define IAVIFile_CreateStream(p, a, b) (p)->lpVtbl->CreateStream(p, a, b)
#define IAVIFile_WriteData(p, a, b, c) (p)->lpVtbl->WriteData(p, a, b, c)
#define IAVIFile_ReadData(p, a, b, c) (p)->lpVtbl->ReadData(p, a, b, c)
#define IAVIFile_EndRecord(p) (p)->lpVtbl->EndRecord(p)
#define IAVIStream_AddRef(p) (p)->lpVtbl->AddRef(p)
#define IAVIStream_Release(p) (p)->lpVtbl->Release(p)
#define IAVIStream_Info(p, a, b) (p)->lpVtbl->Info(p, a, b)
#define IAVIStream_FindSample(p, a, b) (p)->lpVtbl->FindSample(p, a, b)
#define IAVIStream_ReadFormat(p, a, b, c) (p)->lpVtbl->ReadFormat(p, a, b, c)
#define IAVIStream_SetFormat(p, a, b, c) (p)->lpVtbl->SetFormat(p, a, b, c)
#define IAVIStream_Read(p, a, b, c, d, e, f) (p)->lpVtbl->Read(p, a, b, c, d, e, f)
#define IAVIStream_Write(p, a, b, c, d, e, f, g) (p)->lpVtbl->Write(p, a, b, c, d, e, f, g)
#define IAVIStream_ReadData(p, a, b, c) (p)->lpVtbl->ReadData(p, a, b, c)
#define IAVIStream_WriteData(p, a, b, c) (p)->lpVtbl->WriteData(p, a, b, c)
#define IGetFrame_AddRef(p) (p)->lpVtbl->AddRef(p)
#define IGetFrame_Release(p) (p)->lpVtbl->Release(p)
#define IGetFrame_GetFrame(p, a) (p)->lpVtbl->GetFrame(p, a)
#define IGetFrame_SetFormat(p, a, b, c, d, e, f) (p)->lpVtbl->SetFormat(p, a, b, c, d, e, f)

#define MAX_STREAMS 16

struct chunk {                  /* one data chunk of a stream */
    u32 off;                    /* file offset of its data */
    u32 size;
    u32 flags;                  /* AVIIF_KEYFRAME */
};

struct palchange {              /* a palette change ("xxpc") before frame `at` */
    u32 at;
    u32 off, size;
};

struct afile;
struct astream {
    IAVIStreamVtbl *vt;
    LONG ref;
    struct afile *f;
    int no;                     /* stream number */
    AVISTREAMINFOW info;
    u8 *fmt;
    LONG fmtsize;
    u8 *strd;
    LONG strdsize;
    struct chunk *ck;
    u32 n, cap;
    u32 *first;                 /* fixed-size samples: first sample of each chunk */
    u32 samples;                /* samples in all chunks */
    struct palchange *pc;
    u32 npc, cappc;
};

struct afile {
    IAVIFileVtbl *vt;
    LONG ref;
    HANDLE h;
    CRITICAL_SECTION cs;
    AVIFILEINFOW info;
    struct astream *s[MAX_STREAMS];
    int ns;
};

/* the bytes at off, size n, or 0 */
int avi_read(struct afile *f, u32 off, void *buf, u32 n);
/* the chunk holding sample pos of stream s, or -1 */
int avi_chunk_of(const struct astream *s, LONG pos);
LONG avi_find(struct astream *s, LONG pos, LONG flags);
PGETFRAME getframe_new(struct astream *s);

#endif
