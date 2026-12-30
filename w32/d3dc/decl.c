/* D3D8/D3D9 core: pixel formats, flexible vertex formats and vertex
 * declarations.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "d3dc.h"

static const struct fmt_info fmts[] = {
    { FMT_R5G6B5, 16, 0, 0, FI_DISPLAY | FI_TEXTURE | FI_TARGET, 0xF800, 0x07E0, 0x001F, 0 },
    { FMT_X1R5G5B5, 16, 0, 0, FI_DISPLAY | FI_TEXTURE | FI_TARGET, 0x7C00, 0x03E0, 0x001F, 0 },
    { FMT_A1R5G5B5, 16, 0, 0, FI_TEXTURE, 0x7C00, 0x03E0, 0x001F, 0x8000 },
    { FMT_A4R4G4B4, 16, 0, 0, FI_TEXTURE, 0x0F00, 0x00F0, 0x000F, 0xF000 },
    { FMT_X4R4G4B4, 16, 0, 0, 0, 0x0F00, 0x00F0, 0x000F, 0 },
    { FMT_X8R8G8B8, 32, 0, 0, FI_DISPLAY | FI_TEXTURE | FI_TARGET, 0xFF0000, 0xFF00, 0xFF, 0 },
    { FMT_A8R8G8B8, 32, 0, 0, FI_TEXTURE | FI_TARGET, 0xFF0000, 0xFF00, 0xFF, 0xFF000000 },
    { FMT_R8G8B8, 24, 0, 0, FI_DISPLAY | FI_TARGET, 0xFF0000, 0xFF00, 0xFF, 0 },
    { FMT_R3G3B2, 8, 0, 0, 0, 0xE0, 0x1C, 0x03, 0 },
#if D3D_VER == 8
    { FMT_A8, 8, 0, 0, FI_TEXTURE, 0, 0, 0, 0xFF },
#endif
    { FMT_P8, 8, 0, 0, FI_TEXTURE, 0, 0, 0, 0 },
    { FMT_D16, 16, 16, 0, FI_DEPTH, 0, 0, 0, 0 },
    { FMT_D16_LOCKABLE, 16, 16, 0, FI_DEPTH | FI_LOCKABLE, 0, 0, 0, 0 },
    { FMT_D32, 32, 32, 0, FI_DEPTH, 0, 0, 0, 0 },
    { FMT_D24X8, 32, 24, 0, FI_DEPTH, 0, 0, 0, 0 },
    { FMT_D24S8, 32, 24, 8, FI_DEPTH, 0, 0, 0, 0 },
    { FMT_D15S1, 16, 15, 1, FI_DEPTH, 0, 0, 0, 0 },
};

const struct fmt_info *fmt_find(DWORD fmt)
{
    for (unsigned i = 0; i < sizeof fmts / sizeof fmts[0]; i++)
        if (fmts[i].fmt == fmt)
            return &fmts[i];
    return NULL;
}

DWORD fmt_pitch(DWORD fmt, DWORD w)
{
    const struct fmt_info *f = fmt_find(fmt);
    return f ? (w * f->bpp / 8 + 3) & ~3u : 0;
}

/* -------------------------------------------------------------------- FVF */

#define F_XYZ 0x002
#define F_XYZRHW 0x004
#define F_XYZB1 0x006
#define F_XYZB5 0x00E
#define F_XYZW 0x4002
#define F_POSMASK 0x400E
#define F_NORMAL 0x010
#define F_PSIZE 0x020
#define F_DIFFUSE 0x040
#define F_SPECULAR 0x080
#define F_TEXMASK 0xF00
#define F_LASTBETA_UBYTE4 0x1000
#define F_LASTBETA_COLOR 0x8000

/* floats of texture coordinate set i (D3DFVF_TEXTUREFORMATn) */
static DWORD tex_dims(DWORD fvf, int i)
{
    static const BYTE dims[4] = { 2, 3, 4, 1 };
    return dims[(fvf >> (16 + 2 * i)) & 3];
}

static int tex_count(DWORD fvf) { return (int)((fvf & F_TEXMASK) >> 8); }

void fvf_layout(DWORD fvf, struct fvf_layout *l)
{
    DWORD pos = fvf & 0x00E;
    l->normal = pos == F_XYZ ? 12 : pos == F_XYZRHW ? 16 : pos ? 16 + 2 * (pos - F_XYZB1) : 0;
    if ((fvf & F_POSMASK) == F_XYZW)
        l->normal = 16;
    l->diffuse = l->normal + (fvf & F_NORMAL ? 12 : 0) + (fvf & F_PSIZE ? 4 : 0);
    l->specular = l->diffuse + (fvf & F_DIFFUSE ? 4 : 0);
    l->tex[0] = l->specular + (fvf & F_SPECULAR ? 4 : 0);
    l->ntex = imin(tex_count(fvf), 8);
    for (int i = 0; i < l->ntex; i++)
        l->tex[i + 1] = l->tex[i] + 4 * tex_dims(fvf, i);
}

