/* The common core of D3D8.DLL and D3D9.DLL for win98rw (stage DX-8 of
 * docs/directx/plan.md, design in docs/directx/d3d8.md).
 *
 *   program
 *     | COM: IDirect3D8/9, devices, surfaces, textures, buffers, shaders
 *   front end (w32/d3d8, w32/d3d9): the interfaces of one version, its
 *     |       state numbers turned into the core's
 *   core (this directory): resources, vertex declarations, state, state
 *     |       blocks, the vertex shader interpreter, clipping
 *   back end (be7.c, bepixel.c, bepage.c): DirectDraw 7 surfaces and an
 *           IDirect3DDevice7 of D3DIM.DLL, so all drawing ends up as the
 *           same DrawPrimitives2 commands as Direct3D 3-7 and goes to the
 *           same drivers
 *
 * Only the back end includes the DirectX 7 headers; the front ends include
 * the DirectX 8 or 9 ones. Their types clash, so this header uses neither:
 * states are plain numbers, matrices float[16], lights and materials the
 * shared layout of D3DLIGHT7/8/9 and D3DMATERIAL7/8/9.
 *
 * Written from the DirectX 8 and 9 SDK documentation and the bytecode
 * format of its shader reference; no Microsoft code was looked at.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef D3DC_H
#define D3DC_H
#include "../lib/mini.h"

/* HRESULTs, the same numbers in DirectX 7, 8 and 9 (facility 876h) */
#define DC_HR(c) ((HRESULT)(0x88760000u | (c)))
#define DC_OK 0
#define DC_INVALIDCALL DC_HR(2156)
#define DC_NOTAVAILABLE DC_HR(2154)
#define DC_OUTOFVIDEOMEMORY DC_HR(380)
#define DC_DEVICELOST DC_HR(2152)
#define DC_DEVICENOTRESET DC_HR(2153)
#define DC_WASSTILLDRAWING DC_HR(540)
#define DC_NOTFOUND DC_HR(2150)
#define DC_MOREDATA DC_HR(2151)
#define DC_OUTOFMEMORY ((HRESULT)0x8007000Eu)

extern int dc_trace;
HRESULT dc_result(const char *method, HRESULT hr);
HRESULT dc_draw_result(const char *method, HRESULT hr);
HRESULT dc_create_result(HRESULT hr);               /* of a surface or the back end that did not get made */
#define dc_hr(h) dc_result(__func__, h)
#define DCTRACE(...) do { if (dc_trace) dbgout("d3d8/9: " __VA_ARGS__); } while (0)

/* --------------------------------------------------------------- formats */

/* D3DFORMAT numbers, the same in D3D8 and D3D9 */
enum {
    FMT_UNKNOWN = 0, FMT_R8G8B8 = 20, FMT_A8R8G8B8 = 21, FMT_X8R8G8B8 = 22, FMT_R5G6B5 = 23,
    FMT_X1R5G5B5 = 24, FMT_A1R5G5B5 = 25, FMT_A4R4G4B4 = 26, FMT_R3G3B2 = 27, FMT_A8 = 28,
    FMT_X4R4G4B4 = 30, FMT_A8B8G8R8 = 32, FMT_X8B8G8R8 = 33, FMT_P8 = 41, FMT_L8 = 50,
    FMT_A8L8 = 51, FMT_D16_LOCKABLE = 70, FMT_D32 = 71, FMT_D15S1 = 73, FMT_D24S8 = 75,
    FMT_D24X8 = 77, FMT_D24X4S4 = 79, FMT_D16 = 80, FMT_VERTEXDATA = 100, FMT_INDEX16 = 101,
    FMT_INDEX32 = 102,
};

struct fmt_info {
    DWORD fmt;
    BYTE bpp, depth, stencil;   /* bits per pixel; for depth formats their bits */
    BYTE flags;                 /* FI_* */
    DWORD r, g, b, a;           /* channel masks of colour formats */
};
#define FI_DISPLAY 1            /* a display mode / back buffer format */
#define FI_TEXTURE 2            /* the rasterizer samples it */
#define FI_TARGET 4             /* the rasterizer draws into it */
#define FI_DEPTH 8
#define FI_LOCKABLE 16          /* depth formats only */
const struct fmt_info *fmt_find(DWORD fmt);         /* NULL: not one we know */
DWORD fmt_pitch(DWORD fmt, DWORD w);

