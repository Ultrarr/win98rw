/*
 * Implementation of IDirect3DRMFace Interface
 *
 * Copyright 2013 André Hentschel
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301, USA
 */

#include "objects.h"

WINE_DEFAULT_DEBUG_CHANNEL(d3drm);

RM_IMPL(IDirect3DRMFace, d3drm_face)
RM_IMPL(IDirect3DRMFace2, d3drm_face)

RM_QUERY(d3drm_face1, IDirect3DRMFace, E_NOINTERFACE,
        RM_IID(d3drm_face, IDirect3DRMFace, IDirect3DRMFace),
        RM_IID(d3drm_face, IDirect3DRMObject, IDirect3DRMFace),
        RM_IID(d3drm_face, IUnknown, IDirect3DRMFace),
        RM_IID(d3drm_face, IDirect3DRMFace2, IDirect3DRMFace2))

RM_ADDREF(d3drm_face1, IDirect3DRMFace, ref)

static ULONG WINAPI d3drm_face1_Release(IDirect3DRMFace *iface)
{
    struct d3drm_face *face = impl_from_IDirect3DRMFace(iface);
    ULONG refcount = InterlockedDecrement(&face->ref);

    TRACE("%p decreasing refcount to %lu.\n", iface, refcount);

    if (!refcount)
    {
        d3drm_object_cleanup((IDirect3DRMObject *)iface, &face->obj);
        free(face);
    }

    return refcount;
}

RM_OBJECT_METHODS(d3drm_face1, IDirect3DRMFace)

RM_OBJECT_METHODS(d3drm_face2, IDirect3DRMFace2)

RM_STUB(d3drm_face1_AddVertex, (IDirect3DRMFace *iface, D3DVALUE x, D3DVALUE y, D3DVALUE z))
RM_STUB(d3drm_face1_AddVertexAndNormalIndexed, (IDirect3DRMFace *iface, DWORD vertex, DWORD normal))

static HRESULT WINAPI d3drm_face2_SetColorRGB(IDirect3DRMFace2 *iface, D3DVALUE red, D3DVALUE green, D3DVALUE blue)
{
    struct d3drm_face *face = impl_from_IDirect3DRMFace2(iface);

    TRACE("iface %p, red %.8e, green %.8e, blue %.8e.\n", iface, red, green, blue);

    d3drm_set_color(&face->color, red, green, blue, 1.0f);

    return D3DRM_OK;
}

static HRESULT WINAPI d3drm_face1_SetColorRGB(IDirect3DRMFace *iface, D3DVALUE red, D3DVALUE green, D3DVALUE blue)
{
    return d3drm_face2_SetColorRGB(&impl_from_IDirect3DRMFace(iface)->IDirect3DRMFace2_iface, red, green, blue);
}

static HRESULT WINAPI d3drm_face2_SetColor(IDirect3DRMFace2 *iface, D3DCOLOR color)
{
    struct d3drm_face *face = impl_from_IDirect3DRMFace2(iface);

    TRACE("iface %p, color 0x%08lx.\n", iface, color);

    face->color = color;

    return D3DRM_OK;
}

static HRESULT WINAPI d3drm_face1_SetColor(IDirect3DRMFace *iface, D3DCOLOR color)
{
    return d3drm_face2_SetColor(&impl_from_IDirect3DRMFace(iface)->IDirect3DRMFace2_iface, color);
}

RM_STUB(d3drm_face1_SetTexture, (IDirect3DRMFace *iface, IDirect3DRMTexture *texture))
RM_STUB(d3drm_face1_SetTextureCoordinates, (IDirect3DRMFace *iface, DWORD vertex, D3DVALUE u, D3DVALUE v))
RM_STUB(d3drm_face1_SetMaterial, (IDirect3DRMFace *iface, IDirect3DRMMaterial *material))
RM_STUB(d3drm_face1_SetTextureTopology, (IDirect3DRMFace *iface, BOOL wrap_u, BOOL wrap_v))
RM_STUB(d3drm_face1_GetVertex, (IDirect3DRMFace *iface, DWORD index, D3DVECTOR *vertex, D3DVECTOR *normal))
RM_STUB(d3drm_face1_GetVertices, (IDirect3DRMFace *iface, DWORD *vertex_count, D3DVECTOR *coords, D3DVECTOR *normals))
RM_STUB(d3drm_face1_GetTextureCoordinates, (IDirect3DRMFace *iface, DWORD vertex, D3DVALUE *u, D3DVALUE *v))
RM_STUB(d3drm_face1_GetTextureTopology, (IDirect3DRMFace *iface, BOOL *wrap_u, BOOL *wrap_v))
RM_STUB(d3drm_face1_GetNormal, (IDirect3DRMFace *iface, D3DVECTOR *normal))
RM_STUB(d3drm_face1_GetTexture, (IDirect3DRMFace *iface, IDirect3DRMTexture **texture))
RM_STUB(d3drm_face1_GetMaterial, (IDirect3DRMFace *iface, IDirect3DRMMaterial **material))

static int WINAPI d3drm_face1_GetVertexCount(IDirect3DRMFace *iface)
{
    FIXME("iface %p stub!\n", iface);

    return 0;
}

static int WINAPI d3drm_face1_GetVertexIndex(IDirect3DRMFace *iface, DWORD which)
{
    FIXME("iface %p, which %lu stub!\n", iface, which);

    return 0;
}

static int WINAPI d3drm_face1_GetTextureCoordinateIndex(IDirect3DRMFace *iface, DWORD which)
{
    FIXME("iface %p, which %lu stub!\n", iface, which);

    return 0;
}

static D3DCOLOR WINAPI d3drm_face2_GetColor(IDirect3DRMFace2 *iface)
{
    struct d3drm_face *face = impl_from_IDirect3DRMFace2(iface);

    TRACE("iface %p.\n", iface);

    return face->color;
}

static D3DCOLOR WINAPI d3drm_face1_GetColor(IDirect3DRMFace *iface)
{
    return d3drm_face2_GetColor(&impl_from_IDirect3DRMFace(iface)->IDirect3DRMFace2_iface);
}

static const struct IDirect3DRMFaceVtbl d3drm_face1_vtbl =
{
    RM_OBJECT_VTBL(d3drm_face1),
    d3drm_face1_AddVertex,
    d3drm_face1_AddVertexAndNormalIndexed,
    d3drm_face1_SetColorRGB,
    d3drm_face1_SetColor,
    d3drm_face1_SetTexture,
    d3drm_face1_SetTextureCoordinates,
    d3drm_face1_SetMaterial,
    d3drm_face1_SetTextureTopology,
    d3drm_face1_GetVertex,
    d3drm_face1_GetVertices,
    d3drm_face1_GetTextureCoordinates,
    d3drm_face1_GetTextureTopology,
    d3drm_face1_GetNormal,
    d3drm_face1_GetTexture,
    d3drm_face1_GetMaterial,
    d3drm_face1_GetVertexCount,
    d3drm_face1_GetVertexIndex,
    d3drm_face1_GetTextureCoordinateIndex,
    d3drm_face1_GetColor,
};

static HRESULT WINAPI d3drm_face2_QueryInterface(IDirect3DRMFace2 *iface, REFIID riid, void **out)
{
    return d3drm_face1_QueryInterface(&impl_from_IDirect3DRMFace2(iface)->IDirect3DRMFace_iface, riid, out);
}

static ULONG WINAPI d3drm_face2_AddRef(IDirect3DRMFace2 *iface)
{
    return d3drm_face1_AddRef(&impl_from_IDirect3DRMFace2(iface)->IDirect3DRMFace_iface);
}

static ULONG WINAPI d3drm_face2_Release(IDirect3DRMFace2 *iface)
{
    return d3drm_face1_Release(&impl_from_IDirect3DRMFace2(iface)->IDirect3DRMFace_iface);
}

