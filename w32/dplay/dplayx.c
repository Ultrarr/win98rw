/* DPLAYX.DLL for win98rw: DirectPlay 1 to 7 without a network. Objects
 * can be created (DirectPlayCreate, DirectPlayLobbyCreate, or through COM
 * with CLSID_DirectPlay and CLSID_DirectPlayLobby), but there are no
 * service providers: DirectPlayEnumerate and EnumConnections list
 * nothing, a connection cannot be made, and the program is never lobbied.
 * Games then offer only their single-player modes, as on a Windows 98
 * machine without a network. Interfaces, methods and error codes as the
 * DirectX SDK documents them (dplay.h, dplobby.h); the export ordinals as
 * Wine's dplayx.spec lists them. Private DLL at 6E100000h.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define INITGUID
#define COBJMACROS
#include "../lib/mini.h"
#include <objbase.h>
#include <dplay.h>
#include <dplobby.h>
#include <stddef.h>

/* ------------------------------------------------- one object, any face */

/* A DirectPlay object has two faces: IDirectPlay (DirectX 1 and 2) and the
 * IDirectPlay2 family, whose method tables differ; a lobby object has one.
 * Every method that is not a no-op answers with the error its
 * documentation gives for a session or connection that does not exist.
 * Apart from QueryInterface, AddRef and Release the methods only differ in
 * the number of their arguments (all 4 bytes), which a stdcall callee must
 * pop. */
struct dpobj {
    const void *const *face1;   /* IDirectPlay, or the lobby */
    const void *const *face2;   /* IDirectPlay2, 3, 4 */
    LONG ref;
};

static LONG objects;

#define A0 void *t
#define A1 A0, DWORD a
#define A2 A1, DWORD b
#define A3 A2, DWORD c
#define A4 A3, DWORD d
#define A5 A4, DWORD e
#define A6 A5, DWORD f
#define A9 A6, DWORD g, DWORD h, DWORD i
#define RET(name, args, hr) static HRESULT WINAPI name(args) { return hr; }

RET(uninit1, A1, DPERR_UNINITIALIZED)
RET(uninit2, A2, DPERR_UNINITIALIZED)
RET(uninit3, A3, DPERR_UNINITIALIZED)
RET(uninit4, A4, DPERR_UNINITIALIZED)
RET(uninit5, A5, DPERR_UNINITIALIZED)
RET(uninit6, A6, DPERR_UNINITIALIZED)
RET(uninit9, A9, DPERR_UNINITIALIZED)
RET(ok0, A0, DP_OK)
RET(ok2, A2, DP_OK)
RET(ok3, A3, DP_OK)
RET(ok4, A4, DP_OK)
RET(already1, A1, DPERR_ALREADYINITIALIZED)
RET(unavail2, A2, DPERR_UNAVAILABLE)
RET(unavail4, A4, DPERR_UNAVAILABLE)
RET(unavail6, A6, DPERR_UNAVAILABLE)
RET(notlob1, A1, DPERR_NOTLOBBIED)
RET(notlob3, A3, DPERR_NOTLOBBIED)
RET(notlob4, A4, DPERR_NOTLOBBIED)
RET(notlob5, A5, DPERR_NOTLOBBIED)

static ULONG addref(struct dpobj *o) { return InterlockedIncrement(&o->ref); }
static ULONG release(struct dpobj *o)
{
    LONG n = InterlockedDecrement(&o->ref);
    if (!n) {
        HeapFree(GetProcessHeap(), 0, o);
        InterlockedDecrement(&objects);
    }
    return n;
}
#define OBJ1(t) ((struct dpobj *)(t))
#define OBJ2(t) ((struct dpobj *)((char *)(t) - offsetof(struct dpobj, face2)))
static ULONG WINAPI o1_addref(void *t) { return addref(OBJ1(t)); }
static ULONG WINAPI o1_release(void *t) { return release(OBJ1(t)); }
static ULONG WINAPI o2_addref(void *t) { return addref(OBJ2(t)); }
static ULONG WINAPI o2_release(void *t) { return release(OBJ2(t)); }

static HRESULT WINAPI dp1_qi(void *t, REFIID r, void **out);
static HRESULT WINAPI dp_qi(void *t, REFIID r, void **out);
static HRESULT WINAPI lob_qi(void *t, REFIID r, void **out);

/* IDirectPlay (DirectX 1, 2) */
static const void *const dp1_vt[] = {
    dp1_qi, o1_addref, o1_release,
    uninit2,    /* AddPlayerToGroup */
    ok0,        /* Close */
    uninit4,    /* CreatePlayer */
    uninit3,    /* CreateGroup */
    uninit2,    /* DeletePlayerFromGroup */
    uninit1,    /* DestroyPlayer */
    uninit1,    /* DestroyGroup */
    uninit1,    /* EnableNewPlayers */
    uninit4,    /* EnumGroupPlayers */
    uninit4,    /* EnumGroups */
    uninit4,    /* EnumPlayers */
    uninit5,    /* EnumSessions */
    uninit1,    /* GetCaps */
    uninit2,    /* GetMessageCount */
    uninit2,    /* GetPlayerCaps */
    uninit5,    /* GetPlayerName */
    already1,   /* Initialize */
    uninit1,    /* Open */
    uninit5,    /* Receive */
    uninit1,    /* SaveSession */
    uninit5,    /* Send */
    uninit3,    /* SetPlayerName */
};