/* ---------------------------------------------------------- the back end */

struct be;                      /* DirectDraw 7 + Direct3D 7 objects of one device */
typedef void be_surf;           /* an IDirectDrawSurface7 */

struct be_mode { DWORD w, h, fmt, refresh; };
int be_modes(struct be_mode *out, int max);         /* full screen modes; count */
int be_desktop(struct be_mode *m);                  /* the desktop's mode; 0 if unknown */

/* what the front ends need of the D3DDEVICEDESC7 of the device D3D8/9 use */
struct be_caps {
    DWORD dev_caps;
    DWORD misc, raster, zcmp, src, dst, acmp, shade, tex, filter, addr;     /* of triangles */
    DWORD max_tex_w, max_tex_h, max_repeat, max_aspect, max_aniso;
    float guard_l, guard_t, guard_r, guard_b, extents_adjust;
    DWORD stencil_caps, texop_caps;
    WORD max_stages, max_textures;
    DWORD max_lights, vp_caps;
    WORD max_clip_planes, max_blend_mats;
    int hal;                    /* the device is a hardware driver, not the rasterizer */
};
int be_get_caps(struct be_caps *c);                 /* 0: no Direct3D device */

struct be_params {
    HWND focus, hwnd;           /* cooperative level window, output window */
    int windowed;
    DWORD w, h, fmt, refresh;   /* back buffer; for full screen also the mode */
    int backbuffers;            /* one to three back buffers */
    DWORD window_fmt;           /* windowed target can have alpha on an X8 desktop */
    int copy;                   /* SwapEffect COPY: Present copies instead of flipping */
    int novsync;                /* PresentationInterval IMMEDIATE */
    DWORD zfmt;                 /* automatic depth buffer, 0 for none */
    int lockable;               /* back buffer lockable (we always can) */
    int multithread, fpu_preserve;
};
HRESULT be_open(struct be **out, const struct be_params *p);
void be_close(struct be *b);
HRESULT be_reset(struct be *b, const struct be_params *p);
HRESULT be_coop(struct be *b);                      /* DC_OK, DC_DEVICELOST or DC_DEVICENOTRESET */
be_surf *be_backbuffer(struct be *b, UINT i);               /* the device's render target (no reference) */
be_surf *be_depth(struct be *b);                    /* its automatic depth buffer or NULL */
be_surf *be_front(struct be *b);                    /* the primary surface */
DWORD be_vidmem(struct be *b);
void be_gamma(struct be *b, const WORD *ramp);      /* 3 x 256 */
int be_get_gamma(struct be *b, WORD *ramp);
int be_scanline(struct be *b, DWORD *line, int *vblank);

/* surfaces */
#define BE_PLAIN 0              /* offscreen plain in system memory */
#define BE_TARGET 1             /* render target */
#define BE_DEPTH 2
#define BE_TEXTURE 3
#define BE_TEXTURE_RT 4         /* a texture that is also a render target */
be_surf *be_cpu_level(struct be *b, DWORD w, DWORD h, DWORD fmt, void *bits, HRESULT *hr);
be_surf *be_surf_create(struct be *b, DWORD w, DWORD h, DWORD fmt, int kind, int levels, HRESULT *hr);
void be_surf_release(be_surf *s);
/* a cube map: its first face; be_cube_face has all six, in Direct3D's order */
be_surf *be_cube_create(struct be *b, DWORD edge, DWORD fmt, int kind, int levels, HRESULT *hr);
be_surf *be_cube_face(be_surf *root, int face);     /* borrowed from the first face */
be_surf *be_next_mip(be_surf *s);                  /* borrowed from the root surface */
HRESULT be_lock(be_surf *s, const RECT *r, int readonly, void **bits, int *pitch);
void be_unlock(be_surf *s);
/* sizes may differ; filter: a 2x2 box instead of the nearest pixel (mip levels, StretchRect LINEAR) */
HRESULT be_copy(be_surf *dst, const RECT *dr, be_surf *src, const RECT *sr, int filter);
HRESULT be_fill(be_surf *dst, const RECT *r, DWORD argb);
HRESULT be_getdc(be_surf *s, HDC *dc);
void be_releasedc(be_surf *s, HDC dc);
/* a 32-bit ARGB cursor image onto a surface (alpha >= 128 is drawn) */
void be_draw_cursor(be_surf *s, const DWORD *argb, int w, int h, int x, int y);

/* state, in DirectX 7 numbers (D3DRENDERSTATE_*, D3DTSS_*, D3DTRANSFORMSTATE_*) */
void be_rs(struct be *b, DWORD s, DWORD v);
void be_tss(struct be *b, DWORD stage, DWORD t, DWORD v);
void be_transform(struct be *b, DWORD t, const float *m);
HRESULT be_light(struct be *b, DWORD i, const void *light);         /* D3DLIGHT7 layout */
HRESULT be_light_enable(struct be *b, DWORD i, int on);
void be_material(struct be *b, const void *mat);                     /* D3DMATERIAL7 layout */
void be_viewport(struct be *b, const DWORD *vp);    /* x, y, w, h, then min and max z as floats */
void be_clip_plane(struct be *b, DWORD i, const float *p);
HRESULT be_texture(struct be *b, DWORD stage, be_surf *tex);
HRESULT be_target(struct be *b, be_surf *rt, be_surf *zb);
HRESULT be_clear(struct be *b, DWORD n, const RECT *r, DWORD flags, DWORD color, float z, DWORD stencil);
HRESULT be_scene(struct be *b, int begin);
HRESULT be_validate(struct be *b, DWORD *passes);

/* drawing; pt is a D3DPRIMITIVETYPE, vertices in the FVF layout with the
 * given stride, at most 65535 of them; indices 16-bit. tight: the stride is
 * the size of such a vertex */
HRESULT be_draw(struct be *b, DWORD pt, DWORD fvf, const void *v, DWORD stride, int tight,
                DWORD nv, const WORD *idx, DWORD ni);
/* fixed function ProcessVertices: n vertices of fvf to XYZRHW ones */
HRESULT be_process(struct be *b, DWORD fvf, const void *v, DWORD stride, DWORD n, DWORD out_fvf, void *out,
                   DWORD out_stride, int lighting);

HRESULT be_present(struct be *b, const RECT *src, const RECT *dst, HWND over);
/* Present of an additional swap chain or a windowed device: copy to a window */
HRESULT be_present_surface(struct be *b, be_surf *s, const RECT *src, const RECT *dst, HWND w);

/* ------------------------------------------------------- FVF and vertices */

struct fvf_layout {             /* offsets of the components in a vertex */
    DWORD normal, diffuse, specular;
    DWORD tex[9];               /* tex[ntex] is the size of the vertex */
    int ntex;
};
void fvf_layout(DWORD fvf, struct fvf_layout *l);
DWORD fvf_stride(DWORD fvf);

/* a vertex element (D3DVERTEXELEMENT9 with the D3D8 register) */
struct dc_elem {
    BYTE stream, type, method, usage, index;
    BYTE reg;                   /* D3D8: the input register; D3D9: set per shader */
    WORD offset;
};
/* D3DDECLTYPE */
enum { DT_FLOAT1, DT_FLOAT2, DT_FLOAT3, DT_FLOAT4, DT_D3DCOLOR, DT_UBYTE4, DT_SHORT2, DT_SHORT4,
       DT_UBYTE4N, DT_SHORT2N, DT_SHORT4N, DT_USHORT2N, DT_USHORT4N, DT_UDEC3, DT_DEC3N,
       DT_FLOAT16_2, DT_FLOAT16_4, DT_UNUSED = 17 };
/* D3DDECLUSAGE */
enum { DU_POSITION, DU_BLENDWEIGHT, DU_BLENDINDICES, DU_NORMAL, DU_PSIZE, DU_TEXCOORD, DU_TANGENT,
       DU_BINORMAL, DU_TESSFACTOR, DU_POSITIONT, DU_COLOR, DU_FOG, DU_DEPTH, DU_SAMPLE };
#define DECL_MAX 32
struct dc_decl {
    LONG ref;
    int n;
    struct dc_elem e[DECL_MAX];
    DWORD fvf;                  /* the same as an FVF in one stream, or 0 */
    DWORD fvf_mask;             /* the FVF it describes as far as fixed function goes */
    DWORD size;                 /* of a vertex of fvf */
    float defconst[16][4];      /* D3D8 D3DVSD_CONST: constants it loads */
    int nconst, const_base;
    void *obj;                  /* D3D9: its COM object, freed with it */
};
int decl_size(DWORD type);
int decl_from_fvf(struct dc_decl *d, DWORD fvf);
void decl_finish(struct dc_decl *d);                /* fvf, fvf_mask */
/* read element e of a vertex at p as four floats (defaults 0, 0, 0, 1) */
void decl_read(const struct dc_elem *e, const BYTE *p, float *out);

/* ----------------------------------------------------------- vertex shaders */

#define VS_INPUTS 16
#define VS_CONSTS 256

struct vs_ins;
struct vs_step;
struct dc_vs {
    LONG ref;
    DWORD version;              /* 0xFFFE0101 ... */
    DWORD *code;                /* the bytecode as given (for GetFunction) */
    DWORD code_len;             /* in DWORDs */
    struct vs_ins *ins;
    int nins;
    BYTE in_usage[VS_INPUTS], in_index[VS_INPUTS];  /* dcl of vs_2_0; 0xFF none */
    DWORD in_read;              /* bit per input register */
    int consts;                 /* the last constant it names, plus one */
    DWORD out_written;          /* bit per VS_OUTS register (vs.h) */
    DWORD out_whole;            /* those that every vertex writes all of */
    int alone;                  /* its flow depends on the vertex: one at a time */
    int ndef;                   /* constants the shader defines (def), applied before running */
    struct vs_def {
        WORD reg;
        BYTE kind;              /* 0 float, 1 int, 2 bool */
        union { float f[4]; int i[4]; } v;
    } *defs;
    struct dc_decl *decl;       /* D3D8: the declaration it was created with */
    void *obj;                  /* D3D9: its COM object, freed with it */
    /* what a draw goes through (vscomp.c), for the registers for_run */
    struct vs_step *each, *once;        /* for every few vertices, once */
    void *for_run;
    int straight, addressed;    /* no flow control; constants by a0 */
    DWORD out_same, out_twice;  /* outputs the same for all vertices; those written by more than one instruction */
};
/* 0 on success; err (if not NULL) gets a short reason */
int vs_create(struct dc_vs *vs, const DWORD *code, DWORD maxver, const char **err);
void vs_free(struct dc_vs *vs);

/* the constants a shader runs with */
struct vs_consts {
    float f[VS_CONSTS][4];
    int i[16][4];
    BOOL b[16];
};

/* --------------------------------------------------------------- the core */

struct dc_res {                 /* a resource: surface, texture or buffer */
    int type;                   /* RES_* */
    DWORD fmt, usage, pool, w, h, levels, size, fvf;
    be_surf *surf;              /* surfaces and textures */
    BYTE *mem;                  /* buffers, volumes and CPU-only surface data */
    int lock_count;
    DWORD lod, priority;
};
enum { RES_SURFACE = 1, RES_VOLUME, RES_TEXTURE, RES_VOLUMETEXTURE, RES_CUBETEXTURE, RES_VB, RES_IB };

#define DC_STREAMS 16
#define DC_STAGES 8
#define DC_LIGHTS_MAX 4096
#define DC_RS 256               /* render states, the D3D9 numbers fit */
#define DC_TSS 33
#define DC_SAMP 14

/* the core's state, as the program set it (D3D9 numbering: sampler
 * states separate from texture stage states) */
