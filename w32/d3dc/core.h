/* D3D8/D3D9 core: what its files share and the front ends do not see.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef D3DC_CORE_H
#define D3DC_CORE_H
#include "d3dc.h"

enum {
    RS_ZENABLE = 7, RS_FILLMODE = 8, RS_SHADEMODE = 9, RS_LINEPATTERN = 10, RS_ZWRITEENABLE = 14,
    RS_ALPHATESTENABLE = 15, RS_LASTPIXEL = 16, RS_SRCBLEND = 19, RS_DESTBLEND = 20, RS_CULLMODE = 22,
    RS_ZFUNC = 23, RS_ALPHAREF = 24, RS_ALPHAFUNC = 25, RS_DITHERENABLE = 26, RS_ALPHABLENDENABLE = 27,
    RS_FOGENABLE = 28, RS_SPECULARENABLE = 29, RS_ZVISIBLE = 30, RS_FOGCOLOR = 34, RS_FOGTABLEMODE = 35,
    RS_FOGSTART = 36, RS_FOGEND = 37, RS_FOGDENSITY = 38, RS_EDGEANTIALIAS = 40, RS_ZBIAS = 47,
    RS_RANGEFOGENABLE = 48, RS_STENCILENABLE = 52, RS_STENCILFAIL = 53, RS_STENCILZFAIL = 54,
    RS_STENCILPASS = 55, RS_STENCILFUNC = 56, RS_STENCILREF = 57, RS_STENCILMASK = 58,
    RS_STENCILWRITEMASK = 59, RS_TEXTUREFACTOR = 60, RS_WRAP0 = 128, RS_CLIPPING = 136, RS_LIGHTING = 137,
    RS_AMBIENT = 139, RS_FOGVERTEXMODE = 140, RS_COLORVERTEX = 141, RS_LOCALVIEWER = 142,
    RS_NORMALIZENORMALS = 143, RS_DIFFUSEMATERIALSOURCE = 145, RS_SPECULARMATERIALSOURCE = 146,
    RS_AMBIENTMATERIALSOURCE = 147, RS_EMISSIVEMATERIALSOURCE = 148, RS_VERTEXBLEND = 151,
    RS_CLIPPLANEENABLE = 152, RS_SOFTWAREVERTEXPROCESSING = 153, RS_POINTSIZE = 154, RS_POINTSIZE_MIN = 155,
    RS_POINTSPRITEENABLE = 156, RS_POINTSCALEENABLE = 157, RS_POINTSCALE_A = 158, RS_POINTSCALE_B = 159,
    RS_POINTSCALE_C = 160, RS_MULTISAMPLEANTIALIAS = 161, RS_MULTISAMPLEMASK = 162, RS_PATCHEDGESTYLE = 163,
    RS_PATCHSEGMENTS = 164, RS_POINTSIZE_MAX = 166, RS_INDEXEDVERTEXBLENDENABLE = 167,
    RS_COLORWRITEENABLE = 168, RS_TWEENFACTOR = 170, RS_BLENDOP = 171, RS_POSITIONDEGREE = 172,
    RS_NORMALDEGREE = 173, RS_SCISSORTESTENABLE = 174, RS_SLOPESCALEDEPTHBIAS = 175,
    RS_ANTIALIASEDLINEENABLE = 176, RS_MINTESSELLATIONLEVEL = 178, RS_MAXTESSELLATIONLEVEL = 179,
    RS_ADAPTIVETESS_X = 180, RS_ADAPTIVETESS_Y = 181, RS_ADAPTIVETESS_Z = 182, RS_ADAPTIVETESS_W = 183,
    RS_ENABLEADAPTIVETESSELLATION = 184, RS_TWOSIDEDSTENCILMODE = 185, RS_CCW_STENCILFAIL = 186,
    RS_CCW_STENCILZFAIL = 187, RS_CCW_STENCILPASS = 188, RS_CCW_STENCILFUNC = 189, RS_COLORWRITEENABLE1 = 190, RS_COLORWRITEENABLE2 = 191,
    RS_COLORWRITEENABLE3 = 192, RS_BLENDFACTOR = 193, RS_SRGBWRITEENABLE = 194, RS_DEPTHBIAS = 195,
    RS_WRAP8 = 198, RS_SEPARATEALPHABLENDENABLE = 206, RS_SRCBLENDALPHA = 207, RS_DESTBLENDALPHA = 208,
    RS_BLENDOPALPHA = 209,
};
/* texture stage states */
enum { TSS_COLOROP = 1, TSS_COLORARG1, TSS_COLORARG2, TSS_ALPHAOP, TSS_ALPHAARG1, TSS_ALPHAARG2,
       TSS_BUMPENVMAT00, TSS_BUMPENVMAT01, TSS_BUMPENVMAT10, TSS_BUMPENVMAT11, TSS_TEXCOORDINDEX,
       TSS_BUMPENVLSCALE = 22, TSS_BUMPENVLOFFSET, TSS_TEXTURETRANSFORMFLAGS, TSS_COLORARG0 = 26,
       TSS_ALPHAARG0, TSS_RESULTARG, TSS_CONSTANT = 32 };
