/* D3D8/D3D9 core: the palettes of SetPaletteEntries.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "core.h"

/* Keep the original range of readable indices, but allocate only pages
 * that receive writes. A sparse palette number need not cost several MiB. */
#define PALETTE_LIMIT 4096
#define PALETTES_PER_PAGE 16
typedef PALETTEENTRY palette_entries[256];
struct dc_palettes {
    UINT count;
    palette_entries *pages[PALETTE_LIMIT / PALETTES_PER_PAGE];
};

static int has_palette(const struct dc_dev *d, UINT n)
{
    return d->palettes && n < PALETTE_LIMIT && n < d->palettes->count;
}

HRESULT dc_set_palette_entries(struct dc_dev *d, UINT n, const PALETTEENTRY *entries)
{
    if (!entries || n >= PALETTE_LIMIT)
        return DC_INVALIDCALL;
    if (!d->palettes)
        d->palettes = mem_alloc(sizeof *d->palettes);
    struct dc_palettes *p = d->palettes;
    if (!p)
        return DC_INVALIDCALL;
    UINT page = n / PALETTES_PER_PAGE;
    if (!p->pages[page]) {
        p->pages[page] = mem_alloc(sizeof(palette_entries) * PALETTES_PER_PAGE);
        if (!p->pages[page])
            return DC_INVALIDCALL;
    }
    memcpy(p->pages[page][n % PALETTES_PER_PAGE], entries, sizeof(palette_entries));
    if (n >= p->count)
        p->count = n + PALETTES_PER_PAGE;
    return DC_OK;
}

HRESULT dc_get_palette_entries(const struct dc_dev *d, UINT n, PALETTEENTRY *entries)
{
    if (!entries || !has_palette(d, n))
        return DC_INVALIDCALL;
    const palette_entries *page = d->palettes->pages[n / PALETTES_PER_PAGE];
    if (page)
        memcpy(entries, page[n % PALETTES_PER_PAGE], sizeof *page);
    else
        memset(entries, 0, sizeof *page);
    return DC_OK;
}

HRESULT dc_set_palette(struct dc_dev *d, UINT n)
{
    if (!has_palette(d, n))
        return DC_INVALIDCALL;
    target(d)->palette = n;
    if (d->recording)
        d->recording->m.palette = 1;
    return DC_OK;
}

void dc_free_palettes(struct dc_dev *d)
{
    if (!d->palettes)
        return;
    for (UINT i = 0; i < PALETTE_LIMIT / PALETTES_PER_PAGE; i++)
        mem_free(d->palettes->pages[i]);
    mem_free(d->palettes);
}
