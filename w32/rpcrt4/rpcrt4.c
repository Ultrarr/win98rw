/* RPCRT4.DLL for win98rw: the RPC run time, as far as programs of the
 * Windows 98 era need it without a network or a second process to call.
 *
 * - UUIDs: UuidCreate (random, version 4), UuidCreateNil, UuidIsNil,
 *   UuidEqual, UuidCompare, UuidToStringA, UuidFromStringA,
 *   RpcStringFreeA. Installers and COM servers make GUIDs with them.
 * - The proxy/stub DLL entry points that MIDL's dlldata.c calls from a
 *   COM server's DllRegisterServer, DllGetClassObject and DllCanUnloadNow
 *   (NdrDllRegisterProxy and the others). win98rw's COM runs servers in
 *   the caller's process only, so no interface is ever marshalled:
 *   registering succeeds and writes nothing, and the proxy/stub factory is
 *   not available.
 * - RpcRaiseException raises the status as a non-continuable exception.
 *
 * The NDR marshalling engine (the Ndr*Marshall/Unmarshall calls a proxy
 * makes) is not here: no proxy is ever created to call it. Written from
 * the Platform SDK documentation of these functions and of the UUID
 * string format (RFC 4122).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define _RPCRT4_                /* our own exports, not imports */
#include "../lib/mini.h"
#include <rpc.h>

#pragma GCC diagnostic ignored "-Wunused-parameter"

/* ------------------------------------------------------------- UUIDs */

static u32 seed[4];

static u32 rnd(void)    /* xorshift128 */
{
    if (!(seed[0] | seed[1] | seed[2] | seed[3])) {
        u32 lo, hi;
        __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
        SYSTEMTIME st;
        GetLocalTime(&st);
        seed[0] = lo ^ GetTickCount();
        seed[1] = hi ^ GetCurrentProcessId() * 2654435761u;
        seed[2] = (u32)st.wMilliseconds << 22 ^ st.wSecond << 16 ^ st.wMinute << 8 ^ st.wHour ^ 0x9E3779B9;
        seed[3] = (u32)(UINT_PTR)&lo ^ 0x6A09E667;
    }
    u32 t = seed[3], s = seed[0];
    seed[3] = seed[2]; seed[2] = seed[1]; seed[1] = s;
    t ^= t << 11; t ^= t >> 8;
    return seed[0] = t ^ s ^ (s >> 19);
}

EXPORT RPC_STATUS RPC_ENTRY UuidCreate(UUID *u)
{
    if (!u)
        return RPC_S_INVALID_ARG;
    u32 *w = (u32 *)u;
    for (int i = 0; i < 4; i++)
        w[i] = rnd();
    u->Data3 = (unsigned short)((u->Data3 & 0x0FFF) | 0x4000);     /* version 4: random */
    u->Data4[0] = (unsigned char)((u->Data4[0] & 0x3F) | 0x80);     /* RFC 4122 variant */
    return RPC_S_OK;
}

EXPORT RPC_STATUS RPC_ENTRY UuidCreateSequential(UUID *u) { return UuidCreate(u); }

EXPORT RPC_STATUS RPC_ENTRY UuidCreateNil(UUID *u)
{
    memset(u, 0, sizeof *u);
    return RPC_S_OK;
}

static const UUID nil;

EXPORT int RPC_ENTRY UuidIsNil(UUID *u, RPC_STATUS *st)
{
    if (st) *st = RPC_S_OK;
    return !u || !memcmp(u, &nil, sizeof nil);
}

EXPORT signed int RPC_ENTRY UuidCompare(UUID *a, UUID *b, RPC_STATUS *st)
{
    if (st) *st = RPC_S_OK;
    if (!a) a = (UUID *)&nil;
    if (!b) b = (UUID *)&nil;
    if (a->Data1 != b->Data1) return a->Data1 < b->Data1 ? -1 : 1;
    if (a->Data2 != b->Data2) return a->Data2 < b->Data2 ? -1 : 1;
    if (a->Data3 != b->Data3) return a->Data3 < b->Data3 ? -1 : 1;
    for (int i = 0; i < 8; i++)
        if (a->Data4[i] != b->Data4[i]) return a->Data4[i] < b->Data4[i] ? -1 : 1;
    return 0;
}

