/* Software rasterizer: the driver.
 *
 * The three software devices (RGB, MMX and Ramp; one rasterizer, three
 * GUIDs and caps) answer the same DDK callbacks a hardware driver would:
 * ContextCreate/Destroy, DrawPrimitives2, ValidateTextureStageState,
 * CreateSurfaceEx and DestroySurface. A context keeps the render and
 * texture stage states the commands set; before the first drawing command
 * after a change (and once per DrawPrimitives2 call, since the program may
 * have changed a texture or flipped the target meanwhile) validate()
 * derives what the pixel loops need and picks the loop.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "rast.h"

/* ------------------------------------------------------------- surfaces */

static struct swsurf **surfs;
static DWORD nsurfs;
static struct swctx *contexts;
static int force_generic;                      /* W98RW_D3DSPAN=generic: no specialised loops */

struct swsurf *sw_surf(DWORD h)
{
    return h && h <= nsurfs ? surfs[h - 1] : NULL;
}

/* ------------------------------------------------- texture memory */

/* The converted copies of textures (32-bit ARGB) are a cache: they can be
 * dropped at any time and are made again on the next use. They are kept
 * under a budget, by default a quarter of the physical memory (at least
 * 1 MB), W98RW_D3DTEXMEM (KB) to set it. When a new copy does not fit,
 * copies not used by the drawing being validated go first: the lowest
 * priority (SetPriority; 0 for textures that are not managed), then the
 * one used longest ago. */
DWORD sw_tick;
unsigned sw_texbytes;

static unsigned tex_budget(void)
{
    char v[16];
    DWORD n = GetEnvironmentVariableA("W98RW_D3DTEXMEM", v, sizeof v);
    if (n && n < sizeof v) {
        unsigned kb = 0;
        for (DWORD i = 0; i < n && v[i] >= '0' && v[i] <= '9'; i++)
            kb = kb * 10 + (unsigned)(v[i] - '0');
        if (kb)
            return kb * 1024;
    }
    MEMORYSTATUS ms;
    ms.dwLength = sizeof ms;
    GlobalMemoryStatus(&ms);
    unsigned b = (unsigned)(ms.dwTotalPhys / 4);
    return b < 1024 * 1024 ? 1024 * 1024 : b;
}

/* the converted textures of a surface: its own, then a cube map's faces */
static struct swtex *tex_nth(struct swsurf *s, int n)
{
    return !n ? &s->tex : s->cube && n <= FACES ? &s->cube[n - 1] : NULL;
}

void sw_room(unsigned bytes, const struct swtex *keep)
{
    unsigned budget = tex_budget();
    while (sw_texbytes + bytes > budget) {
        struct swtex *best = NULL;
        DWORD bprio = 0, bage = 0;
        for (DWORD i = 0; i < nsurfs; i++) {
            struct swsurf *s = surfs[i];
            struct swtex *t;
            for (int f = 0; s && (t = tex_nth(s, f)) != NULL; f++) {
                if (!t->mem || t == keep || t->used == sw_tick)
                    continue;
                DWORD prio = 0, lod;
                if (s->lcl && !dd_managed(s->lcl, &prio, &lod))
                    prio = 0;
                DWORD age = sw_tick - t->used;
                if (!best || prio < bprio || (prio == bprio && age > bage)) {
                    best = t;
                    bprio = prio;
                    bage = age;
                }
            }
        }
        if (!best)
            return;                             /* all in use: go over the budget */
        TRACE("texture memory: %u + %u > %u, dropping a copy of %u bytes\n", sw_texbytes, bytes, budget,
              best->memsize * 4);
        tex_drop(best);
    }
}

static void all_dirty(void)
{
    for (struct swctx *c = contexts; c; c = c->next)
        c->dirty = 1;
}

/* IDirect3D7::EvictManagedTextures: drop the copies of managed textures */
void sw_evict_managed(void)
{
    for (DWORD i = 0; i < nsurfs; i++) {
        struct swsurf *s = surfs[i];
        DWORD prio, lod;
        struct swtex *t;
        if (s && s->lcl && (s->tex.mem || s->cube) && dd_managed(s->lcl, &prio, &lod))
            for (int f = 0; (t = tex_nth(s, f)) != NULL; f++)
                tex_drop(t);
    }
    all_dirty();
}

static DWORD PASCAL sw_CreateSurfaceEx(LPDDHAL_CREATESURFACEEXDATA d)
{
    LPDDRAWI_DDRAWSURFACE_LCL l = d->lpDDSLcl;
    DWORD h = l && l->lpSurfMore ? l->lpSurfMore->dwSurfaceHandle : 0;
    d->ddRVal = DD_OK;
    if (!h)
        return DDHAL_DRIVER_HANDLED;
    if (h > nsurfs) {
        DWORD n = nsurfs ? nsurfs : 64;
        while (n < h)
            n *= 2;
        struct swsurf **a = mem_grow(surfs, nsurfs * sizeof *a, n * sizeof *a);
        if (!a)
            goto nomem;
        surfs = a;
        nsurfs = n;
    }
    struct swsurf *s = surfs[h - 1];
    if (!s && !(s = surfs[h - 1] = mem_alloc(sizeof *s)))
        goto nomem;
    if (s->lcl != l) {
        tex_drop(&s->tex);
        cube_drop(s);
    }
    s->lcl = l;
    struct swtex *t;
    for (int f = 0; (t = tex_nth(s, f)) != NULL; f++)
        t->valid = 0;                           /* new pixels (a texture Load) */
    all_dirty();
    return DDHAL_DRIVER_HANDLED;
nomem:
    d->ddRVal = DDERR_OUTOFMEMORY;
    return DDHAL_DRIVER_HANDLED;
}

static DWORD PASCAL sw_DestroySurface(LPDDHAL_DESTROYSURFACEDATA d)
{
    LPDDRAWI_DDRAWSURFACE_LCL l = d->lpDDSurface;
    d->ddRVal = DD_OK;
    DWORD h = l && l->lpSurfMore ? l->lpSurfMore->dwSurfaceHandle : 0;
    struct swsurf *s = sw_surf(h);
    if (s && s->lcl == l) {
        tex_drop(&s->tex);
        cube_drop(s);
        mem_free(s);
        surfs[h - 1] = NULL;
    }
    for (struct swctx *c = contexts; c; c = c->next) {
        if (c->rt == l)
            c->rt = NULL;
        if (c->zb == l)
            c->zb = NULL;
    }
    all_dirty();
    return DDHAL_DRIVER_HANDLED;
}

/* ------------------------------------------------------------- contexts */

static DWORD PASCAL sw_ContextCreate(LPD3DHAL_CONTEXTCREATEDATA d)
{
    struct swctx *c = mem_alloc(sizeof *c);
    if (!c) {
        d->ddrval = DDERR_OUTOFMEMORY;
        return DDHAL_DRIVER_HANDLED;
    }
    c->rt = d->lpDDSLcl;
    c->zb = d->lpDDSZLcl;
    for (int s = 0; s < STAGES; s++) {
        DWORD *t = c->tss[s];
        t[D3DTSS_COLOROP] = s ? D3DTOP_DISABLE : D3DTOP_MODULATE;
        t[D3DTSS_ALPHAOP] = s ? D3DTOP_DISABLE : D3DTOP_SELECTARG1;
        t[D3DTSS_COLORARG1] = t[D3DTSS_ALPHAARG1] = D3DTA_TEXTURE;
        t[D3DTSS_COLORARG2] = t[D3DTSS_ALPHAARG2] = D3DTA_CURRENT;
        t[D3DTSS_ADDRESSU] = t[D3DTSS_ADDRESSV] = D3DTADDRESS_WRAP;
        t[D3DTSS_MAGFILTER] = D3DTFG_POINT;
        t[D3DTSS_MINFILTER] = D3DTFN_POINT;
        t[D3DTSS_TEXCOORDINDEX] = (DWORD)s;
    }
    c->rs[D3DRENDERSTATE_ZFUNC] = D3DCMP_LESSEQUAL;
    c->rs[D3DRENDERSTATE_CULLMODE] = D3DCULL_CCW;
    c->rs[D3DRENDERSTATE_FILLMODE] = D3DFILL_SOLID;
    c->rs[D3DRENDERSTATE_SHADEMODE] = D3DSHADE_GOURAUD;
    c->rs[D3DRENDERSTATE_SRCBLEND] = D3DBLEND_ONE;
    c->rs[D3DRENDERSTATE_DESTBLEND] = D3DBLEND_ZERO;
    c->rs[D3DRENDERSTATE_ALPHAFUNC] = D3DCMP_ALWAYS;
    c->rs[D3DRENDERSTATE_ZWRITEENABLE] = TRUE;
    c->rs[D3DRENDERSTATE_TEXTUREPERSPECTIVE] = TRUE;
    c->rs[D3DRENDERSTATE_LASTPIXEL] = TRUE;
    c->rs[D3DRENDERSTATE_STENCILFUNC] = D3DCMP_ALWAYS;
    c->rs[D3DRENDERSTATE_STENCILMASK] = c->rs[D3DRENDERSTATE_STENCILWRITEMASK] = 0xFFFFFFFF;
    c->rs[D3DRENDERSTATE_STENCILFAIL] = c->rs[D3DRENDERSTATE_STENCILZFAIL] = c->rs[D3DRENDERSTATE_STENCILPASS] =
        D3DSTENCILOP_KEEP;
    c->wfar = 1;
    c->dirty = 1;
    c->next = contexts;
    contexts = c;
    d->dwhContext = (ULONG_PTR)c;
    d->ddrval = DD_OK;
    return DDHAL_DRIVER_HANDLED;
}

static DWORD PASCAL sw_ContextDestroy(LPD3DHAL_CONTEXTDESTROYDATA d)
{
    struct swctx *c = (struct swctx *)d->dwhContext, **p = &contexts;
    while (*p && *p != c)
        p = &(*p)->next;
    if (*p) {
        *p = c->next;
        mem_free(c->pal);
        mem_free(c);
    }
    d->ddrval = DD_OK;
    return DDHAL_DRIVER_HANDLED;
}

static DWORD PASCAL sw_ValidateTextureStageState(LPD3DHAL_VALIDATETEXTURESTAGESTATEDATA d)
{
    /* everything the device reports runs in one pass */
    d->dwNumPasses = 1;
    d->ddrval = DD_OK;
    return DDHAL_DRIVER_HANDLED;
}

/* ----------------------------------------------------------- validation */

/* the nearest palette entry of a 15-bit colour, remembered */
WORD pal8_find(struct pal8 *p, DWORD k)
{
    /* 5 bits to 8 by repeating the top bits, so black and white stay exact */
    int r = (int)((k >> 10) & 31), g = (int)((k >> 5) & 31), b = (int)(k & 31);
    r = r << 3 | r >> 2;
    g = g << 3 | g >> 2;
    b = b << 3 | b >> 2;
    int best = 0, bd = 0x7FFFFFFF;
    for (int i = 0; i < 256; i++) {
        const PALETTEENTRY *e = &p->pe[i];
        int dr = r - e->peRed, dg = g - e->peGreen, db = b - e->peBlue;
        /* weighted a little towards green, as the eye is */
        int dist = dr * dr * 3 + dg * dg * 4 + db * db * 2;
        if (dist < bd) {
            bd = dist;
            best = i;
            if (!dist)
                break;
        }
    }
    p->inv[k] = (WORD)best;
    return (WORD)best;
}

/* an 8-bit target's palette tables, made again when the entries change */
static struct pal8 *pal8_of(struct swctx *c, LPDDRAWI_DDRAWSURFACE_LCL l)
{
    if (!c->pal) {
        c->pal = mem_alloc(sizeof *c->pal);
        if (!c->pal)
            return NULL;
        memset(c->pal->pe, 0xFF, sizeof c->pal->pe);
        c->pal->pe[0].peFlags = 1;              /* matches no palette: the first use fills the tables */
    }
    struct pal8 *p = c->pal;
    PALETTEENTRY now[256];
    const PALETTEENTRY *pe = dd_palette(l);
    for (int i = 0; i < 256; i++) {
        if (pe)
            now[i] = pe[i];
        else
            now[i].peRed = now[i].peGreen = now[i].peBlue = (BYTE)i;      /* no palette: grey */
        now[i].peFlags = 0;
    }
    if (memcmp(now, p->pe, sizeof now)) {
        memcpy(p->pe, now, sizeof now);
        for (int i = 0; i < 256; i++)
            p->argb[i] = 0xFF000000 | (DWORD)now[i].peRed << 16 | (DWORD)now[i].peGreen << 8 | now[i].peBlue;
        memset(p->inv, 0xFF, sizeof p->inv);
    }
    return p;
}

/* the render target's layout; 0 if it is not one we can draw to */
static int set_target(struct swctx *c, struct target *t)
{
    LPDDRAWI_DDRAWSURFACE_LCL l = c->rt;
    if (!l || dd_lost(l))
        return 0;
    LPDDRAWI_DDRAWSURFACE_GBL g = l->lpGbl;
    const DDPIXELFORMAT *f = &g->ddpfSurface;
    if (!g->fpVidMem)
        return 0;
    t->bits = (BYTE *)g->fpVidMem;
    t->pitch = g->lPitch;
    t->w = g->wWidth;
    t->h = g->wHeight;
    t->pal = NULL;
    t->is565 = t->is555 = t->is32 = t->is8 = 0;
    if ((f->dwFlags & DDPF_PALETTEINDEXED8) && f->dwRGBBitCount == 8) {
        /* palettized: the loops work in RGB and look the entry up */
        t->bpp = 1;
        t->is8 = 1;
        t->r_sh = 16; t->g_sh = 8; t->b_sh = 0;
        t->r_bits = t->g_bits = t->b_bits = 8;
        t->amask = 0;
        t->pal = pal8_of(c, l);
        return t->pal != NULL;
    }
    if (!(f->dwFlags & DDPF_RGB) || (f->dwFlags & DDPF_PALETTEINDEXED8))
        return 0;
    t->bpp = (int)f->dwRGBBitCount / 8;
    if (t->bpp < 2 || t->bpp > 4)
        return 0;
    DWORD rm = f->dwRBitMask, gm = f->dwGBitMask, bm = f->dwBBitMask;
    t->r_sh = mask_shift(rm); t->r_bits = mask_bits(rm);
    t->g_sh = mask_shift(gm); t->g_bits = mask_bits(gm);
    t->b_sh = mask_shift(bm); t->b_bits = mask_bits(bm);
    if (!t->r_bits || !t->g_bits || !t->b_bits || t->r_bits > 8 || t->g_bits > 8 || t->b_bits > 8)
        return 0;
    t->amask = (f->dwFlags & DDPF_ALPHAPIXELS) ? f->dwRGBAlphaBitMask : 0;
    t->is565 = t->bpp == 2 && rm == 0xF800 && gm == 0x7E0 && bm == 0x1F;
    t->is555 = t->bpp == 2 && rm == 0x7C00 && gm == 0x3E0 && bm == 0x1F;
    t->is32 = t->bpp == 4 && rm == 0xFF0000 && gm == 0xFF00 && bm == 0xFF;
    return 1;
}

/* a depth buffer's layout; 0 (and all 0) if it is not one we can use */
static int set_depth(struct depth *d, LPDDRAWI_DDRAWSURFACE_LCL z)
{
    memset(d, 0, sizeof *d);
    if (!z || dd_lost(z) || !z->lpGbl->fpVidMem)
        return 0;
    LPDDRAWI_DDRAWSURFACE_GBL g = z->lpGbl;
    const DDPIXELFORMAT *f = &g->ddpfSurface;
    int b = (int)f->dwZBufferBitDepth / 8;
    if (b != 2 && b != 4)
        return 0;
    DWORD m = f->dwZBitMask ? f->dwZBitMask : b == 2 ? 0xFFFF : 0xFFFFFFFF;
    d->bits = (BYTE *)g->fpVidMem;
    d->pitch = g->lPitch;
    d->w = g->wWidth;
    d->h = g->wHeight;
    d->bytes = b;
    d->mask = m;
    d->nbits = mask_bits(m);
    d->lo = mask_shift(m);
    d->smask = (f->dwFlags & DDPF_STENCILBUFFER) ? f->dwStencilBitMask & ~m : 0;
    d->slo = mask_shift(d->smask);
    return 1;
}

/* the converted texture of a handle, NULL if there is none to use; of a
 * cube map all faces, the first one here */
static struct swtex *tex_of(const struct swctx *c, DWORD handle, struct swtex **cube)
{
    struct swsurf *s = sw_surf(handle);
    *cube = NULL;
    if (!s || !s->lcl || dd_lost(s->lcl))
        return NULL;
    int key = c->rs[D3DRENDERSTATE_COLORKEYENABLE] != 0;
    if (s->lcl->lpSurfMore->ddsCapsEx.dwCaps2 & DDSCAPS2_CUBEMAP)
        return *cube = cube_get(s, key);
    return tex_get(s, key);
}

