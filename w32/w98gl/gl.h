/* W98GL.DLL: OpenGL 1.1 in software (docs/cleanroom/opengl-software.md).
 *
 *   program -> OPENGL32.DLL (function table) -> s_Name functions here
 *     attrib.c, get.c   state, errors, the attribute stack
 *     matrix.c          matrices
 *     vertex.c, array.c Begin to End, vertex arrays, transformation
 *     light.c           lighting, texture coordinate generation
 *     clip.c            primitives: clipping, facing, polygon modes,
 *                       feedback and selection
 *     raster.c          from the state to the rasterizer's context; lines
 *                       and points; triangles are set up by Direct3D's
 *                       rasterizer (w32/d3dim/rast/tri.c)
 *     span.c            the pixels of a span: depth, texture, fog, tests,
 *                       blending, each a pass of its own over a few pixels
 *     pixel.c, image.c  pixel rectangles, bitmaps, client memory
 *     texture.c         texture objects
 *     list.c            display lists
 *     eval.c            evaluators
 *     buffer.c          colour, depth, stencil and accumulation buffers
 *     drv.c             what OPENGL32.DLL calls: formats, contexts
 *
 * Colours are 0..1 in the state and 0..255 in a vertex ready to draw.
 * Rows of all buffers go from the window's top to its bottom.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef W98GL_H
#define W98GL_H
#include "../d3dim/rast/rast.h"
#include <GL/gl.h>

#ifndef GL_BGR_EXT
#define GL_BGR_EXT 0x80E0
#define GL_BGRA_EXT 0x80E1
#endif

#define GLF(type, name) type WINAPI s_##name    /* the function of OPENGL32's table */

enum { MAXLIGHT = 8, MAXCLIP = 6, MVDEPTH = 32, PDEPTH = 10, TDEPTH = 10, ATTRDEPTH = 16, NAMEDEPTH = 128, LISTDEPTH = 64,
       TEXLEVELS = 11, MAXTEX = 1024, MAXVIEW = 16384 };

/* what glEnable turns on (attrib.c has the names) */
enum enable {
    E_ALPHA_TEST, E_AUTO_NORMAL, E_BLEND, E_COLOR_LOGIC_OP, E_COLOR_MATERIAL, E_CULL_FACE, E_DEPTH_TEST, E_DITHER, E_FOG,
    E_INDEX_LOGIC_OP, E_LIGHTING, E_LINE_SMOOTH, E_LINE_STIPPLE, E_NORMALIZE, E_POINT_SMOOTH, E_POLYGON_OFFSET_FILL,
    E_POLYGON_OFFSET_LINE, E_POLYGON_OFFSET_POINT, E_POLYGON_SMOOTH, E_POLYGON_STIPPLE, E_SCISSOR_TEST, E_STENCIL_TEST,
    E_TEXTURE_1D, E_TEXTURE_2D, E_GEN_S, E_GEN_T, E_GEN_R, E_GEN_Q,
    E_LIGHT0, E_CLIP0 = E_LIGHT0 + MAXLIGHT, E_MAP1 = E_CLIP0 + MAXCLIP, E_MAP2 = E_MAP1 + 9, E_COUNT = E_MAP2 + 9
};

struct gl_material {
    float ambient[4], diffuse[4], specular[4], emission[4], shine, index[3];
};
struct gl_light {
    float ambient[4], diffuse[4], specular[4], pos[4], spot[3], spot_exp, cutoff, att[3];
    float cos_cut;                              /* from cutoff; -1: no spot */
};
struct texgen {
    GLenum mode;
    float obj[4], eye[4];
};

