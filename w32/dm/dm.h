/* Shared by our DirectMusic DLLs (DMUSIC, DMSYNTH, DMLOADER, DMIME,
 * DMBAND): object creation, RIFF chunks in memory, wide strings, the
 * system clock, what all loadable objects have (w32/lib/com.h: the rest
 * of COM). Each DLL links its own copy of dmcom.c.
 * See docs/directx/dmusic.md.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef DM_H
#define DM_H
#define COBJMACROS
#define NONAMELESSUNION
#include <windows.h>
#include <mmsystem.h>
#include <objbase.h>
#include <dsound.h>
#include <dmusici.h>
#include <dmusicf.h>
#include <dmusics.h>
#include <dmplugin.h>
#include <dmksctrl.h>
#include <stddef.h>
#include "../lib/com.h"

#ifndef IKsControl_KsProperty
#define IKsControl_QueryInterface(p, a, b) (p)->lpVtbl->QueryInterface(p, a, b)
#define IKsControl_AddRef(p) (p)->lpVtbl->AddRef(p)
#define IKsControl_Release(p) (p)->lpVtbl->Release(p)
#define IKsControl_KsProperty(p, a, b, c, d, e) (p)->lpVtbl->KsProperty(p, a, b, c, d, e)
#endif

typedef signed int s32;

/* ------------------------------------------------------------ COM */

static inline int null_guid(REFGUID a) { static const GUID z; return same_guid(a, &z); }

/* CoCreateInstance, and when OLE32 does not know the class (no registry
 * entry), the DLL of ours that serves it, loaded directly */
HRESULT dm_create(REFCLSID c, REFIID r, void **out);

void *mem_grow(void *p, u32 n);         /* a larger mem_alloc block, new bytes zeroed */

/* ------------------------------------------------------------ time */

REFERENCE_TIME dm_sysclock(void);       /* 100 ns units since boot */
REFERENCE_TIME dm_now(IReferenceClock *c);      /* the clock's time, NULL: the system clock */
IReferenceClock *dm_new_sysclock(void); /* a reference clock on it */

/* KsProperty of an object, DMUS_E_UNKNOWN_PROPERTY when it has no IKsControl */
HRESULT dm_property(IUnknown *u, KSPROPERTY *p, ULONG plen, void *data, ULONG n, ULONG *ret);
/* a DirectSound of our own with the priority level, for the window (NULL:
 * the desktop's); NULL: there is none */
IDirectSound *dm_new_dsound(HWND hwnd);

/* ------------------------------------------------------------ strings */

void wcopy(WCHAR *d, const WCHAR *s, unsigned n);       /* always ends with 0 */
int wieq(const WCHAR *a, const WCHAR *b);               /* case-insensitive equal (ASCII) */
void wtoa(char *d, const WCHAR *s, unsigned n);         /* ANSI code page */
void atow(WCHAR *d, const char *s, unsigned n);

/* ------------------------------------------------------------ RIFF */

/* a chunk in memory: id, size, data; for RIFF and LIST also the form
 * type, with data and size then past it */
struct chunk {
    u32 id, type, size;
    const u8 *data;
};
#define FCC(a, b, c, d) ((u32)(u8)(a) | ((u32)(u8)(b) << 8) | ((u32)(u8)(c) << 16) | ((u32)(u8)(d) << 24))
#define ID_RIFF FCC('R', 'I', 'F', 'F')
#define ID_LIST FCC('L', 'I', 'S', 'T')

/* the chunks inside parent, one by one: *pos starts at 0 */
int riff_next(const struct chunk *parent, u32 *pos, struct chunk *c);
/* the first chunk with this id (and form type for RIFF/LIST, 0 = any) */
int riff_find(const struct chunk *parent, u32 id, u32 type, struct chunk *c);
/* the whole memory as one chunk: a RIFF form when it is one */
int riff_open(const u8 *mem, u32 size, struct chunk *c);
static inline u16 rd16(const u8 *p) { return (u16)(p[0] | p[1] << 8); }
static inline u32 rd32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
static inline u32 be32(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }
static inline u16 be16(const u8 *p) { return (u16)(p[0] << 8 | p[1]); }
/* copies a fixed structure out of a chunk that may be shorter or longer
 * (later DirectX versions grew several of them) */
void chunk_get(const struct chunk *c, void *d, u32 n);

/* a read-only stream on a file (path) or on memory (stream.c); the
 * loader, if any, is what IDirectMusicGetLoader gives */
HRESULT stream_new(IDirectMusicLoader *l, const char *path, const u8 *mem, u64 size, IStream **out);

/* reads what is left of a stream into memory (mem_free it) */
HRESULT stream_read_all(IStream *s, u8 **mem, u32 *size);

/* the object descriptor parts of a RIFF form: guid, version, name ...
 * (DMUS_FOURCC_GUID_CHUNK, _VERSION_, UNFO/UNAM, _CATEGORY_), into d */
/* the INAM name (ANSI) of a DLS file's INFO list, 0: none */
int info_name(const struct chunk *info, WCHAR *name, unsigned max);
void desc_from_riff(const struct chunk *form, DMUS_OBJECTDESC *d);
void desc_copy(DMUS_OBJECTDESC *d, const DMUS_OBJECTDESC *s);   /* only the valid fields */

/* The IDirectMusicObject and IPersistStream faces of an object that is
 * loaded from a file, a field of the object. */
struct dmobj_kind {
    const GUID *clsid;
    HRESULT unreadable;                 /* ParseDescriptor when the stream cannot be read, 0: its error */
    HRESULT (*parse)(const u8 *mem, u32 size, DMUS_OBJECTDESC *d);  /* the descriptor of a file; d is empty */
    /* the object from a file (*mem = NULL: it keeps the memory) */
    HRESULT (*load)(void *of, u8 **mem, u32 size, IStream *src);
};
struct dmobj {
    IDirectMusicObject obj;
    IPersistStream ps;
    void *of;                           /* the object */
    const struct dmobj_kind *kind;
    DMUS_OBJECTDESC desc;
};
void dmobj_init(struct dmobj *o, void *of, const struct dmobj_kind *kind);
void desc_init(DMUS_OBJECTDESC *d, const GUID *clsid);  /* empty but for the class (NULL: that too) */
/* what those faces add to an object's list of interfaces */
#define DMOBJ_IFS(type, field) { &IID_IDirectMusicObject, offsetof(type, field.obj) }, \
    { &IID_IPersistStream, offsetof(type, field.ps) }, { &IID_IPersist, offsetof(type, field.ps) }
#endif
