/* OPENGL32.DLL: the characters of a font as display lists
 * (docs/cleanroom/opengl.md "Fonts").
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "opengl32.h"
#include <GL/gl.h>

/* a black and white bitmap, 4 bytes for every 32 pixels of a row, the
 * lowest row first: what glBitmap takes as it is */
struct paper {
    HDC dc;
    HBITMAP bm;
    u8 *bits;
    int w, h, pitch;
};

static int paper_new(struct paper *p, HDC like, int w, int h)
{
    struct {
        BITMAPINFOHEADER h;
        RGBQUAD c[2];
    } i = { .h = { .biSize = sizeof i.h, .biWidth = (w + 31) & ~31, .biHeight = h, .biPlanes = 1, .biBitCount = 1 }, .c = { { 0, 0, 0, 0 }, { 255, 255, 255, 0 } } };
    memset(p, 0, sizeof *p);
    p->w = i.h.biWidth;
    p->h = h;
    p->pitch = p->w / 8;
    p->dc = CreateCompatibleDC(like);
    p->bm = p->dc ? CreateDIBSection(p->dc, (BITMAPINFO *)&i, DIB_RGB_COLORS, (void **)&p->bits, NULL, 0) : NULL;
    if (!p->bm)
        return 0;
    SelectObject(p->dc, p->bm);
    SelectObject(p->dc, GetCurrentObject(like, OBJ_FONT));
    SetTextColor(p->dc, RGB(255, 255, 255));
    SetBkColor(p->dc, RGB(0, 0, 0));
    SetBkMode(p->dc, TRANSPARENT);
    SetTextAlign(p->dc, TA_BASELINE | TA_LEFT);
    return 1;
}

static void paper_free(struct paper *p)
{
    if (p->dc)
        DeleteDC(p->dc);
    if (p->bm)
        DeleteObject(p->bm);
}

/* the rectangle of whole bytes with pixels in it; 0: all is empty */
static int inked(const struct paper *p, RECT *r)
{
    rc_set(r, p->pitch, p->h, 0, 0);
    for (int y = 0; y < p->h; y++)
        for (int x = 0; x < p->pitch; x++)
            if (p->bits[y * p->pitch + x]) {
                r->left = imin(r->left, x);
                r->right = imax(r->right, x + 1);
                r->top = imin(r->top, y);
                r->bottom = y + 1;
            }
    return !rc_empty(r);
}

static BOOL bitmaps(HDC dc, DWORD first, DWORD n, DWORD base, BOOL wide)
{
    static const GLenum unpack[] = { GL_UNPACK_SWAP_BYTES, GL_UNPACK_LSB_FIRST, GL_UNPACK_ROW_LENGTH, GL_UNPACK_SKIP_ROWS, GL_UNPACK_SKIP_PIXELS,
                                     GL_UNPACK_ALIGNMENT };
    enum { UNPACK = sizeof unpack / sizeof *unpack };
    GLint was[UNPACK];
    TEXTMETRICA tm;
    struct paper p;
    if (!GetObjectType(dc) || !wglGetCurrentContext())
        return fail(ERROR_INVALID_HANDLE);
    if (!GetTextMetricsA(dc, &tm))
        return FALSE;
    /* a character may reach out of its cell, by its height at most */
    int side = tm.tmHeight, up = tm.tmHeight, ok = 1;
    if (!paper_new(&p, dc, tm.tmMaxCharWidth + 2 * side, 3 * up)) {
        paper_free(&p);
        return fail(ERROR_NOT_ENOUGH_MEMORY);
    }
    for (int i = 0; i < UNPACK; i++) {
        glGetIntegerv(unpack[i], &was[i]);
        glPixelStorei(unpack[i], i == UNPACK - 1 ? 1 : 0);
    }
    const int line = up + tm.tmAscent;  /* the baseline, from the top */
    for (DWORD i = 0; ok && i < n; i++) {
        WCHAR w = (WCHAR)(first + i);
        char c = (char)(first + i);
        INT step = 0;
        RECT r;
        ok = wide ? GetCharWidth32W(p.dc, w, w, &step) : GetCharWidth32A(p.dc, (u8)c, (u8)c, &step);
        GdiFlush();
        memset(p.bits, 0, (unsigned)(p.pitch * p.h));
        ok = ok && (wide ? TextOutW(p.dc, side, line, &w, 1) : TextOutA(p.dc, side, line, &c, 1));
        GdiFlush();
        if (!ok)
            break;
        glNewList(base + i, GL_COMPILE);
        if (inked(&p, &r)) {
            int wb = r.right - r.left, h = r.bottom - r.top;
            for (int y = 0; y < h; y++) /* the rows close together, at the beginning */
                memmove(p.bits + y * wb, p.bits + (r.top + y) * p.pitch + r.left, (unsigned)wb);
            glBitmap(wb * 8, h, (GLfloat)(side - r.left * 8), (GLfloat)(p.h - line - r.top), (GLfloat)step, 0, p.bits);
        } else
            glBitmap(0, 0, 0, 0, (GLfloat)step, 0, NULL);
        glEndList();
    }
    for (int i = 0; i < UNPACK; i++)
        glPixelStorei(unpack[i], was[i]);
    paper_free(&p);
    return ok;
}

EXPORT BOOL WINAPI wglUseFontBitmapsA(HDC dc, DWORD first, DWORD n, DWORD base) { return bitmaps(dc, first, n, base, FALSE); }
EXPORT BOOL WINAPI wglUseFontBitmapsW(HDC dc, DWORD first, DWORD n, DWORD base) { return bitmaps(dc, first, n, base, TRUE); }

/* Solid characters need polygons cut into triangles, which nothing here
 * does yet: a program is told so, and the log. */
static BOOL outlines(void)
{
    dbgout("opengl: wglUseFontOutlines is not there yet\n");
    return fail(ERROR_CALL_NOT_IMPLEMENTED);
}
EXPORT BOOL WINAPI wglUseFontOutlinesA(HDC dc, DWORD first, DWORD n, DWORD base, FLOAT dev, FLOAT ext, int f, LPGLYPHMETRICSFLOAT m) { return outlines(); }
EXPORT BOOL WINAPI wglUseFontOutlinesW(HDC dc, DWORD first, DWORD n, DWORD base, FLOAT dev, FLOAT ext, int f, LPGLYPHMETRICSFLOAT m) { return outlines(); }