/* everything glPushAttrib can save, in its groups */
struct state {
    BYTE en[E_COUNT];
    struct {
        float color[4], index, normal[3], tex[4];
        float rpos[4], rcolor[4], rindex, rtex[4], rdist;       /* the raster position, in window coordinates */
        BYTE edge, rvalid;
    } cur;
    struct { float size; } point;
    struct { float width; int factor; WORD pattern; } line;
    struct { GLenum mode[2], cull, front; float factor, units; } poly;
    DWORD stipple[32];                          /* row 0 at the bottom, the left pixel in bit 31 */
    struct {
        float scale[4], bias[4], dscale, dbias, zoomx, zoomy;
        int map_color, map_stencil, shift, offset;
        GLenum read;
    } pixel;
    struct {
        struct gl_light l[MAXLIGHT];
        struct gl_material m[2];
        float ambient[4];
        BYTE local, two;
        GLenum shade, cm_face, cm_mode;
    } light;
    struct { GLenum mode; float density, start, end, index, color[4]; } fog;
    struct { GLenum func; float clear; BYTE write; } depth;
    float acc_clear[4];
    struct { GLenum func, fail, zfail, zpass; int ref; DWORD mask, write; int clear; } stencil;
    struct { int x, y, w, h; float n, f; } view;
    struct { GLenum mode; float clip[MAXCLIP][4]; } trans;
    struct {
        GLenum afunc, sblend, dblend, logic, draw;
        float aref, clear[4], clear_index;
        BYTE mask[4];
        DWORD imask;
    } cbuf;
    GLenum hint[5];
    struct { int n1, n2u, n2v; float u1, u2, u21, u22, v21, v22; } grid;
    DWORD list_base;
    struct {
        struct texgen gen[4];
        GLenum env;
        float env_color[4];
        struct gl_texture *bound[2];               /* 1D, 2D */
    } tex;
    struct { int x, y, w, h; } scissor;
};

/* glPixelStore */
struct store { int swap, lsb, row, skip_rows, skip_pixels, align; };

/* ---- textures */

struct texlevel {
    int w, h;                                   /* without the border; 0: not defined */
    int internal, border;
    GLenum base;                                /* GL_ALPHA to GL_RGBA */
    DWORD *argb;                                /* rows from t = 0; alpha textures are white, others opaque */
    BYTE *idx;                                  /* a paletted texture's indices */
};
struct texparam { GLenum min, mag, wraps, wrapt; float border[4], priority; };
struct gl_texture {
    DWORD name;
    int refs, dim;                              /* 0: never bound; 1, 2 */
    struct texparam p;
    struct texlevel lev[TEXLEVELS];
    DWORD *pal;                                 /* GL_EXT_paletted_texture */
    int npal, palfmt;
    int dirty;                                  /* sw is out of date */
    int complete;                               /* with its filters */
    struct swtex sw;                            /* for the rasterizer */
    WORD *px16[TEXLEVELS];
};

/* names to pointers */
struct map { struct { DWORD key; void *p; } *e; unsigned size, used; DWORD most; };
void *map_get(const struct map *m, DWORD key);
int map_set(struct map *m, DWORD key, void *p);         /* 0: no memory; p NULL takes it out */
DWORD map_free_range(const struct map *m, int n);       /* the first of n unused names */

/* what contexts share after wglShareLists */
struct shared { int refs; struct map lists, tex; };

/* ---- a window's or a bitmap's buffers */

struct surface {                                /* a colour buffer: a DIB section; of 8 bits: plain memory */
    HBITMAP bm;
    HDC dc;
    HGDIOBJ old;
    BYTE *bits;
    int pitch;
};
struct drawable {
    struct drawable *next;
    HWND win;                                   /* or */
    HDC mem;
    HBITMAP membm;
    int refs, format, dbl, ci;
    int depth32;                                /* the format's depth: 32 bits, not 16 */
    int bpp;                                    /* the program's idea: 4, 8, 16, 24, 32 */
    int w, h;
    int px;                                     /* bytes a pixel in the buffers: 1 (index), 2, 4 */
    int is565;
    struct surface back, front;                 /* front: single buffered, or drawn to */
    struct surface out8;                        /* what an RGB window on an 8-bit screen gets */
    RECT dirty;                                 /* of front, not yet on the screen */
    DWORD shown;                                /* when it last went there */
    BYTE *z;                                    /* 16 bits, or 24 and 8 of stencil */
    int zbytes, zpitch;
    short *acc;                                 /* 4 a pixel, 32767 is 1 */
};

/* ---- vertices */

struct vtx {
    float obj[4], eye[4], clip[4], normal[3];
    float back[4];                              /* the back's colour with two-sided lighting; the front's is r.col */
    float tex[4];
    DWORD out;                                  /* outside of these planes: bits 0 to 5 the volume, 6 on the program's */
    DWORD wide;                                 /* the same, but sides far outside */
    BYTE edge;
    struct rv r;                                /* colours always (an index is in col[0]); the place if wide is 0 */
};