/* IDirectPlay2, 3 and 4, A and W: each one extends the one before */
static const void *const dp_vt[] = {
    dp_qi, o2_addref, o2_release,
    /* IDirectPlay2 */
    uninit2,    /* AddPlayerToGroup */
    ok0,        /* Close */
    uninit5,    /* CreateGroup */
    uninit6,    /* CreatePlayer */
    uninit2,    /* DeletePlayerFromGroup */
    uninit1,    /* DestroyGroup */
    uninit1,    /* DestroyPlayer */
    uninit5,    /* EnumGroupPlayers */
    uninit4,    /* EnumGroups */
    uninit4,    /* EnumPlayers */
    uninit5,    /* EnumSessions */
    uninit2,    /* GetCaps */
    uninit4,    /* GetGroupData */
    uninit3,    /* GetGroupName */
    uninit2,    /* GetMessageCount */
    uninit3,    /* GetPlayerAddress */
    uninit3,    /* GetPlayerCaps */
    uninit4,    /* GetPlayerData */
    uninit3,    /* GetPlayerName */
    uninit2,    /* GetSessionDesc */
    already1,   /* Initialize */
    uninit2,    /* Open */
    uninit5,    /* Receive */
    uninit5,    /* Send */
    uninit4,    /* SetGroupData */
    uninit3,    /* SetGroupName */
    uninit4,    /* SetPlayerData */
    uninit3,    /* SetPlayerName */
    uninit2,    /* SetSessionDesc */
    /* IDirectPlay3 */
    uninit2,    /* AddGroupToGroup */
    uninit6,    /* CreateGroupInGroup */
    uninit2,    /* DeleteGroupFromGroup */
    ok4,        /* EnumConnections: no service providers */
    uninit5,    /* EnumGroupsInGroup */
    uninit4,    /* GetGroupConnectionSettings */
    unavail2,   /* InitializeConnection */
    uninit4,    /* SecureOpen */
    uninit4,    /* SendChatMessage */
    uninit3,    /* SetGroupConnectionSettings */
    uninit2,    /* StartSession */
    uninit2,    /* GetGroupFlags */
    uninit2,    /* GetGroupParent */
    uninit4,    /* GetPlayerAccount */
    uninit2,    /* GetPlayerFlags */
    /* IDirectPlay4 */
    uninit2,    /* GetGroupOwner */
    uninit2,    /* SetGroupOwner */
    uninit9,    /* SendEx */
    uninit5,    /* GetMessageQueue */
    uninit2,    /* CancelMessage */
    uninit3,    /* CancelPriority */
};

/* IDirectPlayLobby, 2 and 3, A and W */
static const void *const lob_vt[] = {
    lob_qi, o1_addref, o1_release,
    notlob3,    /* Connect */
    unavail6,   /* CreateAddress */
    unavail4,   /* EnumAddress */
    ok4,        /* EnumAddressTypes: none */
    ok3,        /* EnumLocalApplications: none */
    notlob3,    /* GetConnectionSettings */
    notlob5,    /* ReceiveLobbyMessage */
    unavail4,   /* RunApplication */
    notlob4,    /* SendLobbyMessage */
    notlob3,    /* SetConnectionSettings */
    notlob3,    /* SetLobbyMessageEvent */
    /* IDirectPlayLobby2 */
    unavail4,   /* CreateCompoundAddress */
    /* IDirectPlayLobby3 */
    notlob4,    /* ConnectEx */
    ok2,        /* RegisterApplication: nobody would launch it */
    ok2,        /* UnregisterApplication */
    notlob1,    /* WaitForConnectionSettings */
};

static struct dpobj *new_obj(const void *const *face1, const void *const *face2)
{
    struct dpobj *o = HeapAlloc(GetProcessHeap(), 0, sizeof *o);
    if (!o)
        return NULL;
    o->face1 = face1;
    o->face2 = face2;
    o->ref = 1;
    InterlockedIncrement(&objects);
    return o;
}

static const IID *const dp_iids[] = { &IID_IDirectPlay2, &IID_IDirectPlay2A, &IID_IDirectPlay3, &IID_IDirectPlay3A,
                                      &IID_IDirectPlay4, &IID_IDirectPlay4A };
static const IID *const lob_iids[] = { &IID_IDirectPlayLobby, &IID_IDirectPlayLobbyA, &IID_IDirectPlayLobby2,
                                       &IID_IDirectPlayLobby2A, &IID_IDirectPlayLobby3, &IID_IDirectPlayLobby3A };

static int one_of(REFIID r, const IID *const *iids, int n)
{
    for (int i = 0; i < n; i++)
        if (IsEqualGUID(r, iids[i]))
            return 1;
    return 0;
}

