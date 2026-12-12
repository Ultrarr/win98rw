/* D3D8/9 software cursor. Only Present on the device draws it.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "d3dc.h"

HRESULT dc_set_cursor(struct dc_dev *d, UINT x, UINT y, const struct dc_res *image)
{
    if (!image || image->fmt != FMT_A8R8G8B8 || image->w > DC_CURSOR_SIZE || image->h > DC_CURSOR_SIZE)
        return DC_INVALIDCALL;
    void *bits;
    int pitch;
    if (FAILED(be_lock(image->surf, NULL, 1, &bits, &pitch)))
        return DC_INVALIDCALL;
    struct dc_cursor *c = &d->cursor;
    for (DWORD j = 0; j < image->h; j++)
        memcpy(&c->pixels[j * image->w], (BYTE *)bits + j * (DWORD)pitch, image->w * sizeof *c->pixels);
    be_unlock(image->surf);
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

BOOL dc_show_cursor(struct dc_dev *d, BOOL show)
{
    BOOL previous = d->cursor.visible;
    d->cursor.visible = show != 0;
    return previous;
}

HRESULT dc_present(struct dc_dev *d, const RECT *src, const RECT *dst, HWND w)
{
    const struct dc_cursor *c = &d->cursor;
    if (c->visible && c->w && c->h)
        be_draw_cursor(be_backbuffer(d->be), c->pixels, c->w, c->h, c->x - c->hot_x, c->y - c->hot_y);
    return be_present(d->be, src, dst, w);
}