DWORD fvf_stride(DWORD fvf)
{
    struct fvf_layout l;
    fvf_layout(fvf, &l);
    return l.tex[l.ntex];
}

int decl_size(DWORD type)
{
    static const BYTE sz[17] = { 4, 8, 12, 16, 4, 4, 4, 8, 4, 4, 8, 4, 8, 4, 4, 4, 8 };
    return type < 17 ? sz[type] : 0;
}

static void add(struct dc_decl *d, int type, int usage, int index, int reg, WORD *off)
{
    if (d->n >= DECL_MAX)
        return;
    struct dc_elem *e = &d->e[d->n++];
    e->stream = 0;
    e->type = (BYTE)type;
    e->method = 0;
    e->usage = (BYTE)usage;
    e->index = (BYTE)index;
    e->reg = (BYTE)reg;
    e->offset = *off;
    *off = (WORD)(*off + decl_size((DWORD)type));
}

/* D3D8 input registers for FVF components (D3DVSDE_*) */
int decl_from_fvf(struct dc_decl *d, DWORD fvf)
{
    LONG ref = d->ref;
    memset(d, 0, sizeof *d);
    d->ref = ref;
    WORD off = 0;
    DWORD pos = fvf & F_POSMASK;
    int nb = 0;
    if (pos == F_XYZ) {
        add(d, DT_FLOAT3, DU_POSITION, 0, 0, &off);
    } else if (pos == F_XYZRHW) {
        add(d, DT_FLOAT4, DU_POSITIONT, 0, 0, &off);
    } else if (pos == F_XYZW) {
        add(d, DT_FLOAT4, DU_POSITION, 0, 0, &off);
    } else if (pos >= F_XYZB1 && pos <= F_XYZB5) {
        add(d, DT_FLOAT3, DU_POSITION, 0, 0, &off);
        nb = (int)(pos - F_XYZB1) / 2 + 1;
        int last = (fvf & (F_LASTBETA_UBYTE4 | F_LASTBETA_COLOR)) ? 1 : 0;
        int w = nb - last;
        if (w > 0)
            add(d, DT_FLOAT1 + w - 1, DU_BLENDWEIGHT, 0, 1, &off);
        if (last)
            add(d, (fvf & F_LASTBETA_UBYTE4) ? DT_UBYTE4 : DT_D3DCOLOR, DU_BLENDINDICES, 0, 2, &off);
    } else if (pos) {
        return 0;
    }
    if (fvf & F_NORMAL)
        add(d, DT_FLOAT3, DU_NORMAL, 0, 3, &off);
    if (fvf & F_PSIZE)
        add(d, DT_FLOAT1, DU_PSIZE, 0, 4, &off);
    if (fvf & F_DIFFUSE)
        add(d, DT_D3DCOLOR, DU_COLOR, 0, 5, &off);
    if (fvf & F_SPECULAR)
        add(d, DT_D3DCOLOR, DU_COLOR, 1, 6, &off);
    for (int i = 0; i < tex_count(fvf) && i < 8; i++)
        add(d, DT_FLOAT1 + (int)tex_dims(fvf, i) - 1, DU_TEXCOORD, i, 7 + i, &off);
    d->fvf = fvf;
    d->fvf_mask = fvf;
    d->size = off;
    return 1;
}

/* Is the declaration an FVF in one stream? Then fixed function can hand
 * the vertices to the back end as they are. */
void decl_finish(struct dc_decl *d)
{
    DWORD fvf = 0, mask = 0;
    int ok = 1, ntex = 0, dims[8] = { 0 };
    WORD off = 0;
    int pos_t = -1;
    for (int i = 0; i < d->n; i++) {
        const struct dc_elem *e = &d->e[i];
        if (e->stream != 0 || e->offset != off)
            ok = 0;
        off = (WORD)(e->offset + decl_size(e->type));
        switch (e->usage) {
        case DU_POSITION:
            if (e->index == 0) {
                if (e->type != DT_FLOAT3 || i != 0)
                    ok = 0;
                mask |= F_XYZ;
                pos_t = 0;
            }
            break;
        case DU_POSITIONT:
            if (e->type != DT_FLOAT4 || i != 0)
                ok = 0;
            mask |= F_XYZRHW;
            pos_t = 1;
            break;
        case DU_BLENDWEIGHT:
            if (e->type > DT_FLOAT4 || pos_t != 0)
                ok = 0;
            else
                mask = (mask & ~(DWORD)F_POSMASK) | (F_XYZB1 + 2 * e->type);
            break;
        case DU_NORMAL:
            if (e->type != DT_FLOAT3)
                ok = 0;
            mask |= F_NORMAL;
            break;
        case DU_PSIZE:
            if (e->type != DT_FLOAT1)
                ok = 0;
            mask |= F_PSIZE;
            break;
        case DU_COLOR:
            if (e->type != DT_D3DCOLOR)
                ok = 0;
            mask |= e->index == 0 ? F_DIFFUSE : F_SPECULAR;
            break;
        case DU_TEXCOORD:
            if (e->type > DT_FLOAT4 || e->index != ntex)
                ok = 0;
            if (e->index < 8) {
                dims[e->index] = e->type + 1;
                if (e->index + 1 > ntex)
                    ntex = e->index + 1;
            }
            break;
        default:
            ok = 0;
        }
    }
    static const BYTE format[DT_UNUSED + 1] = { [1] = 3, [3] = 1, [4] = 2 };   /* of a number of floats */
    fvf = mask | (DWORD)ntex << 8;
    for (int i = 0; i < ntex; i++)
        fvf |= (DWORD)format[dims[i]] << (16 + 2 * i);
    d->fvf_mask = fvf;
    /* the order of an FVF: position, weights, normal, psize, diffuse, specular, textures */
    if (ok) {
        struct dc_decl t;
        t.ref = 0;
        if (!decl_from_fvf(&t, fvf) || t.n != d->n)
            ok = 0;
        for (int i = 0; ok && i < d->n; i++)
            if (t.e[i].type != d->e[i].type || t.e[i].usage != d->e[i].usage || t.e[i].index != d->e[i].index ||
                t.e[i].offset != d->e[i].offset)
                ok = 0;
    }
    d->fvf = ok ? fvf : 0;
    d->size = off;
}

static float half_to_float(WORD h)
{
    DWORD s = (DWORD)(h >> 15) << 31, e = (h >> 10) & 31, m = h & 1023;
    union { DWORD u; float f; } r;
    if (!e) {
        if (!m) {
            r.u = s;
            return r.f;
        }
        float v = (float)m / 1024.0f / 16384.0f;
        return s ? -v : v;
    }
    if (e == 31)
        r.u = s | 0x7F800000 | (m << 13);
    else
        r.u = s | ((e + 112) << 23) | (m << 13);
    return r.f;
}

void decl_read(const struct dc_elem *e, const BYTE *p, float *o)
{
    o[0] = o[1] = o[2] = 0;
    o[3] = 1;
    switch (e->type) {
    case DT_FLOAT4: o[3] = ((const float *)p)[3]; /* fall through */
    case DT_FLOAT3: o[2] = ((const float *)p)[2]; /* fall through */
    case DT_FLOAT2: o[1] = ((const float *)p)[1]; /* fall through */
    case DT_FLOAT1: o[0] = ((const float *)p)[0]; break;
    case DT_D3DCOLOR: {
        DWORD c = *(const DWORD *)p;
        o[0] = (float)((c >> 16) & 255) / 255.0f;
        o[1] = (float)((c >> 8) & 255) / 255.0f;
        o[2] = (float)(c & 255) / 255.0f;
        o[3] = (float)(c >> 24) / 255.0f;
        break;
    }
    case DT_UBYTE4:
        for (int i = 0; i < 4; i++)
            o[i] = p[i];
        break;
    case DT_UBYTE4N:
        for (int i = 0; i < 4; i++)
            o[i] = p[i] / 255.0f;
        break;
    case DT_SHORT4: o[2] = ((const short *)p)[2]; o[3] = ((const short *)p)[3]; /* fall through */
    case DT_SHORT2: o[0] = ((const short *)p)[0]; o[1] = ((const short *)p)[1]; break;
    case DT_SHORT4N: o[2] = ((const short *)p)[2] / 32767.0f; o[3] = ((const short *)p)[3] / 32767.0f; /* fall through */
    case DT_SHORT2N: o[0] = ((const short *)p)[0] / 32767.0f; o[1] = ((const short *)p)[1] / 32767.0f; break;
    case DT_USHORT4N: o[2] = ((const WORD *)p)[2] / 65535.0f; o[3] = ((const WORD *)p)[3] / 65535.0f; /* fall through */
    case DT_USHORT2N: o[0] = ((const WORD *)p)[0] / 65535.0f; o[1] = ((const WORD *)p)[1] / 65535.0f; break;
    case DT_UDEC3: {
        DWORD v = *(const DWORD *)p;
        o[0] = (float)(v & 1023);
        o[1] = (float)((v >> 10) & 1023);
        o[2] = (float)((v >> 20) & 1023);
        break;
    }
    case DT_DEC3N: {
        DWORD v = *(const DWORD *)p;
        for (int i = 0; i < 3; i++) {
            int x = (int)((v >> (10 * i)) & 1023);
            if (x & 512)
                x -= 1024;
            o[i] = (float)x / 511.0f;
        }
        break;
    }
    case DT_FLOAT16_4: o[2] = half_to_float(((const WORD *)p)[2]); o[3] = half_to_float(((const WORD *)p)[3]); /* fall through */
    case DT_FLOAT16_2: o[0] = half_to_float(((const WORD *)p)[0]); o[1] = half_to_float(((const WORD *)p)[1]); break;
    }
}
