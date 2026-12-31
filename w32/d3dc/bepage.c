/* The back end of D3D8/D3D9: Present, by a flip, a copy or a conversion to
 * the screen's 16-bit format.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "be7.h"

static HRESULT to_window(struct be *b, IDirectDrawSurface7 *s, const RECT *src, const RECT *dst, HWND w)
{
    RECT cr, d;
    if (!w)
        w = b->p.hwnd ? b->p.hwnd : b->p.focus;
    if (!GetClientRect(w, &cr))
        return DC_INVALIDCALL;
    d = dst ? *dst : cr;
    POINT o = { 0, 0 };
    ClientToScreen(w, &o);
    rc_off(&d, o.x, o.y);
    if (b->clip)
        IDirectDrawClipper_SetHWnd(b->clip, 0, w);
    HRESULT hr = IDirectDrawSurface7_Blt(b->front, &d, s, (RECT *)src, DDBLT_WAIT, NULL);
    return hr == DDERR_SURFACELOST ? DC_DEVICELOST : DC_OK;
}

#ifdef __MMX__
#include <mmintrin.h>
typedef __m64 m64u __attribute__((aligned(1), may_alias));
#endif

/* n pixels from one 16-bit format to the other. The 486 build takes two
 * at a time, the others four. To 5-5-5 green loses its low bit, to 5-6-5 its low
 * bit repeats the high one. Bit 15 of X1R5G5B5 may be set. */
static void to_555(WORD *d, const WORD *s, DWORD n)
{
#ifdef __MMX__
    const __m64 high = _mm_set1_pi16(0x7FE0), blue = _mm_set1_pi16(0x001F);
    for (; n >= 8; n -= 8, s += 8, d += 8) {
        __m64 a = *(const m64u *)s, b = *(const m64u *)(s + 4);
        *(m64u *)d = _mm_or_si64(_mm_and_si64(_mm_srli_pi16(a, 1), high), _mm_and_si64(a, blue));
        *(m64u *)(d + 4) = _mm_or_si64(_mm_and_si64(_mm_srli_pi16(b, 1), high), _mm_and_si64(b, blue));
    }
#else
    for (; n >= 8; n -= 8, s += 8, d += 8) {
        const DWORD *from = (const DWORD *)s;
        DWORD *to = (DWORD *)d;
#define PAIR(i) to[i] = (from[i] >> 1 & 0x7FE07FE0) | (from[i] & 0x001F001F)
        PAIR(0); PAIR(1); PAIR(2); PAIR(3);
#undef PAIR
    }
#endif
    for (; n; n--, s++)
        *d++ = (WORD)((*s >> 1 & 0x7FE0) | (*s & 0x1F));
}

static void to_565(WORD *d, const WORD *s, DWORD n)
{
#ifdef __MMX__
    const __m64 high = _mm_set1_pi16(0x7FE0), low = _mm_set1_pi16(0x7FFF), green = _mm_set1_pi16(0x0020);
    for (; n >= 8; n -= 8, s += 8, d += 8) {
        /* the high fields twice: one bit to the left */
        __m64 a = *(const m64u *)s, b = *(const m64u *)(s + 4);
        *(m64u *)d = _mm_or_si64(_mm_add_pi16(_mm_and_si64(a, low), _mm_and_si64(a, high)),
                                 _mm_and_si64(_mm_srli_pi16(a, 4), green));
        *(m64u *)(d + 4) = _mm_or_si64(_mm_add_pi16(_mm_and_si64(b, low), _mm_and_si64(b, high)),
                                       _mm_and_si64(_mm_srli_pi16(b, 4), green));
    }
#else
    for (; n >= 8; n -= 8, s += 8, d += 8) {
        const DWORD *from = (const DWORD *)s;
        DWORD *to = (DWORD *)d;
#define PAIR(i) to[i] = ((from[i] & 0x7FFF7FFF) + (from[i] & 0x7FE07FE0)) | (from[i] >> 4 & 0x00200020)
        PAIR(0); PAIR(1); PAIR(2); PAIR(3);
#undef PAIR
    }
#endif
    for (; n; n--, s++)
        *d++ = (WORD)(((*s & 0x7FFF) + (*s & 0x7FE0)) | (*s >> 4 & 0x20));
}

/* b->back in the other 16-bit format into the chain's surface to */
static HRESULT convert_page(struct be *b, IDirectDrawSurface7 *to)
{
    BYTE *s, *d;
    int sp, dp;
    HRESULT hr = be_lock(to, NULL, 0, (void **)&d, &dp);
    if (FAILED(hr))
        return hr;
    hr = be_lock(b->back, NULL, 1, (void **)&s, &sp);
    if (FAILED(hr)) {
        be_unlock(to);
        return hr;
    }
    void (*row)(WORD *, const WORD *, DWORD) = b->p.fmt == FMT_R5G6B5 ? to_555 : to_565;
    for (DWORD y = 0; y < b->p.h; y++, s += sp, d += dp)
        row((WORD *)d, (const WORD *)s, b->p.w);
#ifdef __MMX__
    _mm_empty();
#endif
    be_unlock(b->back);
    be_unlock(to);
    return DC_OK;
}

HRESULT be_present(struct be *b, const RECT *src, const RECT *dst, HWND over)
{
    if (!b->dev)
        return DC_DEVICELOST;
    if (b->p.windowed) {
        HRESULT hr = to_window(b, b->back, src, dst, over);
        int n = b->p.backbuffers;
        if (FAILED(hr) || n <= 1)
            return hr;
        /* Each GetBackBuffer index keeps its identity. Move the current
         * target with its index before rotating the underlying surfaces. */
        for (int i = 0; i < n; i++) {
            if (b->rt == be_backbuffer(b, i)) {
                hr = be_target(b, b->queue[i], b->rt_z);
                if (FAILED(hr))
                    return hr;
                break;
            }
        }
        IDirectDrawSurface7 *presented = b->back;
        b->back = b->queue[0];
        for (int i = 1; i < n; i++)
            b->queue[i - 1] = b->queue[i];
        b->queue[n - 1] = presented;
        return DC_OK;
    }
    HRESULT hr;
    if (b->page && !src && !dst && (b->p.copy || b->page_sys)) {
        /* the whole frame would be copied to the screen: convert it there */
        if (!b->p.copy && !b->p.novsync)
            IDirectDraw7_WaitForVerticalBlank(b->dd, DDWAITVB_BLOCKBEGIN, NULL);
        return convert_page(b, b->front);
    }
    if (b->page && FAILED(hr = convert_page(b, b->page)))
        return hr;
    if (b->p.copy || src || dst)
        hr = IDirectDrawSurface7_Blt(b->front, (RECT *)dst, b->page ? b->page : b->back, (RECT *)src, DDBLT_WAIT, NULL);
    else
        hr = IDirectDrawSurface7_Flip(b->front, NULL, DDFLIP_WAIT | (b->p.novsync ? DDFLIP_NOVSYNC : 0));
    if (hr == DDERR_SURFACELOST)
        return DC_DEVICELOST;
    return DC_OK;
}

HRESULT be_present_surface(struct be *b, be_surf *s, const RECT *src, const RECT *dst, HWND w)
{
    if (!b->p.windowed)
        return DC_INVALIDCALL;
    return to_window(b, s, src, dst, w);
}
