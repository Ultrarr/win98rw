/* D3DIM.DLL: the methods of IDirect3DDevice 1, 2, 3 and 7 for the tables in
 * device.c. d_: the same for several versions, d1_ to d7_: of one.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef W98RW_D3DIM_METHODS_H
#define W98RW_D3DIM_METHODS_H
#include "d3di.h"

/* the device of the interface that a method was called with */
#define DEV(i) (((struct device **)(i))[1])

/* state.c */
void dev_default_states(struct device *d);
struct light7 *dev_light(struct device *d, DWORD i);        /* NULL if the program never set it */
int dev_light_slot(struct device *d, DWORD i);              /* room for light i; 0: no memory */

/* block.c */
struct blocklight *block_light(struct stateblock *b, DWORD i);
void blocks_forget_texture(struct device *d, LPDDRAWI_DDRAWSURFACE_LCL lcl);
void blocks_free(struct device *d);

/* state.c: states, textures, viewport, material, lights, planes */
HRESULT WINAPI d_GetRenderState(void *This, D3DRENDERSTATETYPE s, DWORD *v);
HRESULT WINAPI d_SetRenderState(void *This, D3DRENDERSTATETYPE s, DWORD v);
HRESULT WINAPI d_GetLightState(void *This, D3DLIGHTSTATETYPE s, DWORD *v);
HRESULT WINAPI d_SetLightState(void *This, D3DLIGHTSTATETYPE s, DWORD v);
HRESULT WINAPI d_SetTransform(void *This, D3DTRANSFORMSTATETYPE t, D3DMATRIX *m);
HRESULT WINAPI d_GetTransform(void *This, D3DTRANSFORMSTATETYPE t, D3DMATRIX *m);
HRESULT WINAPI d_MultiplyTransform(void *This, D3DTRANSFORMSTATETYPE t, D3DMATRIX *m);
HRESULT WINAPI d_SetClipStatus(void *This, D3DCLIPSTATUS *s);
HRESULT WINAPI d_GetClipStatus(void *This, D3DCLIPSTATUS *s);
HRESULT WINAPI d_GetTexture(void *This, DWORD stage, IUnknown **out);
HRESULT WINAPI d_SetTexture(void *This, DWORD stage, IUnknown *tex);
HRESULT WINAPI d_GetTextureStageState(void *This, DWORD stage, D3DTEXTURESTAGESTATETYPE t, DWORD *v);
HRESULT WINAPI d_ValidateDevice(void *This, DWORD *passes);
HRESULT WINAPI d_SwapTextureHandles(void *This, void *t1, void *t2);
HRESULT WINAPI d7_SetViewport(IDirect3DDevice7 *This, D3DVIEWPORT7 *vp);
HRESULT WINAPI d7_GetViewport(IDirect3DDevice7 *This, D3DVIEWPORT7 *vp);
HRESULT WINAPI d7_SetMaterial(IDirect3DDevice7 *This, D3DMATERIAL7 *m);
HRESULT WINAPI d7_GetMaterial(IDirect3DDevice7 *This, D3DMATERIAL7 *m);
HRESULT WINAPI d7_SetLight(IDirect3DDevice7 *This, DWORD i, D3DLIGHT7 *l);
HRESULT WINAPI d7_GetLight(IDirect3DDevice7 *This, DWORD i, D3DLIGHT7 *l);
HRESULT WINAPI d7_LightEnable(IDirect3DDevice7 *This, DWORD i, BOOL on);
HRESULT WINAPI d7_GetLightEnable(IDirect3DDevice7 *This, DWORD i, BOOL *on);
HRESULT WINAPI d7_SetClipPlane(IDirect3DDevice7 *This, DWORD i, D3DVALUE *p);
HRESULT WINAPI d7_GetClipPlane(IDirect3DDevice7 *This, DWORD i, D3DVALUE *p);
HRESULT WINAPI d3_SetTextureStageState(void *This, DWORD stage, D3DTEXTURESTAGESTATETYPE t, DWORD v);
HRESULT WINAPI d7_SetTextureStageState(void *This, DWORD stage, D3DTEXTURESTAGESTATETYPE t, DWORD v);

/* old.c: viewports and Direct3D 1 */
HRESULT WINAPI d_AddViewport(void *This, void *vpi);
HRESULT WINAPI d_DeleteViewport(void *This, void *vpi);
HRESULT WINAPI d_NextViewport(void *This, void *ref, void **out, DWORD flags);
HRESULT WINAPI d_SetCurrentViewport(void *This, void *vpi);
HRESULT WINAPI d_GetCurrentViewport(void *This, void **out);
HRESULT WINAPI d1_Initialize(IDirect3DDevice *This, IDirect3D *d3d, GUID *g, D3DDEVICEDESC *desc);
HRESULT WINAPI d1_CreateExecuteBuffer(IDirect3DDevice *This, D3DEXECUTEBUFFERDESC *desc, IDirect3DExecuteBuffer **out,
        IUnknown *outer);
HRESULT WINAPI d1_Execute(IDirect3DDevice *This, IDirect3DExecuteBuffer *eb, IDirect3DViewport *vp, DWORD flags);
HRESULT WINAPI d1_Pick(IDirect3DDevice *This, IDirect3DExecuteBuffer *eb, IDirect3DViewport *vp, DWORD flags, D3DRECT *r);
HRESULT WINAPI d1_GetPickRecords(IDirect3DDevice *This, DWORD *count, D3DPICKRECORD *recs);
HRESULT WINAPI d1_CreateMatrix(IDirect3DDevice *This, D3DMATRIXHANDLE *h);
HRESULT WINAPI d1_SetMatrix(IDirect3DDevice *This, D3DMATRIXHANDLE h, D3DMATRIX *m);
HRESULT WINAPI d1_GetMatrix(IDirect3DDevice *This, D3DMATRIXHANDLE h, D3DMATRIX *m);
HRESULT WINAPI d1_DeleteMatrix(IDirect3DDevice *This, D3DMATRIXHANDLE h);

/* draw.c */
HRESULT WINAPI d2_DrawPrimitive(IDirect3DDevice2 *This, D3DPRIMITIVETYPE pt, D3DVERTEXTYPE vt, void *v, DWORD n, DWORD flags);
HRESULT WINAPI d2_DrawIndexedPrimitive(IDirect3DDevice2 *This, D3DPRIMITIVETYPE pt, D3DVERTEXTYPE vt, void *v, DWORD nv,
        WORD *idx, DWORD ni, DWORD flags);
HRESULT WINAPI d_DrawPrimitive(void *This, D3DPRIMITIVETYPE pt, DWORD fvf, void *v, DWORD n, DWORD flags);
HRESULT WINAPI d_DrawIndexedPrimitive(void *This, D3DPRIMITIVETYPE pt, DWORD fvf, void *v, DWORD nv, WORD *idx, DWORD ni,
        DWORD flags);
HRESULT WINAPI d_DrawPrimitiveStrided(void *This, D3DPRIMITIVETYPE pt, DWORD fvf, D3DDRAWPRIMITIVESTRIDEDDATA *sd, DWORD nv,
        DWORD flags);
HRESULT WINAPI d_DrawIndexedPrimitiveStrided(void *This, D3DPRIMITIVETYPE pt, DWORD fvf, D3DDRAWPRIMITIVESTRIDEDDATA *sd,
        DWORD nv, WORD *idx, DWORD ni, DWORD flags);
HRESULT WINAPI d_DrawPrimitiveVB(void *This, D3DPRIMITIVETYPE pt, void *vb, DWORD start, DWORD nv, DWORD flags);
HRESULT WINAPI d3_DrawIndexedPrimitiveVB(IDirect3DDevice3 *This, D3DPRIMITIVETYPE pt, IDirect3DVertexBuffer *vb, WORD *idx,
        DWORD ni, DWORD flags);
HRESULT WINAPI d7_DrawIndexedPrimitiveVB(IDirect3DDevice7 *This, D3DPRIMITIVETYPE pt, IDirect3DVertexBuffer7 *vb, DWORD start,
        DWORD nv, WORD *idx, DWORD ni, DWORD flags);
HRESULT WINAPI d_ComputeSphereVisibility(void *This, D3DVECTOR *c, D3DVALUE *r, DWORD n, DWORD flags, DWORD *res);
HRESULT WINAPI d2_Begin(IDirect3DDevice2 *This, D3DPRIMITIVETYPE pt, D3DVERTEXTYPE vt, DWORD flags);
HRESULT WINAPI d3_Begin(IDirect3DDevice3 *This, D3DPRIMITIVETYPE pt, DWORD fvf, DWORD flags);
HRESULT WINAPI d2_BeginIndexed(IDirect3DDevice2 *This, D3DPRIMITIVETYPE pt, D3DVERTEXTYPE vt, void *v, DWORD nv, DWORD flags);
HRESULT WINAPI d3_BeginIndexed(IDirect3DDevice3 *This, D3DPRIMITIVETYPE pt, DWORD fvf, void *v, DWORD nv, DWORD flags);
HRESULT WINAPI d_Vertex(void *This, void *v);
HRESULT WINAPI d_Index(void *This, WORD i);
HRESULT WINAPI d_End(void *This, DWORD flags);

/* block.c */
HRESULT WINAPI d7_BeginStateBlock(IDirect3DDevice7 *This);
HRESULT WINAPI d7_EndStateBlock(IDirect3DDevice7 *This, DWORD *h);
HRESULT WINAPI d7_ApplyStateBlock(IDirect3DDevice7 *This, DWORD h);
HRESULT WINAPI d7_CaptureStateBlock(IDirect3DDevice7 *This, DWORD h);
HRESULT WINAPI d7_DeleteStateBlock(IDirect3DDevice7 *This, DWORD h);
HRESULT WINAPI d7_CreateStateBlock(IDirect3DDevice7 *This, D3DSTATEBLOCKTYPE type, DWORD *h);

/* texture.c */
HRESULT WINAPI d7_PreLoad(IDirect3DDevice7 *This, IDirectDrawSurface7 *s);
HRESULT WINAPI d7_Load(IDirect3DDevice7 *This, IDirectDrawSurface7 *dst, POINT *dp, IDirectDrawSurface7 *src, RECT *sr,
        DWORD flags);
#endif
