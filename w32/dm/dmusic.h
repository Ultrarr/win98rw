/* DMUSIC.DLL inside: the DirectMusic object, ports, buffers, DLS
 * collections and their instruments (dmusic.c, port.c, dls.c).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef DMUSIC_INT_H
#define DMUSIC_INT_H
#include "dm.h"
#include <dsound.h>

struct port;

struct dmusic {
    IDirectMusic8 iface;
    LONG ref;
    CRITICAL_SECTION cs;
    IReferenceClock *master;
    IDirectSound *ds;
    HWND hwnd;
    u8 own_ds, active;
    struct port *ports;                 /* created by this object, not counted */
};

IDirectSound *dmusic_dsound(struct dmusic *d);  /* the DirectSound ports play into */
void dmusic_port_gone(struct dmusic *d, struct port *p);

/* ports: the synthesizer (DMSYNTH.DLL) on DirectSound, and WINMM's MIDI
 * outputs (FM, MPU-401) */
#define MIDI_PORTS_MAX 8
u32 midi_port_count(void);
void midi_port_caps(u32 i, DMUS_PORTCAPS *c);
void synth_port_caps(DMUS_PORTCAPS *c);
int midi_port_index(REFGUID g);         /* -1: not one of them */
int midi_port_find(int fm);             /* the first FM (or other) port, -1: none */
struct port *port_next(struct port *p); /* the DirectMusic object's list of ports */
struct port **port_link(struct port *p);
HRESULT port_create(struct dmusic *d, REFCLSID g, DMUS_PORTPARAMS8 *pp, IDirectMusicPort **out);
HRESULT port_activate(struct port *p, BOOL on);
extern const GUID GUID_W98RW_MidiPortBase;

/* buffers */
HRESULT mbuf_create(DWORD size, IDirectMusicBuffer **out);

/* collections */
HRESULT collection_create(REFIID r, void **out);
struct coll;
struct cinst {                          /* an instrument of a collection */
    u32 patch;
    struct chunk ins;                   /* its LIST 'ins ' */
    WCHAR name[64];
};
struct coll {
    IDirectMusicCollection iface;
    IDirectMusicObject obj;
    IPersistStream ps;
    LONG ref;
    DMUS_OBJECTDESC desc;
    u8 *mem;                            /* the DLS file */
    u32 size;
    u32 ninst, nwave;
    struct cinst *inst;
    struct chunk *wave;                 /* the LIST 'wave' chunks, in pool table order */
    u8 builtin;                         /* the default GM set without GM.DLS: no data */
};
struct instr {                          /* IDirectMusicInstrument */
    IDirectMusicInstrument iface;
    LONG ref;
    struct coll *c;
    u32 index;                          /* in c->inst; ~0 for a built-in one */
    u32 patch;                          /* SetPatch may change it */
};
struct instr *instr_from(IDirectMusicInstrument *i);    /* NULL: not one of ours */
void coll_addref(struct coll *c);
void coll_release(struct coll *c);
/* builds the download buffer of wave w of c (dm_free it) */
void *dls_wave_buffer(struct coll *c, u32 w, u32 dlid, u32 append);
/* the download buffer of an instrument; waves[i] is the download id of
 * the instrument's i-th distinct wave, wave_index[] its index in c */
void *dls_inst_buffer(struct coll *c, u32 index, u32 patch, u32 dlid, const DMUS_NOTERANGE *r, u32 nr,
                      u32 (*wave_dlid)(void *ctx, u32 wave), void *ctx);
/* the waves an instrument plays (in ranges r): fills idx, returns count */
u32 dls_inst_waves(struct coll *c, u32 index, const DMUS_NOTERANGE *r, u32 nr, u32 *idx, u32 max);
#endif
