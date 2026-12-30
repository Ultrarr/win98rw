/* D3DX9 submits one instruction at a time. Stream errors invalidate the
 * validator. A register error is reported at its source location and
 * fails only this shader, at End. See docs/directx/d3d8.md.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "d3d9i.h"

typedef HRESULT (WINAPI *diagnostic_fn)(const char *, int, DWORD_PTR, DWORD_PTR, const char *, void *);

struct validator {
    const struct validator_vt *vt;
    ULONG refs;
    diagnostic_fn report;
    void *context;
    enum { IDLE, VERSION, BODY, FINISHED, BROKEN } state;
    DWORD version, inputs;
    int errors;
};

struct validator_vt {
    HRESULT (WINAPI *QueryInterface)(struct validator *This, REFIID riid, void **out);
    ULONG (WINAPI *AddRef)(struct validator *This);
    ULONG (WINAPI *Release)(struct validator *This);
    HRESULT (WINAPI *Begin)(struct validator *This, diagnostic_fn callback, void *context, DWORD_PTR arg);
    HRESULT (WINAPI *Instruction)(struct validator *This, const char *file, int line, const DWORD *tokens, UINT n);
    HRESULT (WINAPI *End)(struct validator *This);
};

static ULONG WINAPI val_AddRef(struct validator *v) { return ++v->refs; }

static ULONG WINAPI val_Release(struct validator *v)
{
    ULONG refs = --v->refs;
    if (!refs)
        mem_free(v);
    return refs;
}

static HRESULT WINAPI val_QueryInterface(struct validator *This, REFIID riid, void **out)
{
    return com_query(This, riid, out, (const GUID *const[]){ &IID_IUnknown, NULL });
}

static void message(struct validator *v, const char *file, int line, UINT level, UINT id, const char *text)
{
    if (v->report)
        v->report(file, line, level, id, text, v->context);
}

static HRESULT WINAPI val_Begin(struct validator *v, diagnostic_fn callback, void *context, DWORD_PTR arg)
{
    if (v->state != IDLE) {
        message(v, NULL, v->state == BROKEN ? 0 : -1, 0, 0xeb, "Validator already in use");
        return E_FAIL;
    }
    v->report = callback;
    v->context = context;
    v->version = v->inputs = v->errors = 0;
    v->state = VERSION;
    return S_OK;
}

static void ps_input(struct validator *v, const char *file, int line, DWORD reg, int declare)
{
    DWORD type = ((reg & D3DSP_REGTYPE_MASK) >> D3DSP_REGTYPE_SHIFT) |
                 ((reg & D3DSP_REGTYPE_MASK2) >> D3DSP_REGTYPE_SHIFT2);
    if (type != D3DSPR_INPUT)
        return;
    UINT i = reg & D3DSP_REGNUM_MASK;
    if (i >= 10)
        message(v, file, line, 2, declare ? 0x12c : 0x167, "Pixel shader 3.0 inputs range from v0 to v9");
    else if (declare && (v->inputs & (1u << i)))
        message(v, file, line, 2, 0x12d, "Input already declared");
    else if (!declare && !(v->inputs & (1u << i)))
        message(v, file, line, 2, 0x3d8, "Input used before declaration");
    else {
        if (declare)
            v->inputs |= 1u << i;
        return;
    }
    v->errors = 1;
}

static HRESULT WINAPI val_Instruction(struct validator *v, const char *file, int line, const DWORD *tokens, UINT n)
{
    if (!tokens || !n || v->state == IDLE || v->state == BROKEN)
        return E_FAIL;
    DWORD token = tokens[0];
    if (v->state == VERSION) {
        if (n != 1 || (token >> 16) < 0xfffe) {
            v->state = BROKEN;
            if (n != 1)
                message(v, NULL, -1, 6, 0xef, "Expected a single version token");
            message(v, NULL, n == 1 ? -1 : 0, 6, 0xf0, "Missing shader version");
            return E_FAIL;
        }
        v->version = token;
        v->state = BODY;
        return S_OK;
    }
    if (v->state == FINISHED) {
        v->state = BROKEN;
        message(v, NULL, -1, 0, 0xed, "Instruction after END");
        return E_FAIL;
    }
    DWORD opcode = token & D3DSI_OPCODE_MASK;
    if (opcode == D3DSIO_END)
        v->state = FINISHED;
    else if (v->version == D3DPS_VERSION(3, 0) && n >= 3) {
        if (opcode == D3DSIO_DCL)
            ps_input(v, file, line, tokens[2], 1);
        else if (opcode == D3DSIO_MOV)
            ps_input(v, file, line, tokens[2], 0);
    }
    return S_OK;
}

static HRESULT WINAPI val_End(struct validator *v)
{
    if (v->state == BROKEN || v->state == IDLE)
        return E_FAIL;
    if (v->state != FINISHED) {
        v->state = BROKEN;
        message(v, NULL, -1, 0, 0xf3, "Missing END");
        return E_FAIL;
    }
    v->state = IDLE;
    v->report = NULL;
    v->context = NULL;
    return v->errors ? E_FAIL : S_OK;
}

EXPORT void *WINAPI Direct3DShaderValidatorCreate9(void)
{
    static const struct validator_vt vt = {
        val_QueryInterface, val_AddRef, val_Release, val_Begin, val_Instruction, val_End
    };
    struct validator *v = mem_alloc(sizeof *v);
    if (v) {
        v->vt = &vt;
        v->refs = 1;
    }
    return v;
}