/* sampler states (D3D9) and the DX7 stage states they become */
enum { SS_ADDRESSU = 1, SS_ADDRESSV, SS_ADDRESSW, SS_BORDERCOLOR, SS_MAGFILTER, SS_MINFILTER, SS_MIPFILTER,
       SS_MIPMAPLODBIAS, SS_MAXMIPLEVEL, SS_MAXANISOTROPY };
enum { TSS7_ADDRESSU = 13, TSS7_ADDRESSV, TSS7_BORDERCOLOR, TSS7_MAGFILTER, TSS7_MINFILTER, TSS7_MIPFILTER,
       TSS7_MIPMAPLODBIAS, TSS7_MAXMIPLEVEL, TSS7_MAXANISOTROPY };

#define F1 0x3F800000u              /* 1.0f */

static inline float as_f(DWORD v) { union { DWORD u; float f; } x; x.u = v; return x.f; }

/* state.c */
float *transform_ptr(struct dc_state *s, DWORD which);          /* NULL: no such one */
float (*all_worlds(struct dc_state *s))[16];                    /* s->worlds, made when there is none; NULL: no memory */
/* the device's state, or that of the block being recorded */
static inline struct dc_state *target(struct dc_dev *d) { return d->recording ? &d->recording->s : &d->st; }
void hold(struct dc_dev *d, void **slot, void *obj);            /* a slot of the state with a reference */
void set_decl(struct dc_decl **slot, struct dc_decl *x);
void set_vs(struct dc_vs **slot, struct dc_vs *v);
void state_release(struct dc_dev *d, struct dc_state *s);

/* sync.c: the back end gets the changes named in what (CH_*) */
void send_changes(struct dc_dev *d, DWORD what);
static inline void sync(struct dc_dev *d, DWORD what)
{
    if (d->changes.what & what)
        send_changes(d, what);
}

/* draw.c */
struct src {                    /* where the vertex data of each stream is */
    const BYTE *base[DC_STREAMS];
    DWORD stride[DC_STREAMS];
};
int grow(void **p, DWORD *max, DWORD n, DWORD size, DWORD used);    /* room for n elements; the first used ones stay */

DWORD to_color(const float *c);                                 /* four floats, 0..1, to a D3DCOLOR */

/* shade.c: with the vertex shader of the state */
HRESULT draw_shader(struct dc_dev *d, const struct dc_decl *dl, const struct src *s, DWORD pt, DWORD first,
                    DWORD nv, const WORD *idx, DWORD ni);
HRESULT process_shader(struct dc_dev *d, const struct dc_decl *dl, const struct src *s, DWORD first, DWORD n,
                       DWORD fvf, BYTE *out);
#endif