struct dc_state {
    DWORD rs[DC_RS];
    DWORD tss[DC_STAGES][DC_TSS];
    DWORD samp[DC_STAGES][DC_SAMP];
    void *tex[DC_STAGES];       /* the front end's texture object (it holds the references) */
    float world[4][16], view[16], proj[16], texm[DC_STAGES][16];
    float (*worlds)[16];        /* all 256 once a program sets one above the third, or NULL: only kept,
                                 * the pipeline blends with four */
    DWORD viewport[6];
    float material[17];
    float clip[6][4];
    struct dc_light {
        BYTE set, on, changed;          /* changed: not sent yet */
        float l[26];                    /* D3DLIGHT7 layout */
    } *lights;
    int nlights;
    void *vb[DC_STREAMS];       /* front end objects */
    DWORD stride[DC_STREAMS], soffset[DC_STREAMS], sfreq[DC_STREAMS];
    void *ib;
    int base_vertex;            /* D3D8 SetIndices, D3D9 DrawIndexedPrimitive */
    DWORD fvf;                  /* fixed function vertex format, or 0 */
    struct dc_decl *decl;       /* the vertex declaration (D3D9, or made from an FVF) */
    struct dc_vs *vs;           /* NULL: fixed function */
    DWORD vs_handle;            /* D3D8: what SetVertexShader took */
    struct vs_consts vsc;
    DWORD scissor[4];
    DWORD palette;
};

/* which states a state block holds */
struct dc_mask {
    DWORD rs[DC_RS / 32];
    DWORD tss[DC_STAGES];       /* bit per type */
    DWORD samp[DC_STAGES];
    DWORD tex;                  /* bit per stage */
    DWORD transform;            /* bits: 0-3 world, 4 view, 5 proj, 8.. texture */
    DWORD worlds[8];            /* the other world matrices, bit per number */
    int viewport, material, clip, lights, indices, fvf, decl, vs, vs_handle, scissor, palette;
    DWORD streams, vsc_f[VS_CONSTS / 32], vsc_i, vsc_b;         /* bits by number */
    int vsc;                    /* some of vsc_* are set */
};

struct dc_block {
    struct dc_mask m;
    struct dc_state s;
    struct dc_block *next;
    DWORD handle;
    int filled;                 /* CreateStateBlock has captured the state */
};

struct dc_dev;
/* what the core needs from the front end's objects */
struct dc_ops {
    struct dc_res *(*res_of)(void *obj);            /* the resource of a texture or buffer */
    void (*addref)(void *obj);
    void (*release)(void *obj);
};

/* Software cursor of the primary swap chain. Reset preserves its image. */
struct dc_cursor {
    DWORD *pixels;              /* NULL: none yet */
    int w, h, hot_x, hot_y, x, y, visible;
};

/* what of the state the back end was not told yet (sync.c) */
struct dc_changes {
    DWORD what;                 /* CH_*: which of the masks below are not empty */
    DWORD rs[DC_RS / 32], tss[DC_STAGES], samp[DC_STAGES];     /* bits by number */
    DWORD tex, transform, clip;
};
enum { CH_RS = 1, CH_STAGES = 2, CH_TEX = 4, CH_TRANSFORM = 8, CH_CLIP = 0x10, CH_VIEWPORT = 0x20, CH_MATERIAL = 0x40,
       CH_LIGHTS = 0x80, CH_ALL = 0xFF };

/* what the back end has, in its numbers: a state that was changed and
 * changed back between two draws is not sent */
struct dc_sent {
    int none;                   /* a new device: it has nothing yet */
    DWORD rs[153];
    DWORD tss[DC_STAGES][25];
    be_surf *tex[DC_STAGES];
};