/* IUnknown is the IDirectPlay2 face */
static HRESULT dp_query(struct dpobj *o, REFIID r, void **out)
{
    if (!out)
        return DPERR_INVALIDPARAMS;
    *out = NULL;
    if (IsEqualGUID(r, &IID_IDirectPlay))
        *out = &o->face1;
    else if (IsEqualGUID(r, &IID_IUnknown) || one_of(r, dp_iids, 6))
        *out = &o->face2;
    else
        return E_NOINTERFACE;
    addref(o);
    return S_OK;
}
static HRESULT WINAPI dp1_qi(void *t, REFIID r, void **out) { return dp_query(OBJ1(t), r, out); }
static HRESULT WINAPI dp_qi(void *t, REFIID r, void **out) { return dp_query(OBJ2(t), r, out); }
static HRESULT WINAPI lob_qi(void *t, REFIID r, void **out)
{
    if (!out)
        return DPERR_INVALIDPARAMS;
    *out = NULL;
    if (!IsEqualGUID(r, &IID_IUnknown) && !one_of(r, lob_iids, 6))
        return E_NOINTERFACE;
    *out = t;
    addref(OBJ1(t));
    return S_OK;
}

/* ------------------------------------------------------------- exports */

LONG gdwDPlaySPRefCount;

/* GUID_NULL makes an object without a service provider; any other GUID
 * names a provider, and there are none */
EXPORT HRESULT WINAPI DirectPlayCreate(LPGUID sp, LPDIRECTPLAY *out, IUnknown *outer)
{
    if (!out)
        return DPERR_INVALIDPARAMS;
    *out = NULL;
    if (outer)
        return CLASS_E_NOAGGREGATION;
    if (!sp)
        return DPERR_INVALIDPARAMS;
    static const GUID null_guid;
    if (!IsEqualGUID(sp, &null_guid))
        return DPERR_UNAVAILABLE;
    struct dpobj *o = new_obj(dp1_vt, dp_vt);
    if (!o)
        return DPERR_OUTOFMEMORY;
    *out = (LPDIRECTPLAY)&o->face1;
    return DP_OK;
}

EXPORT HRESULT WINAPI DirectPlayEnumerateA(LPDPENUMDPCALLBACKA cb, LPVOID ctx) { return cb ? DP_OK : DPERR_INVALIDPARAMS; }
EXPORT HRESULT WINAPI DirectPlayEnumerateW(LPDPENUMDPCALLBACKW cb, LPVOID ctx) { return cb ? DP_OK : DPERR_INVALIDPARAMS; }
EXPORT HRESULT WINAPI DirectPlayEnumerate(LPDPENUMDPCALLBACKA cb, LPVOID ctx) { return DirectPlayEnumerateA(cb, ctx); }

static HRESULT lobby_create(LPVOID *out, IUnknown *outer, LPVOID data, DWORD size)
{
    if (!out)
        return DPERR_INVALIDPARAMS;
    *out = NULL;
    if (outer)
        return CLASS_E_NOAGGREGATION;
    if (data || size)
        return DPERR_INVALIDPARAMS;
    struct dpobj *o = new_obj(lob_vt, NULL);
    if (!o)
        return DPERR_OUTOFMEMORY;
    *out = &o->face1;
    return DP_OK;
}
EXPORT HRESULT WINAPI DirectPlayLobbyCreateA(LPGUID sp, LPDIRECTPLAYLOBBYA *out, IUnknown *outer, LPVOID data, DWORD size)
{
    return lobby_create((void **)out, outer, data, size);
}
EXPORT HRESULT WINAPI DirectPlayLobbyCreateW(LPGUID sp, LPDIRECTPLAYLOBBY *out, IUnknown *outer, LPVOID data, DWORD size)
{
    return lobby_create((void **)out, outer, data, size);
}

/* ------------------------------------------------------------------ COM */

struct factory {
    const void *const *vt;
    int lobby;                  /* what it makes */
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
static LONG locks;
static ULONG WINAPI f_addref(void *t) { return 2; }
static ULONG WINAPI f_release(void *t) { return 1; }
static HRESULT WINAPI f_create(void *t, IUnknown *outer, REFIID r, void **out)
{
    *out = NULL;
    if (outer)
        return CLASS_E_NOAGGREGATION;
    int lobby = ((struct factory *)t)->lobby;
    struct dpobj *o = lobby ? new_obj(lob_vt, NULL) : new_obj(dp1_vt, dp_vt);
    if (!o)
        return E_OUTOFMEMORY;
    HRESULT hr = lobby ? lob_qi(&o->face1, r, out) : dp_query(o, r, out);
    release(o);
    return hr;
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
static struct factory fac_dp = { fac_vt, 0 }, fac_lobby = { fac_vt, 1 };

EXPORT HRESULT WINAPI DllGetClassObject(REFCLSID c, REFIID r, LPVOID *out)
{
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (IsEqualGUID(c, &CLSID_DirectPlay))
        return f_qi(&fac_dp, r, out);
    if (IsEqualGUID(c, &CLSID_DirectPlayLobby))
        return f_qi(&fac_lobby, r, out);
    return CLASS_E_CLASSNOTAVAILABLE;
}

EXPORT HRESULT WINAPI DllCanUnloadNow(void) { return objects || locks ? S_FALSE : S_OK; }

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }
