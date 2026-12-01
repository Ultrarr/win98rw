/* The Direct3D 9 on 12 declarations the Wine d3d9 tests use, as the
 * Direct3D 9 documentation describes them. */
#ifndef W98RW_D3D9ON12_H
#define W98RW_D3D9ON12_H
#include <d3d9.h>
#include <d3d12.h>
#define MAX_D3D9ON12_QUEUES 2
typedef struct _D3D9ON12_ARGS {
    BOOL Enable9On12;
    IUnknown *pD3D12Device;
    IUnknown *ppD3D12Queues[MAX_D3D9ON12_QUEUES];
    UINT NumQueues;
    UINT NodeMask;
} D3D9ON12_ARGS;
DEFINE_GUID(IID_IDirect3DDevice9On12, 0xe7fda234, 0xb589, 0x4049, 0x94, 0x0d, 0x88, 0x78, 0x97, 0x75, 0x31, 0xc8);
typedef struct IDirect3DDevice9On12 IDirect3DDevice9On12;
typedef struct IDirect3DDevice9On12Vtbl {
    HRESULT (WINAPI *QueryInterface)(IDirect3DDevice9On12 *, REFIID, void **);
    ULONG (WINAPI *AddRef)(IDirect3DDevice9On12 *);
    ULONG (WINAPI *Release)(IDirect3DDevice9On12 *);
    HRESULT (WINAPI *GetD3D12Device)(IDirect3DDevice9On12 *, REFIID, void **);
    HRESULT (WINAPI *UnwrapUnderlyingResource)(IDirect3DDevice9On12 *, IDirect3DResource9 *, IUnknown *, REFIID, void **);
    HRESULT (WINAPI *ReturnUnderlyingResource)(IDirect3DDevice9On12 *, IDirect3DResource9 *, UINT, UINT64 *, IUnknown **);
} IDirect3DDevice9On12Vtbl;
struct IDirect3DDevice9On12 { const IDirect3DDevice9On12Vtbl *lpVtbl; };
#define IDirect3DDevice9On12_QueryInterface(p, a, b) (p)->lpVtbl->QueryInterface(p, a, b)
#define IDirect3DDevice9On12_AddRef(p) (p)->lpVtbl->AddRef(p)
#define IDirect3DDevice9On12_Release(p) (p)->lpVtbl->Release(p)
#define IDirect3DDevice9On12_GetD3D12Device(p, a, b) (p)->lpVtbl->GetD3D12Device(p, a, b)
#endif
