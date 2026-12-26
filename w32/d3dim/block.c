/* D3DIM.DLL for win98rw: the state blocks of Direct3D 7. A block keeps the
 * values and masks of what it holds, so that applying one costs no more
 * than its states.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma GCC optimize("O2")      /* the DLL is built for size, but a program may apply a block for every object */
#include "methods.h"

static void free_block(struct stateblock *b)
{
    if (b)
        mem_free(b->lights);
    mem_free(b);
}

static void forget_texture(struct stateblock *b, LPDDRAWI_DDRAWSURFACE_LCL lcl)
{
    for (int i = 0; i < STAGES; i++)
        if (b->tex[i] && dd_lcl(b->tex[i]) == lcl)
            b->tex[i] = NULL;
}

/* a texture is gone: no block of the device keeps it */
void blocks_forget_texture(struct device *d, LPDDRAWI_DDRAWSURFACE_LCL lcl)
{
    for (struct stateblock *b = d->blocks; b; b = b->next)
        forget_texture(b, lcl);
    if (d->recording)
        forget_texture(d->recording, lcl);
}

void blocks_free(struct device *d)
{
    while (d->blocks) {
        struct stateblock *b = d->blocks;
        d->blocks = b->next;
        free_block(b);
    }
    free_block(d->recording);
}

/* the block's entry of light i, a new one if it has none; NULL: no memory */
struct blocklight *block_light(struct stateblock *b, DWORD i)
{
    for (int k = 0; k < b->nlights; k++)
        if (b->lights[k].i == i)
            return &b->lights[k];
    if (b->nlights == b->maxlights) {
        int n = b->maxlights + 8;
        struct blocklight *l = mem_grow(b->lights, (unsigned)b->nlights * sizeof *l, (unsigned)n * sizeof *l);
        if (!l)
            return NULL;
        b->lights = l;
        b->maxlights = n;
    }
    struct blocklight *l = &b->lights[b->nlights++];
    memset(l, 0, sizeof *l);
    l->i = i;
    return l;
}

static struct stateblock *block(struct device *d, DWORD h)
{
    for (struct stateblock *b = d->blocks; b; b = b->next)
        if (b->handle == h)
            return b;
    return NULL;
}

static HRESULT add_block(struct device *d, struct stateblock *b, DWORD *h)
{
    b->handle = *h = ++d->next_block;
    b->next = d->blocks;
    d->blocks = b;
    return D3D_OK;
}

HRESULT WINAPI d7_BeginStateBlock(IDirect3DDevice7 *This)
{
    struct device *d = DEV(This);
    if (d->recording)
        return D3DERR_INBEGINSTATEBLOCK;
    d->recording = mem_alloc(sizeof *d->recording);
    memset(d->settled, 0xFF, sizeof d->settled);        /* the block gets every state */
    return d->recording ? D3D_OK : DDERR_OUTOFMEMORY;
}

HRESULT WINAPI d7_EndStateBlock(IDirect3DDevice7 *This, DWORD *h)
{
    struct device *d = DEV(This);
    if (!h)
        return DDERR_INVALIDPARAMS;
    if (!d->recording)
        return D3DERR_NOTINBEGINSTATEBLOCK;
    struct stateblock *b = d->recording;
    d->recording = NULL;
    return add_block(d, b, h);
}

/* k: each bit of the mask in turn, from the lowest */
#define EACH_BIT(k, mask) \
    for (DWORD left_ = (mask), k; left_ && ((k = (DWORD)__builtin_ctz(left_)), 1); left_ &= left_ - 1)

/* Applies what the block holds, or captures it from the device. A light
 * the device does not have cannot be captured: the block keeps what it had
 * of it. */
static HRESULT run_block(struct device *d, struct stateblock *b, int apply)
{
    for (DWORD w = 0; w < RS_MAX / 32; w++)
        EACH_BIT(k, b->rs_mask[w]) {
            DWORD i = w * 32 + k;
            if (apply)
                dev_set_rs(d, i, b->rs[i]);
            else
                b->rs[i] = d->rs[i];
        }
    for (DWORD s = 0; s < STAGES; s++)
        EACH_BIT(t, b->tss_mask[s]) {
            const DWORD uv = 1u << D3DTSS_ADDRESSU | 1u << D3DTSS_ADDRESSV;
            if (!apply)
                b->tss[s][t] = d->tss[s][t];
            else if (t == D3DTSS_ADDRESS && (b->tss_mask[s] & uv) == uv)
                d->tss[s][t] = b->tss[s][t];    /* it stands for the two, and they follow */
            else if (t == D3DTSS_ADDRESS || d->tss[s][t] != b->tss[s][t] || d->dtss[s][t] != b->tss[s][t])
                dev_set_tss(d, s, t, b->tss[s][t]);
        }
    EACH_BIT(t, b->trans_mask)
        (apply ? d_SetTransform : d_GetTransform)(&d->i7, t, &b->trans[t]);
    if (b->has_mat) {
        if (apply) {
            d->mat = b->mat;
            d->dirty |= DIRTY_LIGHTS;
        } else
            b->mat = d->mat;
    }
    if (b->has_vp) {
        if (apply)
            dev_set_viewport7(d, &b->vp);
        else
            b->vp = d->vp;
    }
    EACH_BIT(s, b->tex_mask) {
        if (apply)
            dev_set_texture(d, s, b->tex[s]);
        else
            b->tex[s] = d->tex[s];
    }
    EACH_BIT(i, b->clip_mask)
        (apply ? d7_SetClipPlane : d7_GetClipPlane)(&d->i7, i, b->clip[i]);
    HRESULT hr = D3D_OK;
    for (int k = 0; k < b->nlights; k++) {
        struct blocklight *l = &b->lights[k];
        if (apply) {
            if (l->has_l)
                d7_SetLight(&d->i7, l->i, &l->l);
            if (l->has_on)
                d7_LightEnable(&d->i7, l->i, l->on);
        } else {
            struct light7 *from = dev_light(d, l->i);
            if (!from) {
                hr = D3DERR_LIGHT_SET_FAILED;
                continue;
            }
            l->l = from->l;
            l->on = from->enabled;
        }
    }
    return hr;
}