static int validate(struct swctx *c)
{
    if (!c->dirty)
        return c->ok;
    c->dirty = 0;
    c->ok = 0;
    if (!set_target(c, &c->t))
        return 0;
    const DWORD *rs = c->rs;

    /* depth and stencil */
    int zon = rs[D3DRENDERSTATE_ZENABLE] != 0, son = rs[D3DRENDERSTATE_STENCILENABLE] != 0;
    set_depth(&c->z, zon || son ? c->zb : NULL);
    c->stencil = son && c->z.smask;
    if (!zon && !c->stencil)
        memset(&c->z, 0, sizeof c->z);
    c->ztest = zon;
    c->zwrite = zon && rs[D3DRENDERSTATE_ZWRITEENABLE] != 0;
    c->wbuf = rs[D3DRENDERSTATE_ZENABLE] == D3DZB_USEW && c->z.bytes;
    c->wscale = c->wfar > c->wnear ? 1.0f / (c->wfar - c->wnear) : 1.0f;

    /* where pixels may go: the viewport, the target, the depth buffer */
    RECT tr = { 0, 0, c->t.w, c->t.h };
    if (c->z.bytes) {
        tr.right = imin(tr.right, c->z.w);
        tr.bottom = imin(tr.bottom, c->z.h);
    }
    int no_vp = c->vp.right <= c->vp.left || c->vp.bottom <= c->vp.top;
    if (!rc_and(&c->clip, no_vp ? &tr : &c->vp, &tr))
        return 0;

    /* stages and textures */
    c->ck = rs[D3DRENDERSTATE_COLORKEYENABLE] != 0;
    c->nstages = 0;
    while (c->nstages < STAGES && c->tss[c->nstages][D3DTSS_COLOROP] != D3DTOP_DISABLE)
        c->nstages++;
    for (int st = 0; st < c->nstages; st++)
        c->uses_tex[st] = stage_uses_tex(c->tss[st]);
    sw_tick++;
    if (c->cubes)
        cube_unclamp(c);
    for (int st = 0; st < 2; st++) {
        const DWORD *t = c->tss[st];
        c->tex[st] = c->cube[st] = NULL;
        c->texset[st] = (int)(t[D3DTSS_TEXCOORDINDEX] & 0xFFFF);
        c->wrap[st] = c->texset[st] < 8 ? rs[D3DRENDERSTATE_WRAP0 + c->texset[st]] : 0;
        c->maglin[st] = t[D3DTSS_MAGFILTER] != D3DTFG_POINT;
        c->minlin[st] = t[D3DTSS_MINFILTER] != D3DTFN_POINT;
        c->mip[st] = t[D3DTSS_MIPFILTER] == D3DTFP_POINT ? 1 : t[D3DTSS_MIPFILTER] == D3DTFP_LINEAR ? 2 : 0;
        c->base[st] = (int)(t[D3DTSS_MAXMIPLEVEL] < MAXLEV ? t[D3DTSS_MAXMIPLEVEL] : MAXLEV - 1);
        union { DWORD u; float f; } bias = { t[D3DTSS_MIPMAPLODBIAS] };
        c->lodbias[st] = clampf(bias.f, -16, 16);
        if (st < c->nstages)
            c->tex[st] = tex_of(c, t[D3DTSS_TEXTUREMAP], &c->cube[st]);
        if (c->cube[st])
            c->cubes |= 1 << st;
        if (c->tex[st])                         /* MAXMIPLEVEL counts from the full-size level */
            c->base[st] = imax(c->base[st] - c->tex[st]->skip, 0);
    }
    if (c->cubes)
        cube_clamp(c);
    c->persp = rs[D3DRENDERSTATE_TEXTUREPERSPECTIVE] != 0;
    c->gouraud = rs[D3DRENDERSTATE_SHADEMODE] != D3DSHADE_FLAT;
    c->spec = rs[D3DRENDERSTATE_SPECULARENABLE] != 0;
    c->fog = rs[D3DRENDERSTATE_FOGENABLE] != 0;
    c->tablefog = c->fog && rs[D3DRENDERSTATE_FOGTABLEMODE] != D3DFOG_NONE;
    c->fogcolor = rs[D3DRENDERSTATE_FOGCOLOR];
    c->atest = rs[D3DRENDERSTATE_ALPHATESTENABLE] != 0;
    c->aref = rs[D3DRENDERSTATE_ALPHAREF] & 255;
    c->afunc = rs[D3DRENDERSTATE_ALPHAFUNC];
    if (c->atest && c->afunc == D3DCMP_ALWAYS)
        c->atest = 0;
    c->srcblend = rs[D3DRENDERSTATE_SRCBLEND];
    c->dstblend = rs[D3DRENDERSTATE_DESTBLEND];
    c->blend = rs[D3DRENDERSTATE_ALPHABLENDENABLE] != 0 &&
               !(c->srcblend == D3DBLEND_ONE && c->dstblend == D3DBLEND_ZERO);
    c->cull = rs[D3DRENDERSTATE_CULLMODE];
    c->fill = rs[D3DRENDERSTATE_FILLMODE];
    c->span = span_pick(c, &c->fast);
    if (force_generic) {
        c->span = span_generic;
        c->span_white = NULL;
        c->gtri = NULL;
        c->mixes = NULL;
        c->fast = 0;
    }
    c->ok = 1;
    return 1;
}

/* --------------------------------------------------------------- clears */

static void fill_rect(BYTE *bits, LONG pitch, int bpp, const RECT *r, DWORD v, DWORD keep)
{
    for (LONG y = r->top; y < r->bottom; y++) {
        BYTE *p = bits + y * pitch + r->left * bpp;
        int n = r->right - r->left;
        switch (bpp) {
        case 1:
            memset(p, (int)v, (size_t)n);
            break;
        case 2: {
            WORD *q = (WORD *)p, w = (WORD)v;
            if (keep) {
                while (n--) { *q = (WORD)((*q & keep) | w); q++; }
                break;
            }
            if ((DWORD)n >= 2 && !((ULONG_PTR)q & 2)) {
                DWORD dd = (DWORD)w * 0x10001u, *q4 = (DWORD *)q;
                int k = n / 2;
                for (int i = 0; i < k; i++)
                    q4[i] = dd;
                q += k * 2;
                n -= k * 2;
            }
            while (n--)
                *q++ = w;
            break;
        }
        case 3:
            while (n--) {
                p[0] = (BYTE)v; p[1] = (BYTE)(v >> 8); p[2] = (BYTE)(v >> 16);
                p += 3;
            }
            break;
        default: {
            DWORD *q = (DWORD *)p;
            if (keep)
                while (n--) { *q = (*q & keep) | v; q++; }
            else
                while (n--) *q++ = v;
            break;
        }
        }
    }
}

static void clear(struct swctx *c, const D3DHAL_DP2CLEAR *cl, int n)
{
    struct target t;
    struct depth z;
    RECT r;
    if ((cl->dwFlags & D3DCLEAR_TARGET) && set_target(c, &t)) {
        DWORD f = cl->dwFillColor, v = pack_color(&t, (f >> 16) & 255, (f >> 8) & 255, f & 255);
        for (int i = 0; i < n; i++)
            if (rc_and(&r, &cl->Rects[i], &(RECT){ 0, 0, t.w, t.h }))
                fill_rect(t.bits, t.pitch, t.bpp, &r, v, 0);
    }
    if ((cl->dwFlags & (D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL)) && set_depth(&z, c->zb)) {
        DWORD v = 0, clr = 0;                   /* the new bits and which ones they are */
        if (cl->dwFlags & D3DCLEAR_ZBUFFER) {
            v = depth_word(&z, (DWORD)f2i(clampf(cl->dvFillDepth, 0, 1) * 1073741760.0f));  /* just under 2^30 (as a float) */
            clr = z.mask;
        }
        if (cl->dwFlags & D3DCLEAR_STENCIL) {
            v |= (cl->dwFillStencil << z.slo) & z.smask;
            clr |= z.smask;
        }
        DWORD keep = ~clr & (z.bytes == 2 ? 0xFFFF : 0xFFFFFFFF);
        for (int i = 0; i < n; i++)
            if (rc_and(&r, &cl->Rects[i], &(RECT){ 0, 0, z.w, z.h }))
                fill_rect(z.bits, z.pitch, z.bytes, &r, v, keep);
    }
}

/* ------------------------------------------------------------- vertices */

struct vfmt {
    const BYTE *base;
    DWORD size, n;
    int dif, spc, ntex;                 /* offsets, -1: not there; texture coordinate sets */
    int tex[8], dim[8];                 /* their offsets and sizes in floats */
};

static int vfmt_of(struct vfmt *f, DWORD fvf, DWORD size)
{
    if ((fvf & D3DFVF_POSITION_MASK) != D3DFVF_XYZRHW)
        return 0;
    int o = 16;
    if (fvf & D3DFVF_RESERVED1)
        o += 4;
    f->dif = (fvf & D3DFVF_DIFFUSE) ? (o += 4) - 4 : -1;
    f->spc = (fvf & D3DFVF_SPECULAR) ? (o += 4) - 4 : -1;
    f->ntex = (int)fvf_tex_count(fvf);
    if (f->ntex > 8)
        return 0;
    for (int i = 0; i < f->ntex; i++) {
        f->tex[i] = o;
        f->dim[i] = (int)fvf_tex_dim(fvf, i);
        o += f->dim[i] * 4;
    }
    f->size = size ? size : (DWORD)o;
    return f->size >= (DWORD)o;
}

