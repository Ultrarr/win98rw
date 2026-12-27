/* Software rasterizer: cube maps.
 *
 * A cube map is six textures that share an edge length: the first face's
 * surface has the other five and its own smaller levels attached, each of
 * the others has its levels. They are converted one by one as any texture
 * is (tex.c). tri.c cuts a span where it goes from one face to the next,
 * so the pixel loops see one ordinary texture at a time.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "rast.h"

static LPDDRAWI_DDRAWSURFACE_LCL face_of(LPDDRAWI_DDRAWSURFACE_LCL root, int face)
{
    DWORD want = DDSCAPS2_CUBEMAP_POSITIVEX << face;
    if (root->lpSurfMore->ddsCapsEx.dwCaps2 & want)
        return root;
    for (LPATTACHLIST a = root->lpAttachList; a; a = a->lpLink) {
        LPDDRAWI_DDRAWSURFACE_LCL m = a->lpAttached;
        if (m && m->lpGbl->wWidth == root->lpGbl->wWidth && (m->lpSurfMore->ddsCapsEx.dwCaps2 & want))
            return m;
    }
    return NULL;
}

struct swtex *cube_get(struct swsurf *s, int usekey)
{
    if (!s->cube && !(s->cube = mem_alloc(FACES * sizeof *s->cube)))
        return NULL;
    for (int f = 0; f < FACES; f++)
        s->cube[f].used = sw_tick;      /* none makes room for another */
    for (int f = 0; f < FACES; f++) {
        LPDDRAWI_DDRAWSURFACE_LCL l = face_of(s->lcl, f);
        if (!l || !tex_convert(&s->cube[f], l, usekey))
            return NULL;
    }
    return s->cube;
}

void cube_drop(struct swsurf *s)
{
    for (int f = 0; s->cube && f < FACES; f++)
        tex_drop(&s->cube[f]);
    mem_free(s->cube);
    s->cube = NULL;
}

void cube_clamp(struct swctx *c)
{
    for (int st = 0; st < 2; st++) {
        DWORD *t = c->tss[st];
        c->cube_wrap[st][0] = t[D3DTSS_ADDRESSU];
        c->cube_wrap[st][1] = t[D3DTSS_ADDRESSV];
        if (c->cube[st])
            t[D3DTSS_ADDRESSU] = t[D3DTSS_ADDRESSV] = D3DTADDRESS_CLAMP;
    }
}

void cube_unclamp(struct swctx *c)
{
    for (int st = 0; st < 2; st++) {
        c->tss[st][D3DTSS_ADDRESSU] = c->cube_wrap[st][0];
        c->tss[st][D3DTSS_ADDRESSV] = c->cube_wrap[st][1];
    }
    c->cubes = 0;
}