static HRESULT use_block(struct device *d, DWORD h, int apply)
{
    struct stateblock *b = block(d, h);
    if (d->recording)
        return D3DERR_INBEGINSTATEBLOCK;
    if (!b)
        return D3DERR_INVALIDSTATEBLOCK;
    return run_block(d, b, apply);
}

HRESULT WINAPI d7_ApplyStateBlock(IDirect3DDevice7 *This, DWORD h) { return use_block(DEV(This), h, 1); }
HRESULT WINAPI d7_CaptureStateBlock(IDirect3DDevice7 *This, DWORD h) { return use_block(DEV(This), h, 0); }

HRESULT WINAPI d7_DeleteStateBlock(IDirect3DDevice7 *This, DWORD h)
{
    struct device *d = DEV(This);
    if (d->recording)
        return D3DERR_INBEGINSTATEBLOCK;
    for (struct stateblock **p = &d->blocks; *p; p = &(*p)->next)
        if ((*p)->handle == h) {
            struct stateblock *b = *p;
            *p = b->next;
            free_block(b);
            return D3D_OK;
        }
    return D3DERR_INVALIDSTATEBLOCK;
}

/* the render states of each type (D3DRENDERSTATETYPE); D3DSBT_ALL has both */
static const BYTE block_pixel[] = {
    2, 4, 7, 8, 9, 10, 14, 15, 16, 19, 20, 23, 24, 25, 26, 27, 33, 36, 37, 38, 40, 41, 47, 52, 53, 54, 55,
    56, 57, 58, 59, 60, 128, 129, 130, 131, 132, 133, 134, 135, 144,
};
static const BYTE block_vertex[] = {
    9, 22, 28, 29, 34, 35, 36, 37, 38, 48, 136, 137, 138, 139, 140, 141, 142, 143, 145, 146, 147, 148,
    151, 152,
};

static void mark(DWORD *mask, const BYTE *l, int n)
{
    for (int i = 0; i < n; i++)
        mask[l[i] / 32] |= 1u << (l[i] % 32);
}

HRESULT WINAPI d7_CreateStateBlock(IDirect3DDevice7 *This, D3DSTATEBLOCKTYPE type, DWORD *h)
{
    struct device *d = DEV(This);
    if (!h || type < D3DSBT_ALL || type > D3DSBT_VERTEXSTATE)
        return DDERR_INVALIDPARAMS;
    if (d->recording)
        return D3DERR_INBEGINSTATEBLOCK;
    struct stateblock *b = mem_alloc(sizeof *b);
    if (!b)
        return DDERR_OUTOFMEMORY;
    /* what Windows 98 SE with DirectX 8.1 restores */
    int pixel = type != D3DSBT_VERTEXSTATE, vertex = type != D3DSBT_PIXELSTATE, all = type == D3DSBT_ALL;
    if (pixel)
        mark(b->rs_mask, block_pixel, sizeof block_pixel);
    if (vertex)
        mark(b->rs_mask, block_vertex, sizeof block_vertex);
    for (int s = 0; s < STAGES; s++)
        b->tss_mask[s] = pixel ? (2u << D3DTSS_TEXTURETRANSFORMFLAGS) - 2
                               : 1u << D3DTSS_TEXCOORDINDEX | 1u << D3DTSS_TEXTURETRANSFORMFLAGS;
    if (all) {
        b->trans_mask = 1u << D3DTRANSFORMSTATE_WORLD | 1u << D3DTRANSFORMSTATE_VIEW | 1u << D3DTRANSFORMSTATE_PROJECTION |
                        7u << D3DTRANSFORMSTATE_WORLD1 | 0xFFu << D3DTRANSFORMSTATE_TEXTURE0;
        b->has_mat = b->has_vp = 1;
        b->tex_mask = (1u << STAGES) - 1;
        b->clip_mask = 0x3F;
    }
    /* the lights there are now: later ones do not join on Capture */
    for (int i = 0; vertex && i < d->nlights; i++) {
        if (!d->lights[i].set)
            continue;
        struct blocklight *l = block_light(b, (DWORD)i);
        if (!l) {
            free_block(b);
            return DDERR_OUTOFMEMORY;
        }
        l->has_l = all;
        l->has_on = 1;
    }
    run_block(d, b, 0);
    return add_block(d, b, h);
}
