/* D3D8/9 software cursor. Only Present on the device draws it.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "d3dc.h"

HRESULT dc_set_cursor(struct dc_dev *d, UINT x, UINT y, const struct dc_res *image)
{
    if (!image || image->fmt != FMT_A8R8G8B8 || (image->w & (image->w - 1)) || (image->h & (image->h - 1)))
        return DC_INVALIDCALL;
    struct be_mode m;                   /* no larger than the screen */
    if (d->params.windowed ? be_desktop(&m) && (image->w > m.w || image->h > m.h)
                           : image->w > d->params.w || image->h > d->params.h)
        return DC_INVALIDCALL;
    DWORD *pixels = mem_alloc(image->w * image->h * sizeof *pixels);
    if (!pixels)
        return DC_OUTOFMEMORY;
    void *bits;
    int pitch;
    if (FAILED(be_lock(image->surf, NULL, 1, &bits, &pitch))) {
        mem_free(pixels);
        return DC_INVALIDCALL;
    }
    struct dc_cursor *c = &d->cursor;
    for (DWORD j = 0; j < image->h; j++)
        memcpy(&pixels[j * image->w], (BYTE *)bits + j * (DWORD)pitch, image->w * sizeof *pixels);
    be_unlock(image->surf);
    mem_free(c->pixels);
    c->pixels = pixels;
    c->w = (int)image->w;
    c->h = (int)image->h;
    c->hot_x = (int)x;
    c->hot_y = (int)y;
    return DC_OK;
}

void dc_move_cursor(struct dc_dev *d, int x, int y)
{
    d->cursor.x = x;
    d->cursor.y = y;
}

/* it stays hidden until it has an image */
BOOL dc_show_cursor(struct dc_dev *d, BOOL show)
{
    BOOL previous = d->cursor.visible;
    d->cursor.visible = show && d->cursor.pixels;
    return previous;
}

HRESULT dc_present(struct dc_dev *d, const RECT *src, const RECT *dst, HWND w)
{
    const struct dc_cursor *c = &d->cursor;
    if (c->visible)
        be_draw_cursor(be_backbuffer(d->be, 0), c->pixels, c->w, c->h, c->x - c->hot_x, c->y - c->hot_y);
    return be_present(d->be, src, dst, w);
}
