/* D3DIM.DLL for win98rw: vertex formats: where in a program's vertices each
 * element is.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma GCC optimize("O2")      /* the DLL is built for size, but every draw call asks */
#include "d3di.h"

/* the position with its rhw or blending weights */
static DWORD pos_size(DWORD fvf)
{
    DWORD p = fvf & D3DFVF_POSITION_MASK;
    return p == D3DFVF_XYZ ? 12 : p == D3DFVF_XYZRHW ? 16 : p ? 16 + (p - D3DFVF_XYZB1) * 2 : 0;
}

DWORD fvf_size(DWORD fvf)
{
    if (fvf == D3DFVF_TLVERTEX)
        return sizeof(D3DTLVERTEX);
    DWORD s = pos_size(fvf);
    int nt = fvf_tex_count(fvf);
    if (!s || nt > 8)
        return 0;
    if (fvf & D3DFVF_NORMAL) s += 12;
    if (fvf & D3DFVF_RESERVED1) s += 4;
    if (fvf & D3DFVF_DIFFUSE) s += 4;
    if (fvf & D3DFVF_SPECULAR) s += 4;
    if (!(fvf >> 16))
        return s + (DWORD)nt * 8;       /* two numbers in every set */
    for (int i = 0; i < nt; i++)
        s += (DWORD)fvf_tex_dim(fvf, i) * 4;
    return s;
}

DWORD fvf_of_vt(D3DVERTEXTYPE vt)
{
    switch (vt) {
    case D3DVT_VERTEX: return D3DFVF_VERTEX;
    case D3DVT_LVERTEX: return D3DFVF_LVERTEX;
    case D3DVT_TLVERTEX: return D3DFVF_TLVERTEX;
    default: return 0;
    }
}

int vsrc_from_fvf(struct vsrc *s, DWORD fvf, const void *v, DWORD stride)
{
    DWORD size = fvf_size(fvf);
    if (!size)
        return 0;
    if (!stride)
        stride = size;
    memset(s, 0, sizeof *s);
    s->fvf = fvf;
    const BYTE *p = v;
    s->pos = p;
    s->pos_s = stride;
    p += pos_size(fvf);
    if (fvf & D3DFVF_NORMAL) { s->normal = p; s->normal_s = stride; p += 12; }
    if (fvf & D3DFVF_RESERVED1) p += 4;
    if (fvf & D3DFVF_DIFFUSE) { s->diffuse = p; s->diffuse_s = stride; p += 4; }
    if (fvf & D3DFVF_SPECULAR) { s->specular = p; s->specular_s = stride; p += 4; }
    s->ntex = fvf_tex_count(fvf);
    for (int i = 0; i < s->ntex; i++) {
        s->tex[i] = p;
        s->tex_s[i] = stride;
        s->tex_dim[i] = fvf_tex_dim(fvf, i);
        p += s->tex_dim[i] * 4;
    }
    return 1;
}

/* the same for a draw call: mostly the format is that of the last one, and
 * only the address is new */
struct vsrc *vsrc_at(struct device *d, DWORD fvf, const void *v)
{
    struct vsrc *s = &d->src;
    if (fvf != s->fvf || !fvf)
        return vsrc_from_fvf(s, fvf, v, 0) ? s : NULL;
    ptrdiff_t by = (const BYTE *)v - s->pos;
    s->pos += by;
    if (s->normal) s->normal += by;
    if (s->diffuse) s->diffuse += by;
    if (s->specular) s->specular += by;
    for (int i = 0; i < s->ntex; i++)
        s->tex[i] += by;
    s->buffer = 0;
    s->codes = NULL;
    return s;
}

int vsrc_from_strided(struct vsrc *s, DWORD fvf, const D3DDRAWPRIMITIVESTRIDEDDATA *sd)
{
    if (!fvf_size(fvf) || !sd->position.lpvData)
        return 0;
    memset(s, 0, sizeof *s);
    s->fvf = fvf;
    s->pos = sd->position.lpvData; s->pos_s = sd->position.dwStride;
    if (fvf & D3DFVF_NORMAL) { s->normal = sd->normal.lpvData; s->normal_s = sd->normal.dwStride; }
    if (fvf & D3DFVF_DIFFUSE) { s->diffuse = sd->diffuse.lpvData; s->diffuse_s = sd->diffuse.dwStride; }
    if (fvf & D3DFVF_SPECULAR) { s->specular = sd->specular.lpvData; s->specular_s = sd->specular.dwStride; }
    s->ntex = fvf_tex_count(fvf);
    for (int i = 0; i < s->ntex; i++) {
        s->tex[i] = sd->textureCoords[i].lpvData;
        s->tex_s[i] = sd->textureCoords[i].dwStride;
        s->tex_dim[i] = fvf_tex_dim(fvf, i);
    }
    if ((fvf & D3DFVF_NORMAL && !s->normal) || (fvf & D3DFVF_DIFFUSE && !s->diffuse) ||
        (fvf & D3DFVF_SPECULAR && !s->specular))
        return 0;
    return 1;
}