struct matrix { float m[16]; int ident; };

struct map1 { int order, k; float u1, u2; float *p; };
struct map2 { int uorder, vorder, k; float u1, u2, v1, v2; float *p; };

struct array { const BYTE *p; int size, stride, on; GLenum type; };
enum { A_VERTEX, A_NORMAL, A_COLOR, A_INDEX, A_TEX, A_EDGE, ARRAYS };
struct client { struct store pack, unpack; struct array a[ARRAYS]; };

/* what span.c does, from the state (raster.c) */
enum { ENV_NONE, ENV_SELECT, ENV_MODULATE, ENV_DECAL, ENV_BLEND };
struct pipe {
    int depth;                                  /* test */
    int zwrite, zfunc, stencil, stipple;        /* stipple: set for polygons only */
    int color;                                  /* any bit of a colour is written */
    int env, clamp, atest, afunc, aref, blend, logic;
    int plain;                                  /* pixels are stored as they are: no logic, all bits */
    DWORD envmask, border;                      /* ENV_SELECT: what comes from the texture */
    DWORD envcolor, fog;                        /* ARGB */
    DWORD pixmask;                              /* a pixel's bits that are written */
    int x, y;                                   /* of the span being drawn */
    BYTE *row;
    WORD dith[4][4][4];                         /* by y & 3, x & 3: added to b g r before the cut */
    WORD rows[2][4][8] __attribute__((aligned(8)));     /* the same by five or six bits, y, x; twice, to begin at any x & 3 */
    WORD mul[4], cut[4];                        /* to the pixel's bits: b g r */
    int sh[3];                                  /* then down by these from 64 bits */
    DWORD one_color;                            /* 16 bits: a colour, 0: none, and its dithered pixels */
    WORD one[4][8] __attribute__((aligned(8)));     /* by y & 3, x & 3, each row twice */
};

struct saved { DWORD mask; struct state s; struct texparam tp[2]; };
struct saved_client { DWORD mask; struct client c; };

struct pxmap { int n; float v[256]; };

struct list;
struct table;

struct gl {
    struct swctx sw;                            /* first: a span leads back here */
    struct state s;
    struct client cl;
    GLenum error;
    int inside;                                 /* between Begin and End: the primitive + 1 */
    struct drawable *d;
    HDC dc;
    void (CALLBACK *set)(const struct table *);
    int format, placed;                         /* placed: has been current, so it has a viewport */
    struct shared *sh;

    struct matrix mv[MVDEPTH], proj[PDEPTH], texm[TDEPTH];
    int mvtop, ptop, ttop;

    /* derived from the state (raster.c, vertex.c) */
    int dirty;                                  /* D_* */
    struct matrix mvp;
    float nrm[9];                               /* eye normals */
    int need_eye, need_z, need_normal, need_tex, texgen, lit, user;  /* what a vertex needs; user: clip planes on */
    float spos[MAXLIGHT][4];                    /* unit directions of far lights, else positions */
    float shalf[MAXLIGHT][3];
    float base[2][3], lamb[2][MAXLIGHT][3], ldif[2][MAXLIGHT][3], lspec[2][MAXLIGHT][3];   /* times the materials', 0..255 */
    int nlights, lights[MAXLIGHT];
    float vs[3], vo[3];                         /* the viewport's scale and offset, rows downward */
    struct gl_texture *tx;                         /* textures on and complete */
    int visible;                                /* anything can be drawn */
    struct pipe p;
    float ccol[4];                              /* the current colour, 0..255 */

    /* the primitive */
    struct vtx vb[4];
    int vn;
    struct vtx *poly; int polymax;              /* GL_POLYGON's */
    int stip_count;                             /* line stipple: pixels so far */
    GLenum rmode;
    /* feedback and selection */
    float *fb; int fbsize, fbn; GLenum fbtype;
    GLuint *sel; int selsize, seln, hits, hit; float hitmin, hitmax;
    DWORD names[NAMEDEPTH]; int nnames;

    struct saved *attr[ATTRDEPTH]; int nattr;
    struct saved_client *cattr[ATTRDEPTH]; int ncattr;
    struct pxmap maps[10];
    struct map1 m1[9]; struct map2 m2[9];
    struct gl_texture *def[2], *proxy;
    struct texlevel prox[2][TEXLEVELS];

    struct list *making; DWORD making_name; int running, calls;     /* running: GL_COMPILE_AND_EXECUTE; calls: lists in lists */
};

enum { D_MATRIX = 1, D_LIGHT = 2, D_RASTER = 4, D_ALL = 7 };

/* the thread's context: never NULL in a table's function */
extern DWORD cur_slot;
static inline struct gl *cur(void)
{
    struct gl *c;
    __asm__("movl %%fs:(%1), %0" : "=r"(c) : "r"(cur_slot));
    return c;
}
static inline void gl_err(struct gl *c, GLenum e) { if (!c->error) c->error = e; }
#define FAIL(c, e) do { gl_err(c, e); return; } while (0)
/* for a function that is not allowed between Begin and End */
#define OUTSIDE(c) do { if ((c)->inside) FAIL(c, GL_INVALID_OPERATION); } while (0)
#define OUTSIDE0(c) do { if ((c)->inside) { gl_err(c, GL_INVALID_OPERATION); return 0; } } while (0)
static inline int on(const struct gl *c, enum enable e) { return c->s.en[e]; }

/* drv.c */
struct format { int single, ci, depth32, bitmap, bpp; };
int format_get(int i, struct format *f);                /* 0: no such format */
typedef void (WINAPI *proc_t)(void);
enum {
#define GL(name, bytes) F_##name,
#include "../opengl32/glfuncs.h"
#undef GL
    F_COUNT
};
struct table { int n; proc_t f[F_COUNT]; };     /* what DrvSetContext returns */
extern const struct table exec_table, save_table;       /* the functions, and those that write a list */

/* attrib.c */
void state_init(struct gl *c, int dbl);
void state_copy(struct gl *c, const struct state *s, DWORD mask);        /* the groups in a glPushAttrib mask */
int enable_of(GLenum cap);                      /* an E_*, -1: none */
void tex_bind(struct gl_texture **slot, struct gl_texture *t);

/* matrix.c */
extern const float identity[16];
void mat_mul4(float *d, const float *a, const float *b);        /* d = a * b */
void mat_vec(float *d, const float *m, const float *v);
int mat_inv(float *d, const float *m);

/* vertex.c */
void vertex_derive(struct gl *c);
void vertex4(struct gl *c, float x, float y, float z, float w);
void vtx_make(struct gl *c, struct vtx *v, float x, float y, float z, float w);
void vtx_window(struct gl *c, struct vtx *v);
void color_material(struct gl *c);
void array_element(struct gl *c, int i);
void array_get(const struct array *a, int i, int norm, float *o);

/* light.c */
void light_derive(struct gl *c);
void light_vertex(struct gl *c, struct vtx *v);
void texgen_vertex(struct gl *c, struct vtx *v);
float fog_at(const struct gl *c, float dist);           /* 0..255 */

/* clip.c */
void prim_point(struct gl *c, struct vtx *a);
void prim_line(struct gl *c, struct vtx *a, struct vtx *b, const struct vtx *prov);
void prim_poly(struct gl *c, struct vtx **v, int n, const struct vtx *prov);
void feedback(struct gl *c, float f);
void feedback_vertex(struct gl *c, const struct vtx *v);
void select_hit(struct gl *c, float z);
void stip_reset(struct gl *c);

/* raster.c */
int raster_derive(struct gl *c);                        /* 0: nothing can be drawn */
static inline int ready(struct gl *c)
{
    if (c->dirty & D_RASTER)
        return raster_derive(c);
    return c->visible;
}
void draw_tri(struct gl *c, const struct rv *a, const struct rv *b, const struct rv *d, const struct rv *flat);
void draw_line(struct gl *c, const struct rv *a, const struct rv *b);
void draw_point(struct gl *c, const struct rv *a);
void draw_run(struct gl *c, int x, int y, int n, const struct rv *a);  /* n equal pixels at x, y (from the top) */
void draw_colors(struct gl *c, int x, int y, int n, const struct rv *a, const DWORD *colors);  /* the same with colours; inside the clip rectangle */
void touched(struct gl *c, int l, int t, int r, int b);        /* front pixels changed */

/* span.c */
void span_run(struct gl *c, struct span *s, const DWORD *colors);      /* colors: ARGB, or NULL: s has them */
void span_place(struct gl *c, struct span *s, int x, int y);
void copy_argb(struct gl *c, int x, int y, int n, const DWORD *colors);        /* colours and nothing else but masks and dither */
void fill_one(struct gl *c, WORD *q, DWORD argb, int x, int y, int n);        /* pixels of one colour, 16 bits */
DWORD pack_pixel(const struct gl *c, DWORD argb, int x, int y);
void unpack_row(const struct drawable *d, const BYTE *p, int n, DWORD *argb);
DWORD logic_op(GLenum op, DWORD s, DWORD d);
int gl_compare(GLenum f, DWORD a, DWORD b);
DWORD stencil_apply(GLenum op, DWORD v, DWORD ref);

/* buffer.c */
struct drawable *drawable_get(HDC dc, int format);
void drawable_put(struct drawable *d);
void drawable_size(struct gl *c);                       /* follow the window's size */
struct surface *draw_surface(struct gl *c);             /* NULL: GL_NONE */
struct surface *read_surface(struct gl *c);
int need_depth(struct gl *c);
int need_stencil(struct gl *c);
void flush_front(struct gl *c, int now);
void swap_buffers(struct drawable *d, HDC dc);
struct drawable *drawable_find(HDC dc);
int six_green(HDC dc);

/* image.c */
int image_check(struct gl *c, GLenum format, GLenum type);      /* components, 0 and the error */
int image_bytes(int w, int h, GLenum format, GLenum type, const struct store *s);
const BYTE *image_row(const struct store *s, const void *p, int w, GLenum format, GLenum type, int y);
/* rows of client memory to and from floats r g b a (or an index, depth) */
void row_get(const struct store *s, const BYTE *p, int skip, int n, GLenum format, GLenum type, float *o);
void row_put(const struct store *s, BYTE *p, int skip, int n, GLenum format, GLenum type, const float *in);
void transfer_rgba(const struct gl *c, float *v, int n);
void transfer_index(const struct gl *c, float *v, int n, int stencil);
void index_rgba(const struct gl *c, const float *in, float *o, int n);
int transfer_plain(const struct gl *c);                 /* transfer changes no colour */
/* RGBA bytes to ARGB directly where that is possible; 0: not */
int row_argb(const struct store *s, const BYTE *p, int skip, int n, GLenum format, GLenum type, DWORD *o);
enum { CHUNK = 64 };                                    /* pixels that a pass over a row takes at once */
extern const struct store tight;                        /* rows without gaps */
int elements(GLenum format);
int type_size(GLenum type);

/* texture.c */
struct gl_texture *tex_use(struct gl *c);                  /* the texture that is on, ready for the rasterizer */
void tex_free(struct gl_texture *t);
struct gl_texture *tex_new(DWORD name);
void *tex_ext(const char *name);

/* list.c */
void list_free(struct list *l);
void list_call(struct gl *c, DWORD name);
int param_count(GLenum p);                              /* values of a parameter given as a vector */

/* pixel.c */
void read_argb(struct gl *c, int x, int y, int n, DWORD *o);    /* of the read buffer, from the window's lowest left; outside: 0 */
void raster_pos(struct gl *c, float x, float y, float z, float w);

/* eval.c */
void eval_free(struct gl *c);
extern const BYTE map_size[9];                          /* numbers a point, from GL_MAP1_COLOR_4 on */

/* functions of the table that others here call */
GLF(void, Enable)(GLenum cap);
GLF(void, Disable)(GLenum cap);
GLF(void, Begin)(GLenum mode);
GLF(void, End)(void);
GLF(void, Color4ub)(GLubyte r, GLubyte g, GLubyte b, GLubyte a);
GLF(void, Color4fv)(const GLfloat *v);
GLF(void, Normal3fv)(const GLfloat *v);

static inline float clamp01(float f) { return f < 0 ? 0 : f > 1 ? 1 : f; }
static inline int clamp_byte(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }
static inline void copy4(float *d, const float *s) { d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; d[3] = s[3]; }
static inline void set4(float *d, float a, float b, float c, float e) { d[0] = a; d[1] = b; d[2] = c; d[3] = e; }
#define EDGE (1 / 1024.0f)                      /* window x is this much too large, for polygons' edges (vertex_derive) */
#define COUNT(a) ((int)(sizeof(a) / sizeof *(a)))
#endif
