/* 3D sound: IDirectSound3DBuffer, IDirectSound3DListener and what a place
 * in space makes of a buffer's two sides. Deferred settings are Windows 98
 * SE's (docs/directx/dsound.md).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "ds.h"

static float fsqrt(float x)
{
    float r;
    __asm__("fsqrt" : "=t"(r) : "0"(x));
    return r;
}

/* Distance and direction to gains: beyond the minimum distance the gain falls
 * as 1 / (1 + rolloff * (distance / min - 1)), up to the maximum distance;
 * the side the sound is on (along the listener's right axis) takes the
 * other channel down. The numbers are those heard from Windows 98 SE
 * (docs/testing/sound.md "3D levels"): its mixer plays a 3D sound at 0.57 of
 * a plain one's level and takes the far side down more steeply than
 * a card's driver. No Doppler, cones or HRTF yet. */
static void gains_3d(struct dsbuf *b)
{
    const DS3DBUFFER *s = &b->p3d;
    const DS3DLISTENER *l = &b->dev->lis;
    if (s->dwMode == DS3DMODE_DISABLE) {
        b->g3l = b->g3r = 32768;
        return;
    }
    float x = s->vPosition.x, y = s->vPosition.y, z = s->vPosition.z;
    if (s->dwMode != DS3DMODE_HEADRELATIVE) {
        x -= l->vPosition.x;
        y -= l->vPosition.y;
        z -= l->vPosition.z;
    }
    float dist = fsqrt(x * x + y * y + z * z) * (l->flDistanceFactor > 0 ? l->flDistanceFactor : 1);
    float mn = s->flMinDistance > 0 ? s->flMinDistance : 1, mx = s->flMaxDistance;
    if (dist > mx)
        dist = mx;
    float g = 1;
    if (dist > mn)
        g = 1 / (1 + l->flRolloffFactor * (dist / mn - 1));
    /* the listener's right: top x front */
    const D3DVECTOR *f = &l->vOrientFront, *t = &l->vOrientTop;
    float rx = t->y * f->z - t->z * f->y, ry = t->z * f->x - t->x * f->z, rz = t->x * f->y - t->y * f->x;
    float rl = fsqrt(rx * rx + ry * ry + rz * rz), len = fsqrt(x * x + y * y + z * z);
    float side = 0;
    if (s->dwMode == DS3DMODE_HEADRELATIVE)
        side = len > 0 ? x / len : 0;
    else if (rl > 0 && len > 0)
        side = (x * rx + y * ry + z * rz) / (rl * len);
    float other = side > 0 ? 1 - side : 1 + side;
    if (other < 0)
        other = 0;
    if (!b->hw) {
        other *= fsqrt(other);
        g *= 0.57f;
    }
    float gl = side > 0 ? other : 1, gr = side < 0 ? other : 1;
    b->g3l = (s32)(g * gl * 32768);
    b->g3r = (s32)(g * gr * 32768);
}
void buf_3d(struct dsbuf *b)
{
    gains_3d(b);
    if (b->hw && b->playing)
        hw_volume(b);
}

/* ------------------------------------------------- IDirectSound3DBuffer */

BUF_UNKNOWN(t, BUF3D, 0)

/* A setting is heard at once with DS3D_IMMEDIATE. With DS3D_DEFERRED it
 * waits in the second copy, and the getters go on giving the old one. It
 * waits until CommitDeferredSettings even if the same setting is made at
 * once in between (Windows 98 SE). */
#define B3 (&BUF3D(self)->p3d)
#define APPLY_OK(a) ((a) == DS3D_IMMEDIATE || (a) == DS3D_DEFERRED)
/* a buffer's setting: `field = value` in the copy that `a` names */
#define SET3(a, bit, assign) \
    do { \
        LOCKED; \
        struct dsbuf *b_ = BUF3D(self); \
        DS3DBUFFER *p_ = (a) == DS3D_DEFERRED ? &b_->d3d : &b_->p3d; \
        assign; \
        if ((a) == DS3D_DEFERRED) \
            b_->dset |= (bit); \
        else \
            buf_3d(b_); \
        return DS_OK; \
    } while (0)
/* a method that gives one value; one that takes one, or a vector */
#define GET(fn, T, value) \
    static HRESULT WINAPI fn(void *self, T *v) { if (!v) return DSERR_INVALIDPARAM; *v = (value); return DS_OK; }
#define SETVAL(fn, T, ok, set, bit, field) \
    static HRESULT WINAPI fn(void *self, T v, DWORD a) \
    { \
        if (!(ok) || !APPLY_OK(a)) \
            return DSERR_INVALIDPARAM; \
        set(a, bit, p_->field = v); \
    }
#define SETVEC(fn, set, bit, field) \
    static HRESULT WINAPI fn(void *self, D3DVALUE x, D3DVALUE y, D3DVALUE z, DWORD a) \
    { \
        if (!APPLY_OK(a)) \
            return DSERR_INVALIDPARAM; \
        set(a, bit, set_vec(&p_->field, x, y, z)); \
    }
static void set_vec(D3DVECTOR *v, D3DVALUE x, D3DVALUE y, D3DVALUE z) { v->x = x; v->y = y; v->z = z; }

/* the settings that waited are heard from now on */
static void commit_buf(struct dsbuf *b)
{
    const DS3DBUFFER *n = &b->d3d;
    DS3DBUFFER *p = &b->p3d;
    u32 set = b->dset;
    if (set & D3_CONE) {
        p->dwInsideConeAngle = n->dwInsideConeAngle;
        p->dwOutsideConeAngle = n->dwOutsideConeAngle;
    }
    if (set & D3_CONEOR)
        p->vConeOrientation = n->vConeOrientation;
    if (set & D3_CONEVOL)
        p->lConeOutsideVolume = n->lConeOutsideVolume;
    if (set & D3_MAX)
        p->flMaxDistance = n->flMaxDistance;
    if (set & D3_MIN)
        p->flMinDistance = n->flMinDistance;
    if (set & D3_MODE)
        p->dwMode = n->dwMode;
    if (set & D3_POS)
        p->vPosition = n->vPosition;
    if (set & D3_VEL)
        p->vVelocity = n->vVelocity;
    b->dset = 0;
}

static HRESULT WINAPI t_getall(void *self, LPDS3DBUFFER p)
{
    if (!p || p->dwSize < sizeof *p)
        return DSERR_INVALIDPARAM;
    *p = *B3;
    return DS_OK;
}
static HRESULT WINAPI t_getcone(void *self, LPDWORD i, LPDWORD o)
{
    if (i) *i = B3->dwInsideConeAngle;
    if (o) *o = B3->dwOutsideConeAngle;
    return DS_OK;
}
GET(t_getconeor, D3DVECTOR, B3->vConeOrientation)
GET(t_getconevol, LONG, B3->lConeOutsideVolume)
GET(t_getmax, D3DVALUE, B3->flMaxDistance)
GET(t_getmin, D3DVALUE, B3->flMinDistance)
GET(t_getmode, DWORD, B3->dwMode)
GET(t_getpos, D3DVECTOR, B3->vPosition)
GET(t_getvel, D3DVECTOR, B3->vVelocity)
static HRESULT WINAPI t_setall(void *self, LPCDS3DBUFFER p, DWORD a)
{
    if (!p || p->dwSize < sizeof *p || !APPLY_OK(a))
        return DSERR_INVALIDPARAM;
    SET3(a, D3_ALL, (*p_ = *p, p_->dwSize = sizeof *p));
}
static HRESULT WINAPI t_setcone(void *self, DWORD i, DWORD o, DWORD a)
{
    if (i > 360 || o > 360 || !APPLY_OK(a))
        return DSERR_INVALIDPARAM;
    SET3(a, D3_CONE, (p_->dwInsideConeAngle = i, p_->dwOutsideConeAngle = o));
}
SETVEC(t_setconeor, SET3, D3_CONEOR, vConeOrientation)
SETVAL(t_setconevol, LONG, v <= 0 && v >= DSBVOLUME_MIN, SET3, D3_CONEVOL, lConeOutsideVolume)
SETVAL(t_setmax, D3DVALUE, !(v <= 0), SET3, D3_MAX, flMaxDistance)
SETVAL(t_setmin, D3DVALUE, !(v <= 0), SET3, D3_MIN, flMinDistance)
SETVAL(t_setmode, DWORD, v <= DS3DMODE_DISABLE, SET3, D3_MODE, dwMode)
SETVEC(t_setpos, SET3, D3_POS, vPosition)
SETVEC(t_setvel, SET3, D3_VEL, vVelocity)

const void *const b3d_vt[] = {
    t_qi, t_addref, t_release, t_getall, t_getcone, t_getconeor, t_getconevol, t_getmax, t_getmin,
    t_getmode, t_getpos, t_getvel, t_setall, t_setcone, t_setconeor, t_setconevol, t_setmax, t_setmin,
    t_setmode, t_setpos, t_setvel,
};

/* ----------------------------------------------- IDirectSound3DListener */

#define LIS (&BUF3D(self)->dev->lis)
static void relisten(struct dsdev *d)
{
    for (struct dsbuf *b = d->bufs; b; b = b->next)
        if (!b->primary && (b->flags & DSBCAPS_CTRL3D))
            buf_3d(b);
}
/* a listener's setting, as SET3 */
#define SETL(a, bit, assign) \
    do { \
        LOCKED; \
        struct dsdev *d_ = BUF3D(self)->dev; \
        DS3DLISTENER *p_ = (a) == DS3D_DEFERRED ? &d_->dlis : &d_->lis; \
        assign; \
        if ((a) == DS3D_DEFERRED) \
            d_->dset |= (bit); \
        else \
            relisten(d_); \
        return DS_OK; \
    } while (0)
static HRESULT WINAPI l_getall(void *self, LPDS3DLISTENER p)
{
    if (!p || p->dwSize < sizeof *p)
        return DSERR_INVALIDPARAM;
    *p = *LIS;
    return DS_OK;
}
GET(l_getdist, D3DVALUE, LIS->flDistanceFactor)
GET(l_getdop, D3DVALUE, LIS->flDopplerFactor)
static HRESULT WINAPI l_getor(void *self, LPD3DVECTOR f, LPD3DVECTOR t)
{
    if (!f || !t)
        return DSERR_INVALIDPARAM;
    *f = LIS->vOrientFront;
    *t = LIS->vOrientTop;
    return DS_OK;
}
GET(l_getpos, D3DVECTOR, LIS->vPosition)
GET(l_getroll, D3DVALUE, LIS->flRolloffFactor)
GET(l_getvel, D3DVECTOR, LIS->vVelocity)
static HRESULT WINAPI l_setall(void *self, LPCDS3DLISTENER p, DWORD a)
{
    if (!p || p->dwSize < sizeof *p || !APPLY_OK(a))
        return DSERR_INVALIDPARAM;
    SETL(a, DL_ALL, (*p_ = *p, p_->dwSize = sizeof *p));
}
SETVAL(l_setdist, D3DVALUE, !(v <= 0), SETL, DL_DIST, flDistanceFactor)
SETVAL(l_setdop, D3DVALUE, !(v < 0 || v > 10), SETL, DL_DOP, flDopplerFactor)
/* The front and top vectors must be numbers, not zero and not parallel. */
static HRESULT WINAPI l_setor(void *self, D3DVALUE xf, D3DVALUE yf, D3DVALUE zf, D3DVALUE xt, D3DVALUE yt, D3DVALUE zt, DWORD a)
{
    if (xf != xf || yf != yf || zf != zf || xt != xt || yt != yt || zt != zt || !APPLY_OK(a))
        return DSERR_INVALIDPARAM;
    D3DVALUE cx = yf * zt - zf * yt, cy = zf * xt - xf * zt, cz = xf * yt - yf * xt;
    if (cx == 0 && cy == 0 && cz == 0)  /* a zero vector also gives a zero cross product */
        return DSERR_INVALIDPARAM;
    SETL(a, DL_OR, (set_vec(&p_->vOrientFront, xf, yf, zf), set_vec(&p_->vOrientTop, xt, yt, zt)));
}
SETVEC(l_setpos, SETL, DL_POS, vPosition)
SETVAL(l_setroll, D3DVALUE, !(v < 0 || v > 10), SETL, DL_ROLL, flRolloffFactor)
SETVEC(l_setvel, SETL, DL_VEL, vVelocity)

/* what waits on the listener and on every buffer of its object, at one time */
static HRESULT WINAPI l_commit(void *self)
{
    LOCKED;
    struct dsdev *d = BUF3D(self)->dev;
    const DS3DLISTENER *n = &d->dlis;
    DS3DLISTENER *p = &d->lis;
    u32 set = d->dset;
    if (set & DL_DIST)
        p->flDistanceFactor = n->flDistanceFactor;
    if (set & DL_DOP)
        p->flDopplerFactor = n->flDopplerFactor;
    if (set & DL_OR) {
        p->vOrientFront = n->vOrientFront;
        p->vOrientTop = n->vOrientTop;
    }
    if (set & DL_POS)
        p->vPosition = n->vPosition;
    if (set & DL_ROLL)
        p->flRolloffFactor = n->flRolloffFactor;
    if (set & DL_VEL)
        p->vVelocity = n->vVelocity;
    d->dset = 0;
    for (struct dsbuf *b = d->bufs; b; b = b->next) {
        u32 waits = b->dset;
        commit_buf(b);
        if (!b->primary && (b->flags & DSBCAPS_CTRL3D) && (set || waits))
            buf_3d(b);
    }
    return DS_OK;
}

const void *const lis_vt[] = {
    t_qi, t_addref, t_release, l_getall, l_getdist, l_getdop, l_getor, l_getpos, l_getroll, l_getvel,
    l_setall, l_setdist, l_setdop, l_setor, l_setpos, l_setroll, l_setvel, l_commit,
};