struct dc_dev {
    struct be *be;
    const struct dc_ops *ops;
    int ver;                    /* 8 or 9 */
    struct be_params params;
    struct dc_state st;
    struct dc_changes changes;
    struct dc_sent sent;
    struct dc_block *recording, *blocks;
    DWORD next_block;
    int in_scene, swvp;
    struct dc_decl fvf_decl;    /* the declaration of an FVF: st.fvf's once a draw needed it */
    WORD *idx;                  /* the indices of the draw, from the first vertex on */
    DWORD idx_max;
    BYTE *conv;                 /* converted vertices for the fixed function path */
    DWORD conv_max;
    /* the vertex shader path (shade.c) */
    void *run;                  /* struct vs_run (vs.h), the registers of a running shader, at the next 16 bytes */
    BYTE *tl;                   /* what goes to the back end */
    DWORD tl_max;
    WORD *tlidx;                /* the indices when something was clipped */
    DWORD tlidx_max;
    WORD *codes;                /* which planes each vertex is outside of */
    DWORD codes_max;
    float *raw;                 /* clip space vertices, for the clipped primitives */
    DWORD raw_max;
    struct dc_cursor cursor;
    struct dc_palettes *palettes;
};

HRESULT dc_init(struct dc_dev *d, const struct be_params *p, int ver, const struct dc_ops *ops);
void dc_free(struct dc_dev *d);
HRESULT dc_set_cursor(struct dc_dev *d, UINT x, UINT y, const struct dc_res *image);
void dc_move_cursor(struct dc_dev *d, int x, int y);
BOOL dc_show_cursor(struct dc_dev *d, BOOL show);
HRESULT dc_present(struct dc_dev *d, const RECT *src, const RECT *dst, HWND w);
void dc_defaults(struct dc_dev *d);                 /* states after CreateDevice and Reset */
void dc_free_palettes(struct dc_dev *d);

/* A scene sets thousands of these, most to what they are already. The
 * caller has checked the numbers. */
void dc_record_rs(struct dc_dev *d, DWORD s, DWORD v);
void dc_record_tss(struct dc_dev *d, DWORD stage, DWORD t, DWORD v);
void dc_record_samp(struct dc_dev *d, DWORD stage, DWORD t, DWORD v);
#define TSS_BIT(t) (1u << ((t) & 31))    /* in a mask; 32 takes bit 0, which no state has */
static inline void dc_set_rs(struct dc_dev *d, DWORD s, DWORD v)
{
    if (d->recording) {
        dc_record_rs(d, s, v);
    } else if (d->st.rs[s] != v) {
        d->st.rs[s] = v;
        d->changes.rs[s / 32] |= 1u << (s % 32);
        d->changes.what |= CH_RS;
    }
}
static inline void dc_set_tss(struct dc_dev *d, DWORD stage, DWORD t, DWORD v)
{
    if (d->recording) {
        dc_record_tss(d, stage, t, v);
    } else if (d->st.tss[stage][t] != v) {
        d->st.tss[stage][t] = v;
        d->changes.tss[stage] |= TSS_BIT(t);
        d->changes.what |= CH_STAGES;
    }
}
static inline void dc_set_samp(struct dc_dev *d, DWORD stage, DWORD t, DWORD v)
{
    if (d->recording) {
        dc_record_samp(d, stage, t, v);
    } else if (d->st.samp[stage][t] != v) {
        d->st.samp[stage][t] = v;
        d->changes.samp[stage] |= 1u << t;
        d->changes.what |= CH_STAGES;
    }
}
void dc_set_transform(struct dc_dev *d, DWORD which, const float *m);   /* DCT_* */
enum { DCT_WORLD0 = 0, DCT_WORLD3 = 3, DCT_VIEW = 4, DCT_PROJ = 5, DCT_TEX0 = 8, DCT_WORLDS = 256 };    /* DCT_WORLDS + 4 to + 255 */
const float *dc_get_transform(struct dc_dev *d, DWORD which);
void dc_set_vs_handle(struct dc_dev *d, DWORD h);
HRESULT dc_set_light(struct dc_dev *d, DWORD i, const float *l);
HRESULT dc_get_light(struct dc_dev *d, DWORD i, float *l);
HRESULT dc_light_enable(struct dc_dev *d, DWORD i, int on);
HRESULT dc_get_light_enable(struct dc_dev *d, DWORD i, BOOL *on);
void dc_set_material(struct dc_dev *d, const float *m);
HRESULT dc_set_viewport(struct dc_dev *d, const DWORD *vp);
void dc_set_clip(struct dc_dev *d, DWORD i, const float *p);
HRESULT dc_set_texture(struct dc_dev *d, DWORD stage, void *tex);
void dc_set_stream(struct dc_dev *d, DWORD n, void *vb, DWORD offset, DWORD stride);
DWORD dc_stream_stride(struct dc_dev *d, DWORD n);
void dc_set_indices(struct dc_dev *d, void *ib, int base);
void dc_set_fvf(struct dc_dev *d, DWORD fvf);
void dc_set_decl(struct dc_dev *d, struct dc_decl *decl);
void dc_set_vs(struct dc_dev *d, struct dc_vs *vs);
HRESULT dc_set_vsc(struct dc_dev *d, int kind, DWORD reg, const void *v, DWORD count);   /* kind 0 f, 1 i, 2 b */
HRESULT dc_get_vsc(struct dc_dev *d, int kind, DWORD reg, void *v, DWORD count);
void dc_release_all(struct dc_dev *d);              /* drop the references state holds */
/* drop a reference to a declaration or a shader (freed, with its COM object, at 0) */
void dc_decl_unref(struct dc_decl *x);
void dc_set_scissor(struct dc_dev *d, const DWORD *rect);   /* left, top, right, bottom (kept, not applied) */
HRESULT dc_set_palette_entries(struct dc_dev *d, UINT n, const PALETTEENTRY *entries);
HRESULT dc_get_palette_entries(const struct dc_dev *d, UINT n, PALETTEENTRY *entries);
HRESULT dc_set_palette(struct dc_dev *d, UINT n);
void dc_vs_unref(struct dc_vs *v);