EXPORT int RPC_ENTRY UuidEqual(UUID *a, UUID *b, RPC_STATUS *st) { return !UuidCompare(a, b, st); }

EXPORT unsigned short RPC_ENTRY UuidHash(UUID *u, RPC_STATUS *st)
{
    if (st) *st = RPC_S_OK;
    if (!u) return 0;
    const u8 *p = (const u8 *)u;
    u32 h = 0;
    for (int i = 0; i < 16; i++)
        h = h * 31 + p[i];
    return (unsigned short)(h ^ h >> 16);
}

/* "xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx", lower case, in a block that
 * RpcStringFreeA frees */
EXPORT RPC_STATUS RPC_ENTRY UuidToStringA(const UUID *u, RPC_CSTR *out)
{
    if (!out)
        return RPC_S_INVALID_ARG;
    char *s = HeapAlloc(GetProcessHeap(), 0, 37);
    if (!s)
        return RPC_S_OUT_OF_MEMORY;
    const UUID *g = u ? u : &nil;
    snprintf_(s, 37, "%08lx-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x", (unsigned long)g->Data1, g->Data2, g->Data3,
              g->Data4[0], g->Data4[1], g->Data4[2], g->Data4[3], g->Data4[4], g->Data4[5], g->Data4[6], g->Data4[7]);
    *out = (RPC_CSTR)s;
    return RPC_S_OK;
}

static int hexv(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* NULL or "" is the nil UUID */
EXPORT RPC_STATUS RPC_ENTRY UuidFromStringA(RPC_CSTR str, UUID *u)
{
    const char *s = (const char *)str;
    if (!s || !*s)
        return UuidCreateNil(u);
    if (strlen(s) != 36)
        return RPC_S_INVALID_STRING_UUID;
    u8 b[16];
    int k = 0;
    for (int i = 0; i < 36;) {
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (s[i++] != '-')
                return RPC_S_INVALID_STRING_UUID;
            continue;
        }
        int h = hexv(s[i]), l = hexv(s[i + 1]);
        if (h < 0 || l < 0)
            return RPC_S_INVALID_STRING_UUID;
        b[k++] = (u8)(h << 4 | l);
        i += 2;
    }
    u->Data1 = (unsigned long)b[0] << 24 | (unsigned long)b[1] << 16 | (unsigned long)b[2] << 8 | b[3];
    u->Data2 = (unsigned short)(b[4] << 8 | b[5]);
    u->Data3 = (unsigned short)(b[6] << 8 | b[7]);
    memcpy(u->Data4, b + 8, 8);
    return RPC_S_OK;
}

EXPORT RPC_STATUS RPC_ENTRY RpcStringFreeA(RPC_CSTR *s)
{
    if (s && *s) {
        HeapFree(GetProcessHeap(), 0, *s);
        *s = NULL;
    }
    return RPC_S_OK;
}

/* --------------------------------------------- proxy/stub DLL entries */

EXPORT HRESULT RPC_ENTRY NdrDllRegisterProxy(HMODULE m, const void *info, const CLSID *cls) { return S_OK; }
EXPORT HRESULT RPC_ENTRY NdrDllUnregisterProxy(HMODULE m, const void *info, const CLSID *cls) { return S_OK; }

EXPORT HRESULT RPC_ENTRY NdrDllGetClassObject(REFCLSID cls, REFIID iid, void **out, const void *info,
                                              const CLSID *own, void *factory)
{
    if (out)
        *out = NULL;
    return CLASS_E_CLASSNOTAVAILABLE;
}

EXPORT HRESULT RPC_ENTRY NdrDllCanUnloadNow(void *factory) { return S_OK; }

/* an exception code from a proxy call as an HRESULT */
EXPORT HRESULT RPC_ENTRY NdrProxyErrorHandler(DWORD code)
{
    if ((LONG)code < 0)
        return (HRESULT)code;
    return code ? (HRESULT)(0x80070000u | (code & 0xFFFF)) : E_FAIL;
}

EXPORT void RPC_ENTRY RpcRaiseException(RPC_STATUS st)
{
    RaiseException((DWORD)st, EXCEPTION_NONCONTINUABLE, 0, NULL);
    ExitProcess((UINT)st);      /* a handler may not continue it */
}

EXPORT BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }
