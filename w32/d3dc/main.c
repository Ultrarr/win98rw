/* D3D8/D3D9 core: the DLL, results for the program, and the life of a device.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "core.h"
#include "vs.h"

int dc_trace;

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID r)
{
    if (reason == DLL_PROCESS_ATTACH) {
        char v[8];
        if (GetEnvironmentVariableA("W98RW_D3DTRACE", v, sizeof v) && v[0] == '1')
            dc_trace = 1;
#ifdef __i686__
        /* the system says so if it keeps the registers; W98RW_D3DCPU names an older processor (D3DIM) */
        if (IsProcessorFeaturePresent(PF_XMMI_INSTRUCTIONS_AVAILABLE) &&
            (!GetEnvironmentVariableA("W98RW_D3DCPU", v, sizeof v) || v[0] == 'a'))
            vs_loops = &vs_sse;
#endif
    }
    return TRUE;
}

HRESULT dc_result(const char *method, HRESULT hr)
{
    if (SUCCEEDED(hr))
        return DC_OK;
    DCTRACE("%s failed (%x)\n", method, (unsigned)hr);
    return hr;
}

HRESULT dc_create_result(HRESULT hr)
{
    return hr == DC_OUTOFMEMORY || hr == DC_OUTOFVIDEOMEMORY ? hr : DC_NOTAVAILABLE;
}

HRESULT dc_draw_result(const char *method, HRESULT hr)
{
    hr = dc_result(method, hr);
    if (hr == DC_OK || hr == DC_OUTOFMEMORY)
        return hr;
    return DC_INVALIDCALL;
}

HRESULT dc_init(struct dc_dev *d, const struct be_params *p, int ver, const struct dc_ops *ops)
{
    memset(d, 0, sizeof *d);
    d->ver = ver;
    d->ops = ops;
    d->params = *p;
    d->next_block = 1;
    HRESULT hr = be_open(&d->be, p);
    if (FAILED(hr))
        return hr;
    dc_defaults(d);
    return DC_OK;
}

void dc_free(struct dc_dev *d)
{
    while (d->blocks) {
        struct dc_block *b = d->blocks;
        d->blocks = b->next;
        dc_block_free(d, b);
    }
    dc_block_free(d, d->recording);
    dc_release_all(d);
    dc_free_palettes(d);
    be_close(d->be);
    mem_free(d->run);
    mem_free(d->cursor.pixels);
    mem_free(d->idx);
    mem_free(d->conv);
    mem_free(d->tl);
    mem_free(d->tlidx);
    mem_free(d->codes);
    mem_free(d->raw);
}
