/* DPNET.DLL for win98rw: DirectPlay 8 without a network. Client, server
 * and peer objects can be created (DirectPlay8Create, or through COM with
 * CLSID_DirectPlay8Client/Server/Peer) and initialized, but
 * EnumServiceProviders finds no service provider, so no session can be
 * hosted or joined. Interfaces, methods and error codes as the DirectX SDK
 * documents them (dplay8.h). Private DLL at 6E300000h.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define INITGUID
#define COBJMACROS
#include "../lib/mini.h"
#include <objbase.h>
#include <dplay8.h>

struct dpnobj {
    const void *const *vt;
    LONG ref;
    int init;
};

static LONG objects, locks;

/* the methods no session or connection can answer, by argument count */
#define A0 void *t
#define A1 A0, DWORD a
#define A2 A1, DWORD b
#define A3 A2, DWORD c
#define A4 A3, DWORD d
#define A5 A4, DWORD e
#define A6 A5, DWORD f
#define A7 A6, DWORD g
#define A10 A7, DWORD h, DWORD i, DWORD j
#define A11 A10, DWORD k
#define ERR(n) static HRESULT WINAPI e##n(A##n) { return ((struct dpnobj *)t)->init ? DPNERR_NOCONNECTION : DPNERR_UNINITIALIZED; }
ERR(2) ERR(3) ERR(4) ERR(5) ERR(6) ERR(7) ERR(10) ERR(11)

static HRESULT WINAPI o_qi(void *t, REFIID r, void **out);
static ULONG WINAPI o_addref(void *t) { return InterlockedIncrement(&((struct dpnobj *)t)->ref); }
static ULONG WINAPI o_release(void *t)
{
    struct dpnobj *o = t;
    LONG n = InterlockedDecrement(&o->ref);
    if (!n) {
        HeapFree(GetProcessHeap(), 0, o);
        InterlockedDecrement(&objects);
    }
    return n;
}

static HRESULT WINAPI o_init(void *t, PVOID ctx, PFNDPNMESSAGEHANDLER fn, DWORD flags)
{
    struct dpnobj *o = t;
    if (!fn)
        return DPNERR_INVALIDPARAM;
    if (o->init)
        return DPNERR_ALREADYINITIALIZED;
    o->init = 1;
    return DPN_OK;
}

/* there are no service providers (nor devices of one) */
static HRESULT WINAPI o_enumsp(void *t, const GUID *sp, const GUID *app, DPN_SERVICE_PROVIDER_INFO *buf,
                               DWORD *size, DWORD *count, DWORD flags)
{
    if (!((struct dpnobj *)t)->init)
        return DPNERR_UNINITIALIZED;
    if (!size || !count)
        return DPNERR_INVALIDPARAM;
    if (sp)                     /* the devices of a provider that does not exist */
        return DPNERR_DOESNOTEXIST;
    *size = 0;
    *count = 0;
    return DPN_OK;
}

static HRESULT WINAPI o_close(void *t, DWORD flags)
{
    struct dpnobj *o = t;
    if (!o->init)
        return DPNERR_UNINITIALIZED;
    o->init = 0;
    return DPN_OK;
}

static const void *const client_vt[] = {
    o_qi, o_addref, o_release, o_init, o_enumsp,
    e2,         /* CancelAsyncOperation */
    e11,        /* EnumHosts */
    e10,        /* Connect */
    e6,         /* Send */
    e3,         /* GetSendQueueInfo */
    e3,         /* GetApplicationDesc */
    e4,         /* SetClientInfo */
    e3,         /* GetServerInfo */
    e2,         /* GetServerAddress */
    o_close,
    e2,         /* ReturnBuffer */
    e2,         /* GetCaps */
    e2,         /* SetCaps */
    e3,         /* SetSPCaps */
    e3,         /* GetSPCaps */
    e2,         /* GetConnectionInfo */
    e3,         /* RegisterLobby */
};

static const void *const server_vt[] = {
    o_qi, o_addref, o_release, o_init, o_enumsp,
    e2,         /* CancelAsyncOperation */
    e4,         /* GetSendQueueInfo */
    e3,         /* GetApplicationDesc */
    e4,         /* SetServerInfo */
    e4,         /* GetClientInfo */
    e3,         /* GetClientAddress */
    e3,         /* GetLocalHostAddresses */
    e2,         /* SetApplicationDesc */
    e7,         /* Host */
    e7,         /* SendTo */
    e5,         /* CreateGroup */
    e4,         /* DestroyGroup */
    e5,         /* AddPlayerToGroup */
    e5,         /* RemovePlayerFromGroup */
    e5,         /* SetGroupInfo */
    e4,         /* GetGroupInfo */
    e3,         /* EnumPlayersAndGroups */
    e4,         /* EnumGroupMembers */
    o_close,
    e4,         /* DestroyClient */
    e2,         /* ReturnBuffer */
    e3,         /* GetPlayerContext */
    e3,         /* GetGroupContext */
    e2,         /* GetCaps */
    e2,         /* SetCaps */
    e3,         /* SetSPCaps */
    e3,         /* GetSPCaps */
    e3,         /* GetConnectionInfo */
    e3,         /* RegisterLobby */
};