RM_STUB(d3drm_face2_AddVertex, (IDirect3DRMFace2 *iface, D3DVALUE x, D3DVALUE y, D3DVALUE z))
RM_STUB(d3drm_face2_AddVertexAndNormalIndexed, (IDirect3DRMFace2 *iface, DWORD vertex, DWORD normal))
RM_STUB(d3drm_face2_SetTexture, (IDirect3DRMFace2 *iface, IDirect3DRMTexture3 *texture))
RM_STUB(d3drm_face2_SetTextureCoordinates, (IDirect3DRMFace2 *iface, DWORD vertex, D3DVALUE u, D3DVALUE v))
RM_STUB(d3drm_face2_SetMaterial, (IDirect3DRMFace2 *iface, IDirect3DRMMaterial2 *material))
RM_STUB(d3drm_face2_SetTextureTopology, (IDirect3DRMFace2 *iface, BOOL wrap_u, BOOL wrap_v))
RM_STUB(d3drm_face2_GetVertex, (IDirect3DRMFace2 *iface, DWORD index, D3DVECTOR *vertex, D3DVECTOR *normal))
RM_STUB(d3drm_face2_GetVertices, (IDirect3DRMFace2 *iface, DWORD *vertex_count, D3DVECTOR *coords,
        D3DVECTOR *normals))
RM_STUB(d3drm_face2_GetTextureCoordinates, (IDirect3DRMFace2 *iface, DWORD vertex, D3DVALUE *u, D3DVALUE *v))
RM_STUB(d3drm_face2_GetTextureTopology, (IDirect3DRMFace2 *iface, BOOL *wrap_u, BOOL *wrap_v))
RM_STUB(d3drm_face2_GetNormal, (IDirect3DRMFace2 *iface, D3DVECTOR *normal))
RM_STUB(d3drm_face2_GetTexture, (IDirect3DRMFace2 *iface, IDirect3DRMTexture3 **texture))
RM_STUB(d3drm_face2_GetMaterial, (IDirect3DRMFace2 *iface, IDirect3DRMMaterial2 **material))

static int WINAPI d3drm_face2_GetVertexCount(IDirect3DRMFace2 *iface)
{
    FIXME("iface %p stub!\n", iface);

    return 0;
}

static int WINAPI d3drm_face2_GetVertexIndex(IDirect3DRMFace2 *iface, DWORD which)
{
    FIXME("iface %p, which %lu stub!\n", iface, which);

    return 0;
}

static int WINAPI d3drm_face2_GetTextureCoordinateIndex(IDirect3DRMFace2 *iface, DWORD which)
{
    FIXME("iface %p, which %lu stub!\n", iface, which);

    return 0;
}

static const struct IDirect3DRMFace2Vtbl d3drm_face2_vtbl =
{
    RM_OBJECT_VTBL(d3drm_face2),
    d3drm_face2_AddVertex,
    d3drm_face2_AddVertexAndNormalIndexed,
    d3drm_face2_SetColorRGB,
    d3drm_face2_SetColor,
    d3drm_face2_SetTexture,
    d3drm_face2_SetTextureCoordinates,
    d3drm_face2_SetMaterial,
    d3drm_face2_SetTextureTopology,
    d3drm_face2_GetVertex,
    d3drm_face2_GetVertices,
    d3drm_face2_GetTextureCoordinates,
    d3drm_face2_GetTextureTopology,
    d3drm_face2_GetNormal,
    d3drm_face2_GetTexture,
    d3drm_face2_GetMaterial,
    d3drm_face2_GetVertexCount,
    d3drm_face2_GetVertexIndex,
    d3drm_face2_GetTextureCoordinateIndex,
    d3drm_face2_GetColor,
};

HRESULT d3drm_face_create(struct d3drm_face **face)
{
    static const char classname[] = "Face";
    struct d3drm_face *object;

    TRACE("face %p.\n", face);

    if (!(object = calloc(1, sizeof(*object))))
        return E_OUTOFMEMORY;

    object->IDirect3DRMFace_iface.lpVtbl = &d3drm_face1_vtbl;
    object->IDirect3DRMFace2_iface.lpVtbl = &d3drm_face2_vtbl;
    object->ref = 1;

    d3drm_object_init(&object->obj, classname);

    *face = object;

    return S_OK;
}