/* QueryInterface of an object that has one interface: iids lists it and
 * those it derives from, up to a NULL */
HRESULT com_query(void *This, REFIID riid, void **out, const GUID *const *iids);
#define QUERY(...) com_query(This, riid, out, (const GUID *const[]){ &IID_IUnknown, __VA_ARGS__, NULL })

/* private data of a resource (SetPrivateData), the same in D3D8 and D3D9 */
struct priv {
    GUID g;
    DWORD size, flags;
    struct priv *next;
    BYTE data[];
};
HRESULT priv_set(struct priv **l, REFGUID g, const void *data, DWORD size, DWORD flags);
HRESULT priv_get(struct priv **l, REFGUID g, void *data, DWORD *size);
HRESULT priv_free(struct priv **l, REFGUID g);
void priv_clear(struct priv **l);

/* state blocks */
struct dc_block *dc_block_new(struct dc_dev *d, int type);     /* D3DSBT_*: 1 all, 2 pixel, 3 vertex; 0 empty */
void dc_block_capture(struct dc_dev *d, struct dc_block *b);
void dc_block_apply(struct dc_dev *d, struct dc_block *b);
void dc_block_free(struct dc_dev *d, struct dc_block *b);
HRESULT dc_begin_block(struct dc_dev *d);
struct dc_block *dc_end_block(struct dc_dev *d);

/* what needs the state in the back end first */
HRESULT dc_clear(struct dc_dev *d, DWORD n, const RECT *r, DWORD flags, DWORD color, float z, DWORD stencil);
HRESULT dc_validate(struct dc_dev *d, DWORD *passes);
/* the textures alone, so that those no longer set give their memory back */
void dc_send_textures(struct dc_dev *d);

/* drawing: user pointer or the stream sources */
HRESULT dc_draw(struct dc_dev *d, DWORD pt, DWORD start, DWORD count);
HRESULT dc_draw_indexed(struct dc_dev *d, DWORD pt, int base, DWORD minv, DWORD nv, DWORD start, DWORD count);
HRESULT dc_draw_up(struct dc_dev *d, DWORD pt, DWORD count, const void *v, DWORD stride);
HRESULT dc_draw_indexed_up(struct dc_dev *d, DWORD pt, DWORD minv, DWORD nv, DWORD count, const void *idx,
                           int idx32, const void *v, DWORD stride);
HRESULT dc_process(struct dc_dev *d, DWORD src_start, DWORD dst_index, DWORD n, struct dc_res *dst, DWORD dst_fvf);
#endif