static const void *const peer_vt[] = {
    o_qi, o_addref, o_release, o_init, o_enumsp,
    e2,         /* CancelAsyncOperation */
    e11,        /* Connect */
    e7,         /* SendTo */
    e4,         /* GetSendQueueInfo */
    e7,         /* Host */
    e3,         /* GetApplicationDesc */
    e2,         /* SetApplicationDesc */
    e5,         /* CreateGroup */
    e4,         /* DestroyGroup */
    e5,         /* AddPlayerToGroup */
    e5,         /* RemovePlayerFromGroup */
    e5,         /* SetGroupInfo */
    e4,         /* GetGroupInfo */
    e3,         /* EnumPlayersAndGroups */
    e4,         /* EnumGroupMembers */
    e4,         /* SetPeerInfo */
    e4,         /* GetPeerInfo */
    e3,         /* GetPeerAddress */
    e3,         /* GetLocalHostAddresses */
    o_close,
    e11,        /* EnumHosts */
    e4,         /* DestroyPeer */
    e2,         /* ReturnBuffer */
    e3,         /* GetPlayerContext */
    e3,         /* GetGroupContext */
    e2,         /* GetCaps */
    e2,         /* SetCaps */
    e3,         /* SetSPCaps */
    e3,         /* GetSPCaps */
    e3,         /* GetConnectionInfo */
    e3,         /* RegisterLobby */
    e3,         /* TerminateSession */
};

static const IID *iid_of(const void *const *vt)
{
    return vt == client_vt ? &IID_IDirectPlay8Client : vt == server_vt ? &IID_IDirectPlay8Server : &IID_IDirectPlay8Peer;
}

static HRESULT WINAPI o_qi(void *t, REFIID r, void **out)
{
    if (!out)
        return DPNERR_INVALIDPARAM;
    if (IsEqualGUID(r, &IID_IUnknown) || IsEqualGUID(r, iid_of(((struct dpnobj *)t)->vt))) {
        *out = t;
        o_addref(t);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}

/* the object an interface or class id names */
static HRESULT create(const void *const *vt, REFIID r, void **out)
{
    struct dpnobj *o = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *o);
    if (!o)
        return E_OUTOFMEMORY;
    o->vt = vt;
    o->ref = 1;
    InterlockedIncrement(&objects);
    HRESULT hr = o_qi(o, r, out);
    o_release(o);
    return hr;
}

EXPORT HRESULT WINAPI DirectPlay8Create(const GUID *iid, void **out, IUnknown *outer)
{
    if (!out || !iid)
        return DPNERR_INVALIDPARAM;
    *out = NULL;
    if (outer)
        return CLASS_E_NOAGGREGATION;
    if (IsEqualGUID(iid, &IID_IDirectPlay8Client))
        return create(client_vt, iid, out);
    if (IsEqualGUID(iid, &IID_IDirectPlay8Server))
        return create(server_vt, iid, out);
    if (IsEqualGUID(iid, &IID_IDirectPlay8Peer))
        return create(peer_vt, iid, out);
    return DPNERR_UNSUPPORTED;
}

/* ------------------------------------------------------------------ COM */

struct factory {
    const void *const *vt;
    const void *const *made;
};

static HRESULT WINAPI f_qi(void *t, REFIID r, void **out)
{
    if (IsEqualGUID(r, &IID_IUnknown) || IsEqualGUID(r, &IID_IClassFactory)) {
        *out = t;
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}
static ULONG WINAPI f_addref(void *t) { return 2; }
static ULONG WINAPI f_release(void *t) { return 1; }
static HRESULT WINAPI f_create(void *t, IUnknown *outer, REFIID r, void **out)
{
    *out = NULL;
    if (outer)
        return CLASS_E_NOAGGREGATION;
    return create(((struct factory *)t)->made, r, out);
}
static HRESULT WINAPI f_lock(void *t, BOOL l)
{
    if (l)
        InterlockedIncrement(&locks);
    else
        InterlockedDecrement(&locks);
    return S_OK;
}
static const void *const fac_vt[] = { f_qi, f_addref, f_release, f_create, f_lock };
static struct factory fac_client = { fac_vt, client_vt }, fac_server = { fac_vt, server_vt },
                      fac_peer = { fac_vt, peer_vt };

EXPORT HRESULT WINAPI DllGetClassObject(REFCLSID c, REFIID r, LPVOID *out)
{
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (IsEqualGUID(c, &CLSID_DirectPlay8Client))
        return f_qi(&fac_client, r, out);
    if (IsEqualGUID(c, &CLSID_DirectPlay8Server))
        return f_qi(&fac_server, r, out);
    if (IsEqualGUID(c, &CLSID_DirectPlay8Peer))
        return f_qi(&fac_peer, r, out);
    return CLASS_E_CLASSNOTAVAILABLE;
}

EXPORT HRESULT WINAPI DllCanUnloadNow(void) { return objects || locks ? S_FALSE : S_OK; }

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }
