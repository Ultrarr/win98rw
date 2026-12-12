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

void sw_room(unsigned bytes, const struct swtex *keep)
{
    unsigned budget = tex_budget();
    while (sw_texbytes + bytes > budget) {
        struct swtex *best = NULL;
        DWORD bprio = 0, bage = 0;
        for (DWORD i = 0; i < nsurfs; i++) {
            struct swsurf *s = surfs[i];
            if (!s || !s->tex.mem || &s->tex == keep || s->tex.used == sw_tick)
                continue;
            DWORD prio = 0, lod;
            if (s->lcl && !dd_managed(s->lcl, &prio, &lod))
                prio = 0;
            DWORD age = sw_tick - s->tex.used;
            if (!best || prio < bprio || (prio == bprio && age > bage)) {
                best = &s->tex;
                bprio = prio;
                bage = age;
            }
        }
        if (!best)
            return;                             /* all in use: go over the budget */
        TRACE("texture memory: %u + %u > %u, dropping a copy of %u bytes\n", sw_texbytes, bytes, budget,
              best->memsize * 4);
        tex_drop(best);
    }
}

/* IDirect3D7::EvictManagedTextures: drop the copies of managed textures */
void sw_evict_managed(void)
{
    for (DWORD i = 0; i < nsurfs; i++) {
        struct swsurf *s = surfs[i];
        DWORD prio, lod;
        if (s && s->tex.mem && s->lcl && dd_managed(s->lcl, &prio, &lod))
            tex_drop(&s->tex);
    }
    for (struct swctx *c = contexts; c; c = c->next)
        c->dirty = 1;
}

static void all_dirty(void)
{
    for (struct swctx *c = contexts; c; c = c->next)
        c->dirty = 1;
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
        struct swsurf **a = mem_alloc(n * sizeof *a);
        if (!a) {
            d->ddRVal = DDERR_OUTOFMEMORY;
            return DDHAL_DRIVER_HANDLED;
        }
        memset(a, 0, n * sizeof *a);
        if (surfs) {
            memcpy(a, surfs, nsurfs * sizeof *a);
            mem_free(surfs);
        }
        surfs = a;
        nsurfs = n;
    }
    struct swsurf *s = surfs[h - 1];
    if (!s) {
        s = mem_alloc(sizeof *s);
        if (!s) {
            d->ddRVal = DDERR_OUTOFMEMORY;
            return DDHAL_DRIVER_HANDLED;
        }
        memset(s, 0, sizeof *s);
        surfs[h - 1] = s;
    }
    if (s->lcl != l)
        tex_drop(&s->tex);
    s->lcl = l;
    s->tex.valid = 0;                           /* new pixels (a texture Load) */
    all_dirty();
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
        mem_free(s);
        surfs[h - 1] = NULL;
    }
    for (struct swctx *c = contexts; c; c = c->next) {
        if (c->rt == l)
            c->rt = NULL;
        if (c->zb == l)
            c->zb = NULL;
        c->dirty = 1;
    }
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
    memset(c, 0, sizeof *c);
    c->rt = d->lpDDSLcl;
    c->zb = d->lpDDSZLcl;
    for (int s = 0; s < STAGES; s++) {
        c->tss[s][D3DTSS_COLOROP] = s ? D3DTOP_DISABLE : D3DTOP_MODULATE;
        c->tss[s][D3DTSS_ALPHAOP] = s ? D3DTOP_DISABLE : D3DTOP_SELECTARG1;
        c->tss[s][D3DTSS_COLORARG1] = c->tss[s][D3DTSS_ALPHAARG1] = D3DTA_TEXTURE;
        c->tss[s][D3DTSS_COLORARG2] = c->tss[s][D3DTSS_ALPHAARG2] = D3DTA_CURRENT;
        c->tss[s][D3DTSS_ADDRESSU] = c->tss[s][D3DTSS_ADDRESSV] = D3DTADDRESS_WRAP;
        c->tss[s][D3DTSS_MAGFILTER] = D3DTFG_POINT;
        c->tss[s][D3DTSS_MINFILTER] = D3DTFN_POINT;
        c->tss[s][D3DTSS_TEXCOORDINDEX] = (DWORD)s;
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
    c->wnear = 0;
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

static int trailing(DWORD m)
{
    int n = 0;
    if (!m)
        return 0;
    while (!(m & 1)) {
        m >>= 1;
        n++;
    }
    return n;
}

static int bits(DWORD m)
{
    int n = 0;
    for (; m; m >>= 1)
        n += m & 1;
    return n;
}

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

static int set_target(struct swctx *c, struct target *t, LPDDRAWI_DDRAWSURFACE_LCL l)
{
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
    t->w = g->wWidth;
    t->h = g->wHeight;
    DWORD rm = f->dwRBitMask, gm = f->dwGBitMask, bm = f->dwBBitMask;
    t->r_sh = trailing(rm); t->r_bits = bits(rm);
    t->g_sh = trailing(gm); t->g_bits = bits(gm);
    t->b_sh = trailing(bm); t->b_bits = bits(bm);
    if (!t->r_bits || !t->g_bits || !t->b_bits || t->r_bits > 8 || t->g_bits > 8 || t->b_bits > 8)
        return 0;
    t->amask = (f->dwFlags & DDPF_ALPHAPIXELS) ? f->dwRGBAlphaBitMask : 0;
    t->is565 = t->bpp == 2 && rm == 0xF800 && gm == 0x7E0 && bm == 0x1F;
    t->is555 = t->bpp == 2 && rm == 0x7C00 && gm == 0x3E0 && bm == 0x1F;
    t->is32 = t->bpp == 4 && rm == 0xFF0000 && gm == 0xFF00 && bm == 0xFF;
    return 1;
}

/* a depth buffer's layout; 0 if it is not one we can use */
static int depth_layout(LPDDRAWI_DDRAWSURFACE_LCL z, BYTE **bitsp, LONG *pitch, int *bytes, DWORD *mask, int *nbits,
                        int *lo, DWORD *smask)
{
    if (!z || !z->lpGbl->fpVidMem)
        return 0;
    const DDPIXELFORMAT *f = &z->lpGbl->ddpfSurface;
    int b = (int)f->dwZBufferBitDepth / 8;
    if (b != 2 && b != 4)
        return 0;
    DWORD m = f->dwZBitMask;
    if (!m)
        m = b == 2 ? 0xFFFF : 0xFFFFFFFF;
    *smask = (f->dwFlags & DDPF_STENCILBUFFER) ? f->dwStencilBitMask & ~m : 0;
    *bitsp = (BYTE *)z->lpGbl->fpVidMem;
    *pitch = z->lpGbl->lPitch;
    *bytes = b;
    *mask = m;
    *nbits = bits(m);
    *lo = trailing(m);
    return 1;
}

static int validate(struct swctx *c)
{
    if (!c->dirty)
        return c->ok;
    c->dirty = 0;
    c->ok = 0;
    if (!c->rt || dd_lost(c->rt) || !set_target(c, &c->t, c->rt))
        return 0;
    const DWORD *rs = c->rs;

    /* depth */
    c->zbits = NULL;
    c->zbytes = 0;
    c->zdepth = c->zlo = 0;
    c->zmask = 0;
    int zw = 0, zh = 0;
    DWORD smask = 0;
    c->stencil = 0;
    c->smask = 0;
    c->slo = 0;
    if ((rs[D3DRENDERSTATE_ZENABLE] || rs[D3DRENDERSTATE_STENCILENABLE]) && c->zb && !dd_lost(c->zb) &&
        depth_layout(c->zb, &c->zbits, &c->zpitch, &c->zbytes, &c->zmask, &c->zdepth, &c->zlo, &smask)) {
        zw = c->zb->lpGbl->wWidth;
        zh = c->zb->lpGbl->wHeight;
        if (rs[D3DRENDERSTATE_STENCILENABLE] && smask) {
            c->stencil = 1;
            c->smask = smask;
            c->slo = trailing(smask);
        }
        if (!rs[D3DRENDERSTATE_ZENABLE] && !c->stencil) {
            c->zbits = NULL;
            c->zbytes = 0;
        }
    }
    c->ztest = rs[D3DRENDERSTATE_ZENABLE] != 0;
    c->zwrite = c->ztest && rs[D3DRENDERSTATE_ZWRITEENABLE] != 0;
    c->wbuf = rs[D3DRENDERSTATE_ZENABLE] == D3DZB_USEW && c->zbytes;
    c->wscale = c->wfar > c->wnear ? 1.0f / (c->wfar - c->wnear) : 1.0f;

    /* where pixels may go: the viewport, the target, the depth buffer */
    RECT tr = { 0, 0, c->t.w, c->t.h };
    if (c->zbytes) {
        if (zw < tr.right) tr.right = zw;
        if (zh < tr.bottom) tr.bottom = zh;
    }
    c->clip = c->vp;
    if (c->clip.right <= c->clip.left || c->clip.bottom <= c->clip.top)
        c->clip = tr;
    if (c->clip.left < tr.left) c->clip.left = tr.left;
    if (c->clip.top < tr.top) c->clip.top = tr.top;
    if (c->clip.right > tr.right) c->clip.right = tr.right;
    if (c->clip.bottom > tr.bottom) c->clip.bottom = tr.bottom;
    if (c->clip.right <= c->clip.left || c->clip.bottom <= c->clip.top)
        return 0;

    /* stages and textures */
    c->ck = rs[D3DRENDERSTATE_COLORKEYENABLE] != 0;
    c->nstages = 0;
    while (c->nstages < STAGES && c->tss[c->nstages][D3DTSS_COLOROP] != D3DTOP_DISABLE)
        c->nstages++;
    c->ntex = 0;
    sw_tick++;
    for (int st = 0; st < 2; st++) {
        const DWORD *t = c->tss[st];
        c->tex[st] = NULL;
        c->texset[st] = (int)(t[D3DTSS_TEXCOORDINDEX] & 0xFFFF);
        c->wrap[st] = c->texset[st] < 8 ? rs[D3DRENDERSTATE_WRAP0 + c->texset[st]] : 0;
        c->maglin[st] = t[D3DTSS_MAGFILTER] != D3DTFG_POINT;
        c->minlin[st] = t[D3DTSS_MINFILTER] != D3DTFN_POINT;
        c->mip[st] = t[D3DTSS_MIPFILTER] == D3DTFP_POINT ? 1 : t[D3DTSS_MIPFILTER] == D3DTFP_LINEAR ? 2 : 0;
        c->base[st] = (int)(t[D3DTSS_MAXMIPLEVEL] < MAXLEV ? t[D3DTSS_MAXMIPLEVEL] : MAXLEV - 1);
        union { DWORD u; float f; } bias = { t[D3DTSS_MIPMAPLODBIAS] };
        c->lodbias[st] = clampf(bias.f, -16, 16);
        if (st < c->nstages && c->tss[st][D3DTSS_TEXTUREMAP]) {
            struct swsurf *s = sw_surf(c->tss[st][D3DTSS_TEXTUREMAP]);
            if (s && s->lcl && !dd_lost(s->lcl))
                c->tex[st] = tex_get(s, c->ck);
            if (c->tex[st]) {
                c->ntex = st + 1;
                /* MAXMIPLEVEL counts from the full-size level */
                c->base[st] = c->base[st] > c->tex[st]->skip ? c->base[st] - c->tex[st]->skip : 0;
            }
        }
    }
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

static int rect_cut(RECT *o, const RECT *r, LONG w, LONG h)
{
    o->left = r->left < 0 ? 0 : r->left;
    o->top = r->top < 0 ? 0 : r->top;
    o->right = r->right > w ? w : r->right;
    o->bottom = r->bottom > h ? h : r->bottom;
    return o->right > o->left && o->bottom > o->top;
}

static void clear(struct swctx *c, const D3DHAL_DP2CLEAR *cl, int n)
{
    struct target t;
    if ((cl->dwFlags & D3DCLEAR_TARGET) && c->rt && !dd_lost(c->rt) && set_target(c, &t, c->rt)) {
        DWORD v = pack_color(&t, cl->dwFillColor);
        for (int i = 0; i < n; i++) {
            RECT r;
            if (rect_cut(&r, &cl->Rects[i], t.w, t.h))
                fill_rect(t.bits, t.pitch, t.bpp, &r, v, 0);
        }
    }
    BYTE *zb;
    LONG zp;
    int zbytes, zn, zlo;
    DWORD zm;
    DWORD sm;
    if ((cl->dwFlags & (D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL)) && c->zb && !dd_lost(c->zb) &&
        depth_layout(c->zb, &zb, &zp, &zbytes, &zm, &zn, &zlo, &sm)) {
        float z = cl->dvFillDepth;
        DWORD z30 = (DWORD)f2i(clampf(z, 0, 1) * 1073741760.0f);    /* just under 2^30 (as a float) */
        DWORD zv = zn <= 30 ? (z30 >> (30 - zn)) << zlo : (z30 << (zn - 30)) & zm;
        DWORD v = 0, keep = 0;
        if (cl->dwFlags & D3DCLEAR_ZBUFFER)
            v |= zv;
        else
            keep |= zm;
        if (sm && (cl->dwFlags & D3DCLEAR_STENCIL))
            v |= (cl->dwFillStencil << trailing(sm)) & sm;
        else
            keep |= sm;
        keep |= ~(zm | sm) & (zbytes == 2 ? 0xFFFF : 0xFFFFFFFF);
        for (int i = 0; i < n; i++) {
            RECT r;
            if (rect_cut(&r, &cl->Rects[i], c->zb->lpGbl->wWidth, c->zb->lpGbl->wHeight))
                fill_rect(zb, zp, zbytes, &r, v, keep);
        }
    }
}

/* ------------------------------------------------------------- vertices */

struct vfmt {
    const BYTE *base;
    DWORD size, n;
    int dif, spc, ntex;
    int tex[8], dim[8];
};

static int vfmt_of(struct vfmt *f, DWORD fvf, const void *base, DWORD size, DWORD n)
{
    if ((fvf & D3DFVF_POSITION_MASK) != D3DFVF_XYZRHW)
        return 0;
    int o = 16;
    if (fvf & D3DFVF_RESERVED1)
        o += 4;
    f->dif = (fvf & D3DFVF_DIFFUSE) ? (o += 4) - 4 : -1;
    f->spc = (fvf & D3DFVF_SPECULAR) ? (o += 4) - 4 : -1;
    f->ntex = (int)((fvf & D3DFVF_TEXCOUNT_MASK) >> D3DFVF_TEXCOUNT_SHIFT);
    if (f->ntex > 8)
        return 0;
    for (int i = 0; i < f->ntex; i++) {
        DWORD t = (fvf >> (16 + i * 2)) & 3;
        int dim = t == D3DFVF_TEXTUREFORMAT1 ? 1 : t == D3DFVF_TEXTUREFORMAT3 ? 3 : t == D3DFVF_TEXTUREFORMAT4 ? 4 : 2;
        f->tex[i] = o;
        f->dim[i] = dim;
        o += dim * 4;
    }
    f->size = size ? size : (DWORD)o;
    if (f->size < (DWORD)o)
        return 0;
    f->base = base;
    f->n = n;
    return 1;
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

/* ------------------------------------------------------------- drawing */

static void tri3(struct swctx *c, const struct vfmt *f, DWORD i0, DWORD i1, DWORD i2)
{
    if (i0 >= f->n || i1 >= f->n || i2 >= f->n)
        return;
    struct rv a, b, d;
    vert(c, f, i0, &a);
    vert(c, f, i1, &b);
    vert(c, f, i2, &d);
    tri_draw(c, &a, &b, &d, &a);
}

static void line2(struct swctx *c, const struct vfmt *f, DWORD i0, DWORD i1, int last)
{
    if (i0 >= f->n || i1 >= f->n)
        return;
    struct rv a, b;
    vert(c, f, i0, &a);
    vert(c, f, i1, &b);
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
        point_draw(c, &a);
    }
}

/* -------------------------------------------------------- DrawPrimitives2 */

static DWORD PASCAL sw_DrawPrimitives2(LPD3DHAL_DRAWPRIMITIVES2DATA d)
{
    struct swctx *c = (struct swctx *)d->dwhContext;
    DWORD vsize = d->dwVertexSize;             /* shares its place with ddrval */
    const BYTE *vb = (d->dwFlags & D3DHALDP2_USERMEMVERTICES) ? (const BYTE *)d->lpVertices
                     : d->lpDDVertex ? (const BYTE *)d->lpDDVertex->lpGbl->fpVidMem : NULL;
    struct vfmt f;
    memset(&f, 0, sizeof f);
    int have_v = vb && vfmt_of(&f, d->dwVertexType, vb, vsize, 0);
    if (have_v) {
        /* the vertex range: dwVertexOffset is in bytes before the first one */
        f.base = vb + d->dwVertexOffset;
        f.n = d->dwVertexLength;
    }
    const BYTE *p = (const BYTE *)d->lpDDCommands->lpGbl->fpVidMem + d->dwCommandOffset;
    const BYTE *start = p, *end = p + d->dwCommandLength;
    HRESULT err = DD_OK;
    c->dirty = 1;
    int last = 1;
    while (p + sizeof(D3DHAL_DP2COMMAND) <= end) {
        const D3DHAL_DP2COMMAND *cmd = (const D3DHAL_DP2COMMAND *)p;
        const BYTE *q = p + sizeof *cmd;
        DWORD n = cmd->wPrimitiveCount, len;
        int draws = cmd->bCommand != D3DDP2OP_RENDERSTATE && cmd->bCommand != D3DDP2OP_TEXTURESTAGESTATE &&
                    cmd->bCommand != D3DDP2OP_VIEWPORTINFO && cmd->bCommand != D3DDP2OP_WINFO &&
                    cmd->bCommand != D3DDP2OP_ZRANGE && cmd->bCommand != D3DDP2OP_SETRENDERTARGET &&
                    cmd->bCommand != D3DDP2OP_CLEAR && cmd->bCommand != D3DDP2OP_TEXBLT &&
                    cmd->bCommand != D3DDP2OP_SETPRIORITY && cmd->bCommand != D3DDP2OP_SETTEXLOD;
        int ok = draws && validate(c) && have_v;
        last = c->rs[D3DRENDERSTATE_LASTPIXEL] != 0;
        switch (cmd->bCommand) {
        case D3DDP2OP_RENDERSTATE: {
            len = n * sizeof(D3DHAL_DP2RENDERSTATE);
            if (q + len > end)
                goto bad;
            const D3DHAL_DP2RENDERSTATE *s = (const D3DHAL_DP2RENDERSTATE *)q;
            for (DWORD i = 0; i < n; i++) {
                DWORD r = (DWORD)s[i].RenderState;
                if (r < RS_MAX) {
                    c->rs[r] = s[i].dwState;
                    if (d->lpdwRStates)
                        d->lpdwRStates[r] = s[i].dwState;
                }
            }
            c->dirty = 1;
            break;
        }
        case D3DDP2OP_TEXTURESTAGESTATE: {
            len = n * sizeof(D3DHAL_DP2TEXTURESTAGESTATE);
            if (q + len > end)
                goto bad;
            const D3DHAL_DP2TEXTURESTAGESTATE *s = (const D3DHAL_DP2TEXTURESTAGESTATE *)q;
            for (DWORD i = 0; i < n; i++)
                if (s[i].wStage < STAGES && s[i].TSState < TSS_MAX)
                    c->tss[s[i].wStage][s[i].TSState] = s[i].dwValue;
            c->dirty = 1;
            break;
        }
        case D3DDP2OP_VIEWPORTINFO: {
            len = n * sizeof(D3DHAL_DP2VIEWPORTINFO);
            if (q + len > end)
                goto bad;
            if (n) {
                const D3DHAL_DP2VIEWPORTINFO *v = (const D3DHAL_DP2VIEWPORTINFO *)q + (n - 1);
                c->vp.left = (LONG)v->dwX;
                c->vp.top = (LONG)v->dwY;
                c->vp.right = (LONG)(v->dwX + v->dwWidth);
                c->vp.bottom = (LONG)(v->dwY + v->dwHeight);
            }
            c->dirty = 1;
            break;
        }
        case D3DDP2OP_WINFO:
            len = n * sizeof(D3DHAL_DP2WINFO);
            if (q + len > end)
                goto bad;
            if (n) {
                const D3DHAL_DP2WINFO *w = (const D3DHAL_DP2WINFO *)q + (n - 1);
                c->wnear = w->dwWNear;
                c->wfar = w->dwWFar;
            }
            c->dirty = 1;
            break;
        case D3DDP2OP_TEXBLT: {
            /* only the preload form (no destination): convert the texture now */
            len = n * sizeof(D3DHAL_DP2TEXBLT);
            if (q + len > end)
                goto bad;
            for (DWORD i = 0; i < n; i++) {
                const D3DHAL_DP2TEXBLT *b = (const D3DHAL_DP2TEXBLT *)q + i;
                struct swsurf *s = b->dwDDDestSurface ? NULL : sw_surf(b->dwDDSrcSurface);
                if (s && s->lcl && !dd_lost(s->lcl))
                    tex_get(s, c->rs[D3DRENDERSTATE_COLORKEYENABLE] != 0);
            }
            break;
        }
        case D3DDP2OP_SETPRIORITY:                  /* read from the surface when needed */
            len = n * sizeof(D3DHAL_DP2SETPRIORITY);
            break;
        case D3DDP2OP_SETTEXLOD:
            len = n * sizeof(D3DHAL_DP2SETTEXLOD);
            break;
        case D3DDP2OP_ZRANGE:
            len = n * sizeof(D3DHAL_DP2ZRANGE);     /* z arrives in 0..1 already */
            break;
        case D3DDP2OP_SETRENDERTARGET: {
            len = n * sizeof(D3DHAL_DP2SETRENDERTARGET);
            if (q + len > end)
                goto bad;
            if (n) {
                const D3DHAL_DP2SETRENDERTARGET *t = (const D3DHAL_DP2SETRENDERTARGET *)q + (n - 1);
                struct swsurf *rt = sw_surf(t->hRenderTarget), *zs = sw_surf(t->hZBuffer);
                c->rt = rt ? rt->lcl : NULL;
                c->zb = zs ? zs->lcl : NULL;
            }
            c->dirty = 1;
            break;
        }
        case D3DDP2OP_CLEAR:
            len = offsetof(D3DHAL_DP2CLEAR, Rects) + n * sizeof(RECT);
            if (q + len > end)
                goto bad;
            clear(c, (const D3DHAL_DP2CLEAR *)q, (int)n);
            break;
        case D3DDP2OP_POINTS: {
            len = n * sizeof(D3DHAL_DP2POINTS);
            if (q + len > end)
                goto bad;
            const D3DHAL_DP2POINTS *s = (const D3DHAL_DP2POINTS *)q;
            if (ok)
                for (DWORD i = 0; i < n; i++)
                    points(c, &f, s[i].wVStart, s[i].wCount);
            break;
        }
        case D3DDP2OP_LINELIST: {
            len = sizeof(D3DHAL_DP2LINELIST);
            if (q + len > end)
                goto bad;
            DWORD s = ((const D3DHAL_DP2LINELIST *)q)->wVStart;
            if (ok)
                for (DWORD i = 0; i < n; i++)
                    line2(c, &f, s + i * 2, s + i * 2 + 1, last);
            break;
        }
        case D3DDP2OP_LINESTRIP: {
            len = sizeof(D3DHAL_DP2LINESTRIP);
            if (q + len > end)
                goto bad;
            DWORD s = ((const D3DHAL_DP2LINESTRIP *)q)->wVStart;
            if (ok)
                for (DWORD i = 0; i < n; i++)
                    line2(c, &f, s + i, s + i + 1, last && i == n - 1);
            break;
        }
        case D3DDP2OP_INDEXEDLINELIST: {
            len = n * sizeof(D3DHAL_DP2INDEXEDLINELIST);
            if (q + len > end)
                goto bad;
            const D3DHAL_DP2INDEXEDLINELIST *s = (const D3DHAL_DP2INDEXEDLINELIST *)q;
            if (ok)
                for (DWORD i = 0; i < n; i++)
                    line2(c, &f, s[i].wV1, s[i].wV2, last);
            break;
        }
        case D3DDP2OP_INDEXEDLINELIST2: {
            len = sizeof(D3DHAL_DP2STARTVERTEX) + n * 4;
            if (q + len > end)
                goto bad;
            DWORD b = ((const D3DHAL_DP2STARTVERTEX *)q)->wVStart;
            const WORD *ix = (const WORD *)(q + sizeof(D3DHAL_DP2STARTVERTEX));
            if (ok)
                for (DWORD i = 0; i < n; i++)
                    line2(c, &f, b + ix[i * 2], b + ix[i * 2 + 1], last);
            break;
        }
        case D3DDP2OP_INDEXEDLINESTRIP: {
            len = sizeof(D3DHAL_DP2STARTVERTEX) + (n + 1) * 2;
            if (q + len > end)
                goto bad;
            DWORD b = ((const D3DHAL_DP2STARTVERTEX *)q)->wVStart;
            const WORD *ix = (const WORD *)(q + sizeof(D3DHAL_DP2STARTVERTEX));
            if (ok)
                for (DWORD i = 0; i < n; i++)
                    line2(c, &f, b + ix[i], b + ix[i + 1], last && i == n - 1);
            break;
        }
        case D3DDP2OP_TRIANGLELIST: {
            len = sizeof(D3DHAL_DP2TRIANGLELIST);
            if (q + len > end)
                goto bad;
            DWORD s = ((const D3DHAL_DP2TRIANGLELIST *)q)->wVStart;
            if (ok)
                for (DWORD i = 0; i < n; i++)
                    tri3(c, &f, s + i * 3, s + i * 3 + 1, s + i * 3 + 2);
            break;
        }
        case D3DDP2OP_TRIANGLESTRIP: {
            len = sizeof(D3DHAL_DP2TRIANGLESTRIP);
            if (q + len > end)
                goto bad;
            DWORD s = ((const D3DHAL_DP2TRIANGLESTRIP *)q)->wVStart;
            if (ok)
                for (DWORD i = 0; i < n; i++) {
                    if (i & 1)
                        tri3(c, &f, s + i, s + i + 2, s + i + 1);
                    else
                        tri3(c, &f, s + i, s + i + 1, s + i + 2);
                }
            break;
        }
        case D3DDP2OP_TRIANGLEFAN: {
            len = sizeof(D3DHAL_DP2TRIANGLEFAN);
            if (q + len > end)
                goto bad;
            DWORD s = ((const D3DHAL_DP2TRIANGLEFAN *)q)->wVStart;
            if (ok)
                for (DWORD i = 0; i < n; i++)
                    tri3(c, &f, s + i + 1, s + i + 2, s);
            break;
        }
        case D3DDP2OP_INDEXEDTRIANGLELIST: {
            len = n * sizeof(D3DHAL_DP2INDEXEDTRIANGLELIST);
            if (q + len > end)
                goto bad;
            const D3DHAL_DP2INDEXEDTRIANGLELIST *s = (const D3DHAL_DP2INDEXEDTRIANGLELIST *)q;
            if (ok)
                for (DWORD i = 0; i < n; i++)
                    tri3(c, &f, s[i].wV1, s[i].wV2, s[i].wV3);
            break;
        }
        case D3DDP2OP_INDEXEDTRIANGLELIST2: {
            len = sizeof(D3DHAL_DP2STARTVERTEX) + n * 6;
            if (q + len > end)
                goto bad;
            DWORD b = ((const D3DHAL_DP2STARTVERTEX *)q)->wVStart;
            const WORD *ix = (const WORD *)(q + sizeof(D3DHAL_DP2STARTVERTEX));
            if (ok)
                for (DWORD i = 0; i < n; i++, ix += 3)
                    tri3(c, &f, b + ix[0], b + ix[1], b + ix[2]);
            break;
        }
        case D3DDP2OP_INDEXEDTRIANGLESTRIP: {
            len = sizeof(D3DHAL_DP2STARTVERTEX) + (n + 2) * 2;
            if (q + len > end)
                goto bad;
            DWORD b = ((const D3DHAL_DP2STARTVERTEX *)q)->wVStart;
            const WORD *ix = (const WORD *)(q + sizeof(D3DHAL_DP2STARTVERTEX));
            if (ok)
                for (DWORD i = 0; i < n; i++) {
                    if (i & 1)
                        tri3(c, &f, b + ix[i], b + ix[i + 2], b + ix[i + 1]);
                    else
                        tri3(c, &f, b + ix[i], b + ix[i + 1], b + ix[i + 2]);
                }
            break;
        }
        case D3DDP2OP_INDEXEDTRIANGLEFAN: {
            len = sizeof(D3DHAL_DP2STARTVERTEX) + (n + 2) * 2;
            if (q + len > end)
                goto bad;
            DWORD b = ((const D3DHAL_DP2STARTVERTEX *)q)->wVStart;
            const WORD *ix = (const WORD *)(q + sizeof(D3DHAL_DP2STARTVERTEX));
            if (ok)
                for (DWORD i = 0; i < n; i++)
                    tri3(c, &f, b + ix[i + 1], b + ix[i + 2], b + ix[0]);
            break;
        }
        default:
            goto bad;
        }
        if (q + len > end)
            goto bad;
        p = q + len;
    }
    d->ddrval = err;
    return DDHAL_DRIVER_HANDLED;
bad:
    d->dwErrorOffset = (DWORD)(p - start);
    d->ddrval = D3DERR_COMMAND_UNPARSED;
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