static inline void vert(const struct swctx *c, const struct vfmt *f, DWORD i, struct rv *o)
{
    const BYTE *p = f->base + i * f->size;
    const float *xyz = (const float *)p;
    o->x = xyz[0];
    o->y = xyz[1];
    o->z = xyz[2];
    o->w = xyz[3];
    DWORD dc = f->dif >= 0 ? *(const DWORD *)(p + f->dif) : 0xFFFFFFFF;
    DWORD sc = f->spc >= 0 ? *(const DWORD *)(p + f->spc) : 0xFF000000;
    o->col[0] = (float)(int)((dc >> 16) & 255);
    o->col[1] = (float)(int)((dc >> 8) & 255);
    o->col[2] = (float)(int)(dc & 255);
    o->col[3] = (float)(int)(dc >> 24);
    o->spc[0] = (float)(int)((sc >> 16) & 255);
    o->spc[1] = (float)(int)((sc >> 8) & 255);
    o->spc[2] = (float)(int)(sc & 255);
    o->spc[3] = (float)(int)(sc >> 24);
    for (int st = 0; st < 2; st++) {
        int set = c->texset[st];
        if (c->tex[st] && set < f->ntex) {
            const float *t = (const float *)(p + f->tex[set]);
            o->u[st] = t[0];
            o->v[st] = f->dim[set] > 1 ? t[1] : 0;
        } else {
            o->u[st] = o->v[st] = 0;
        }
    }
}

/* the third coordinate of vertex i, for the stages with cube maps */
static __attribute__((noinline)) void vert_cubes(const struct swctx *c, const struct vfmt *f, DWORD i, struct rv *o)
{
    const BYTE *p = f->base + i * f->size;
    for (int st = 0; st < 2; st++) {
        int set = c->texset[st];
        o->s[st] = set < f->ntex && f->dim[set] > 2 ? ((const float *)(p + f->tex[set]))[2] : 0;
    }
}

/* ------------------------------------------------------------- drawing */

/* the flat-shading vertex first */
static void tri3(struct swctx *c, const struct vfmt *f, DWORD i0, DWORD i1, DWORD i2)
{
    if (i0 >= f->n || i1 >= f->n || i2 >= f->n)
        return;
    struct rv a, b, d;
    vert(c, f, i0, &a);
    vert(c, f, i1, &b);
    vert(c, f, i2, &d);
    if (c->cubes) {
        vert_cubes(c, f, i0, &a);
        vert_cubes(c, f, i1, &b);
        vert_cubes(c, f, i2, &d);
    }
    tri_draw(c, &a, &b, &d, &a);
}

static void line2(struct swctx *c, const struct vfmt *f, DWORD i0, DWORD i1, int last)
{
    if (i0 >= f->n || i1 >= f->n)
        return;
    struct rv a, b;
    vert(c, f, i0, &a);
    vert(c, f, i1, &b);
    if (c->cubes) {
        vert_cubes(c, f, i0, &a);
        vert_cubes(c, f, i1, &b);
    }
    if (!c->gouraud) {
        memcpy(b.col, a.col, sizeof b.col);
        memcpy(b.spc, a.spc, 3 * sizeof(float));
    }
    line_draw(c, &a, &b, last);
}

static void points(struct swctx *c, const struct vfmt *f, DWORD start, DWORD n)
{
    for (DWORD i = start; i < start + n && i < f->n; i++) {
        struct rv a;
        vert(c, f, i, &a);
        if (c->cubes)
            vert_cubes(c, f, i, &a);
        point_draw(c, &a);
    }
}

/* -------------------------------------------------------- DrawPrimitives2 */

/* The commands we know: the bytes that follow one (a fixed part and a part
 * per item, wPrimitiveCount of them) and, for a primitive, its type and
 * whether the data begins with a start vertex (BASE) and has indices (IDX). */
enum { BASE = 1, IDX = 2 };
static const struct dp2op {
    BYTE fixed, item, prim, how;
} dp2ops[] = {
    [D3DDP2OP_RENDERSTATE] = { 0, sizeof(D3DHAL_DP2RENDERSTATE), 0, 0 },
    [D3DDP2OP_TEXTURESTAGESTATE] = { 0, sizeof(D3DHAL_DP2TEXTURESTAGESTATE), 0, 0 },
    [D3DDP2OP_VIEWPORTINFO] = { 0, sizeof(D3DHAL_DP2VIEWPORTINFO), 0, 0 },
    [D3DDP2OP_WINFO] = { 0, sizeof(D3DHAL_DP2WINFO), 0, 0 },
    [D3DDP2OP_ZRANGE] = { 0, sizeof(D3DHAL_DP2ZRANGE), 0, 0 },
    [D3DDP2OP_SETRENDERTARGET] = { 0, sizeof(D3DHAL_DP2SETRENDERTARGET), 0, 0 },
    [D3DDP2OP_CLEAR] = { offsetof(D3DHAL_DP2CLEAR, Rects), sizeof(RECT), 0, 0 },
    [D3DDP2OP_TEXBLT] = { 0, sizeof(D3DHAL_DP2TEXBLT), 0, 0 },
    [D3DDP2OP_SETPRIORITY] = { 0, sizeof(D3DHAL_DP2SETPRIORITY), 0, 0 },
    [D3DDP2OP_SETTEXLOD] = { 0, sizeof(D3DHAL_DP2SETTEXLOD), 0, 0 },
    [D3DDP2OP_POINTS] = { 0, sizeof(D3DHAL_DP2POINTS), D3DPT_POINTLIST, 0 },
    [D3DDP2OP_LINELIST] = { 2, 0, D3DPT_LINELIST, BASE },
    [D3DDP2OP_LINESTRIP] = { 2, 0, D3DPT_LINESTRIP, BASE },
    [D3DDP2OP_INDEXEDLINELIST] = { 0, 4, D3DPT_LINELIST, IDX },
    [D3DDP2OP_INDEXEDLINELIST2] = { 2, 4, D3DPT_LINELIST, BASE | IDX },
    [D3DDP2OP_INDEXEDLINESTRIP] = { 2 + 2, 2, D3DPT_LINESTRIP, BASE | IDX },
    [D3DDP2OP_TRIANGLELIST] = { 2, 0, D3DPT_TRIANGLELIST, BASE },
    [D3DDP2OP_TRIANGLESTRIP] = { 2, 0, D3DPT_TRIANGLESTRIP, BASE },
    [D3DDP2OP_TRIANGLEFAN] = { 2, 0, D3DPT_TRIANGLEFAN, BASE },
    [D3DDP2OP_INDEXEDTRIANGLELIST] = { 0, sizeof(D3DHAL_DP2INDEXEDTRIANGLELIST), D3DPT_TRIANGLELIST, IDX },
    [D3DDP2OP_INDEXEDTRIANGLELIST2] = { 2, 6, D3DPT_TRIANGLELIST, BASE | IDX },
    [D3DDP2OP_INDEXEDTRIANGLESTRIP] = { 2 + 4, 2, D3DPT_TRIANGLESTRIP, BASE | IDX },
    [D3DDP2OP_INDEXEDTRIANGLEFAN] = { 2 + 4, 2, D3DPT_TRIANGLEFAN, BASE | IDX },
};

/* n primitives of a drawing command with the data at q */
static void primitives(struct swctx *c, const struct vfmt *f, const D3DHAL_DP2COMMAND *cmd, const BYTE *q)
{
    const struct dp2op *o = &dp2ops[cmd->bCommand];
    D3DPRIMITIVETYPE pt = (D3DPRIMITIVETYPE)o->prim;
    DWORD n = cmd->wPrimitiveCount, base = (o->how & BASE) ? *(const WORD *)q : 0, v[3];
    const WORD *ix = (o->how & IDX) ? (const WORD *)(q + ((o->how & BASE) ? 2 : 0)) : NULL;
    int last = c->rs[D3DRENDERSTATE_LASTPIXEL] != 0;
    if (cmd->bCommand == D3DDP2OP_INDEXEDTRIANGLELIST) {        /* the one with flags after the indices */
        const D3DHAL_DP2INDEXEDTRIANGLELIST *t = (const D3DHAL_DP2INDEXEDTRIANGLELIST *)q;
        for (; n; n--, t++)
            tri3(c, f, t->wV1, t->wV2, t->wV3);
        return;
    }
    switch (pt) {
    case D3DPT_POINTLIST:
        for (const D3DHAL_DP2POINTS *s = (const D3DHAL_DP2POINTS *)q; n; n--, s++)
            points(c, f, s->wVStart, s->wCount);
        break;
    case D3DPT_LINELIST: case D3DPT_LINESTRIP:
        for (DWORD i = 0; i < n; i++) {
            line_of(pt, ix, i, v);
            line2(c, f, base + v[0], base + v[1], last && (pt == D3DPT_LINELIST || i == n - 1));
        }
        break;
    default:
        for (DWORD i = 0; i < n; i++) {
            tri_of(pt, ix, i, v);
            tri3(c, f, base + v[0], base + v[1], base + v[2]);
        }
        break;
    }
}

/* a command that changes states, clears or loads textures: n items at q */
static void state_op(struct swctx *c, BYTE cmd, const void *q, DWORD n, LPDWORD rstates)
{
    c->dirty = 1;
    switch (cmd) {
    case D3DDP2OP_RENDERSTATE:
        for (const D3DHAL_DP2RENDERSTATE *s = q; n; n--, s++) {
            DWORD r = (DWORD)s->RenderState;
            if (r < RS_MAX) {
                c->rs[r] = s->dwState;
                if (rstates)
                    rstates[r] = s->dwState;
            }
        }
        break;
    case D3DDP2OP_TEXTURESTAGESTATE:
        if (c->cubes)
            cube_unclamp(c);
        for (const D3DHAL_DP2TEXTURESTAGESTATE *s = q; n; n--, s++)
            if (s->wStage < STAGES && s->TSState < TSS_MAX)
                c->tss[s->wStage][s->TSState] = s->dwValue;
        break;
    case D3DDP2OP_VIEWPORTINFO:
        for (const D3DHAL_DP2VIEWPORTINFO *v = q; n; n--, v++)
            c->vp = (RECT){ (LONG)v->dwX, (LONG)v->dwY, (LONG)(v->dwX + v->dwWidth), (LONG)(v->dwY + v->dwHeight) };
        break;
    case D3DDP2OP_WINFO:
        for (const D3DHAL_DP2WINFO *w = q; n; n--, w++) {
            c->wnear = w->dwWNear;
            c->wfar = w->dwWFar;
        }
        break;
    case D3DDP2OP_SETRENDERTARGET:
        for (const D3DHAL_DP2SETRENDERTARGET *t = q; n; n--, t++) {
            struct swsurf *rt = sw_surf(t->hRenderTarget), *zs = sw_surf(t->hZBuffer);
            c->rt = rt ? rt->lcl : NULL;
            c->zb = zs ? zs->lcl : NULL;
        }
        break;
    case D3DDP2OP_TEXBLT:
        /* only the preload form (no destination): convert the texture now */
        for (const D3DHAL_DP2TEXBLT *b = q; n; n--, b++) {
            struct swtex *cube;
            if (!b->dwDDDestSurface)
                tex_of(c, b->dwDDSrcSurface, &cube);
        }
        break;
    case D3DDP2OP_CLEAR:
        clear(c, q, (int)n);
        break;
    }
    /* the rest needs nothing: priorities and LODs are read from the
     * surface when needed, z arrives in 0..1 whatever the range */
}

static DWORD PASCAL sw_DrawPrimitives2(LPD3DHAL_DRAWPRIMITIVES2DATA d)
{
    struct swctx *c = (struct swctx *)d->dwhContext;
    DWORD vsize = d->dwVertexSize;             /* shares its place with ddrval */
    const BYTE *vb = (d->dwFlags & D3DHALDP2_USERMEMVERTICES) ? (const BYTE *)d->lpVertices
                     : d->lpDDVertex ? (const BYTE *)d->lpDDVertex->lpGbl->fpVidMem : NULL;
    struct vfmt f;
    int have_v = vb && vfmt_of(&f, d->dwVertexType, vsize);
    if (have_v) {
        /* the vertex range: dwVertexOffset is in bytes before the first one */
        f.base = vb + d->dwVertexOffset;
        f.n = d->dwVertexLength;
    }
    const BYTE *start = (const BYTE *)d->lpDDCommands->lpGbl->fpVidMem + d->dwCommandOffset;
    const BYTE *p = start, *end = p + d->dwCommandLength;
    c->dirty = 1;
    d->ddrval = DD_OK;
    while (p + sizeof(D3DHAL_DP2COMMAND) <= end) {
        const D3DHAL_DP2COMMAND *cmd = (const D3DHAL_DP2COMMAND *)p;
        const BYTE *q = p + sizeof *cmd;
        DWORD op = cmd->bCommand, n = cmd->wPrimitiveCount;
        const struct dp2op *o = op < sizeof dp2ops / sizeof dp2ops[0] ? &dp2ops[op] : &dp2ops[0];
        if (!(o->fixed | o->item) || q + o->fixed + n * o->item > end) {
            d->dwErrorOffset = (DWORD)(p - start);
            d->ddrval = D3DERR_COMMAND_UNPARSED;
            break;
        }
        if (!o->prim)
            state_op(c, cmd->bCommand, q, n, d->lpdwRStates);
        else if (validate(c) && have_v)
            primitives(c, &f, cmd, q);
        p = q + o->fixed + n * o->item;
    }
    return DDHAL_DRIVER_HANDLED;
}

/* --------------------------------------------------------------- caps */

#define PRIM_CAPS(SHADE)                                                                                           \
    {                                                                                                              \
        .dwSize = sizeof(D3DPRIMCAPS),                                                                             \
        .dwMiscCaps = D3DPMISCCAPS_MASKZ | D3DPMISCCAPS_CULLNONE | D3DPMISCCAPS_CULLCW | D3DPMISCCAPS_CULLCCW,      \
        .dwRasterCaps = D3DPRASTERCAPS_ZTEST | D3DPRASTERCAPS_SUBPIXEL | D3DPRASTERCAPS_FOGVERTEX |                 \
                        D3DPRASTERCAPS_FOGTABLE | D3DPRASTERCAPS_ZFOG | D3DPRASTERCAPS_WFOG |                       \
                        D3DPRASTERCAPS_WBUFFER | D3DPRASTERCAPS_MIPMAPLODBIAS,                                     \
        .dwZCmpCaps = D3DPCMPCAPS_NEVER | D3DPCMPCAPS_LESS | D3DPCMPCAPS_EQUAL | D3DPCMPCAPS_LESSEQUAL |            \
                      D3DPCMPCAPS_GREATER | D3DPCMPCAPS_NOTEQUAL | D3DPCMPCAPS_GREATEREQUAL | D3DPCMPCAPS_ALWAYS,  \
        .dwSrcBlendCaps = D3DPBLENDCAPS_ZERO | D3DPBLENDCAPS_ONE | D3DPBLENDCAPS_SRCCOLOR |                        \
                          D3DPBLENDCAPS_INVSRCCOLOR | D3DPBLENDCAPS_SRCALPHA | D3DPBLENDCAPS_INVSRCALPHA |         \
                          D3DPBLENDCAPS_DESTALPHA | D3DPBLENDCAPS_INVDESTALPHA | D3DPBLENDCAPS_DESTCOLOR |         \
                          D3DPBLENDCAPS_INVDESTCOLOR | D3DPBLENDCAPS_SRCALPHASAT | D3DPBLENDCAPS_BOTHSRCALPHA |   \
                          D3DPBLENDCAPS_BOTHINVSRCALPHA,                                                           \
        .dwDestBlendCaps = D3DPBLENDCAPS_ZERO | D3DPBLENDCAPS_ONE | D3DPBLENDCAPS_SRCCOLOR |                       \
                           D3DPBLENDCAPS_INVSRCCOLOR | D3DPBLENDCAPS_SRCALPHA | D3DPBLENDCAPS_INVSRCALPHA |        \
                           D3DPBLENDCAPS_DESTALPHA | D3DPBLENDCAPS_INVDESTALPHA | D3DPBLENDCAPS_DESTCOLOR |        \
                           D3DPBLENDCAPS_INVDESTCOLOR,                                                             \
        .dwAlphaCmpCaps = D3DPCMPCAPS_NEVER | D3DPCMPCAPS_LESS | D3DPCMPCAPS_EQUAL | D3DPCMPCAPS_LESSEQUAL |        \
                          D3DPCMPCAPS_GREATER | D3DPCMPCAPS_NOTEQUAL | D3DPCMPCAPS_GREATEREQUAL |                  \
                          D3DPCMPCAPS_ALWAYS,                                                                      \
        .dwShadeCaps = (SHADE) | D3DPSHADECAPS_SPECULARFLATRGB | D3DPSHADECAPS_SPECULARGOURAUDRGB |                \
                       D3DPSHADECAPS_ALPHAFLATBLEND | D3DPSHADECAPS_ALPHAGOURAUDBLEND | D3DPSHADECAPS_FOGFLAT |     \
                       D3DPSHADECAPS_FOGGOURAUD,                                                                   \
        .dwTextureCaps = D3DPTEXTURECAPS_PERSPECTIVE | D3DPTEXTURECAPS_ALPHA | D3DPTEXTURECAPS_TRANSPARENCY |      \
                         D3DPTEXTURECAPS_BORDER,                                                                   \
        .dwTextureFilterCaps = D3DPTFILTERCAPS_NEAREST | D3DPTFILTERCAPS_LINEAR | D3DPTFILTERCAPS_MINFPOINT |      \
                               D3DPTFILTERCAPS_MINFLINEAR | D3DPTFILTERCAPS_MAGFPOINT | D3DPTFILTERCAPS_MAGFLINEAR | \
                               D3DPTFILTERCAPS_MIPNEAREST | D3DPTFILTERCAPS_MIPLINEAR |                            \
                               D3DPTFILTERCAPS_LINEARMIPNEAREST | D3DPTFILTERCAPS_LINEARMIPLINEAR |                \
                               D3DPTFILTERCAPS_MIPFPOINT | D3DPTFILTERCAPS_MIPFLINEAR,                             \
        .dwTextureBlendCaps = D3DPTBLENDCAPS_DECAL | D3DPTBLENDCAPS_MODULATE | D3DPTBLENDCAPS_DECALALPHA |         \
                              D3DPTBLENDCAPS_MODULATEALPHA | D3DPTBLENDCAPS_COPY | D3DPTBLENDCAPS_ADD,             \
        .dwTextureAddressCaps = D3DPTADDRESSCAPS_WRAP | D3DPTADDRESSCAPS_MIRROR | D3DPTADDRESSCAPS_CLAMP |         \
                                D3DPTADDRESSCAPS_BORDER | D3DPTADDRESSCAPS_INDEPENDENTUV,                          \
    }

#define DEV_CAPS(SHADE)                                                                                            \
    {                                                                                                              \
        .dwDevCaps = D3DDEVCAPS_FLOATTLVERTEX | D3DDEVCAPS_EXECUTESYSTEMMEMORY | D3DDEVCAPS_TLVERTEXSYSTEMMEMORY |  \
                     D3DDEVCAPS_TEXTURESYSTEMMEMORY | D3DDEVCAPS_DRAWPRIMTLVERTEX | D3DDEVCAPS_DRAWPRIMITIVES2 |    \
                     D3DDEVCAPS_DRAWPRIMITIVES2EX,                                                                 \
        .dpcLineCaps = PRIM_CAPS(SHADE),                                                                           \
        .dpcTriCaps = PRIM_CAPS(SHADE),                                                                            \
        .dwDeviceRenderBitDepth = DDBD_8 | DDBD_16 | DDBD_24 | DDBD_32,                                            \
        .dwDeviceZBufferBitDepth = DDBD_16 | DDBD_32,                                                              \
        .dwMinTextureWidth = 1, .dwMinTextureHeight = 1,                                                           \
        .dwMaxTextureWidth = 2048, .dwMaxTextureHeight = 2048,                                                     \
        .dwMaxTextureRepeat = 1024, .dwMaxTextureAspectRatio = 2048, .dwMaxAnisotropy = 1,                         \
        .dvGuardBandLeft = -8192, .dvGuardBandTop = -8192, .dvGuardBandRight = 8191, .dvGuardBandBottom = 8191,    \
        .dwFVFCaps = 8,                                                                                            \
        .dwStencilCaps = D3DSTENCILCAPS_KEEP | D3DSTENCILCAPS_ZERO | D3DSTENCILCAPS_REPLACE |                      \
                         D3DSTENCILCAPS_INCRSAT | D3DSTENCILCAPS_DECRSAT | D3DSTENCILCAPS_INVERT |                 \
                         D3DSTENCILCAPS_INCR | D3DSTENCILCAPS_DECR,                                                \
        .dwTextureOpCaps = D3DTEXOPCAPS_DISABLE | D3DTEXOPCAPS_SELECTARG1 | D3DTEXOPCAPS_SELECTARG2 |              \
                           D3DTEXOPCAPS_MODULATE | D3DTEXOPCAPS_MODULATE2X | D3DTEXOPCAPS_MODULATE4X |             \
                           D3DTEXOPCAPS_ADD | D3DTEXOPCAPS_ADDSIGNED | D3DTEXOPCAPS_ADDSIGNED2X |                  \
                           D3DTEXOPCAPS_SUBTRACT | D3DTEXOPCAPS_ADDSMOOTH | D3DTEXOPCAPS_BLENDDIFFUSEALPHA |       \
                           D3DTEXOPCAPS_BLENDTEXTUREALPHA | D3DTEXOPCAPS_BLENDFACTORALPHA |                        \
                           D3DTEXOPCAPS_BLENDTEXTUREALPHAPM | D3DTEXOPCAPS_BLENDCURRENTALPHA |                     \
                           D3DTEXOPCAPS_PREMODULATE | D3DTEXOPCAPS_MODULATEALPHA_ADDCOLOR |                        \
                           D3DTEXOPCAPS_MODULATECOLOR_ADDALPHA | D3DTEXOPCAPS_MODULATEINVALPHA_ADDCOLOR |          \
                           D3DTEXOPCAPS_MODULATEINVCOLOR_ADDALPHA | D3DTEXOPCAPS_DOTPRODUCT3,                      \
        .wMaxTextureBlendStages = 8, .wMaxSimultaneousTextures = 2,                                                \
        .dwMaxActiveLights = 8, .dvMaxVertexW = 1e10f,                                                             \
        .dwVertexProcessingCaps = D3DVTXPCAPS_DIRECTIONALLIGHTS | D3DVTXPCAPS_POSITIONALLIGHTS |                   \
                                  D3DVTXPCAPS_LOCALVIEWER | D3DVTXPCAPS_MATERIALSOURCE7 | D3DVTXPCAPS_VERTEXFOG |  \
                                  D3DVTXPCAPS_TEXGEN,                                                              \
        .wMaxUserClipPlanes = 6, .wMaxVertexBlendMatrices = 4,                                                     \
    }

#define CALLBACKS                                                                                                  \
    .ContextCreate = sw_ContextCreate, .ContextDestroy = sw_ContextDestroy, .DrawPrimitives2 = sw_DrawPrimitives2, \
    .ValidateTextureStageState = sw_ValidateTextureStageState, .CreateSurfaceEx = sw_CreateSurfaceEx,              \
    .DestroySurface = sw_DestroySurface, .EvictManaged = sw_evict_managed

#define RGB_SHADE (D3DPSHADECAPS_COLORFLATRGB | D3DPSHADECAPS_COLORGOURAUDRGB)
#define MONO_SHADE (D3DPSHADECAPS_COLORFLATMONO | D3DPSHADECAPS_COLORGOURAUDMONO)

/* the names programs look for; the descriptions are ours */
struct d3d_driver sw_rgb = {
    .name = "RGB Emulation", .desc = "win98rw software rasterizer (RGB)", .guid = &IID_IDirect3DRGBDevice,
    .caps = DEV_CAPS(RGB_SHADE), .color_model = D3DCOLOR_RGB, .max_vertex_count = 65535, CALLBACKS,
};
struct d3d_driver sw_mmx = {
    .name = "MMX Emulation", .desc = "win98rw software rasterizer (MMX)", .guid = &IID_IDirect3DMMXDevice,
    .caps = DEV_CAPS(RGB_SHADE), .color_model = D3DCOLOR_RGB, .max_vertex_count = 65535, CALLBACKS,
};
struct d3d_driver sw_ramp = {
    .name = "Ramp Emulation", .desc = "win98rw software rasterizer (Ramp)", .guid = &IID_IDirect3DRampDevice,
    .caps = DEV_CAPS(MONO_SHADE | RGB_SHADE), .color_model = D3DCOLOR_MONO, .max_vertex_count = 65535, CALLBACKS,
};

/* the GUIDs inside the caps (not constants C can put in an initializer) */
void sw_init(void)
{
    char v[16];
    DWORD n = GetEnvironmentVariableA("W98RW_D3DSPAN", v, sizeof v);
    force_generic = n == 7 && v[0] == 'g';
    if (force_generic)
        TRACE("specialised pixel loops off (W98RW_D3DSPAN)\n");
    span_init();
    sw_rgb.caps.deviceGUID = IID_IDirect3DRGBDevice;
    sw_mmx.caps.deviceGUID = IID_IDirect3DMMXDevice;
    sw_ramp.caps.deviceGUID = IID_IDirect3DRampDevice;
}
