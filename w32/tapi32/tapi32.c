/* TAPI32.DLL for win98rw: the Telephony API of a system without a
 * telephony device. win98rw has no modems and no telephony providers, so
 * the DLL answers as Windows 98 SE does with no modem installed and no
 * location entered: applications register, there are 0 lines and 0
 * phones, every device number is wrong and no line, call or phone handle
 * is valid. Games import it for modem play next to their other modes
 * (StarCraft 1.16.1's STANDARD.SNP, which a game against the computer
 * loads too). Written from the TAPI 2.0 documentation; the error codes
 * were measured on Windows 98 SE (docs/cleanroom/tapi.md).
 *
 * The DLL lies outside the shared area: which applications have
 * registered is each process's own matter.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "../lib/mini.h"

#pragma GCC diagnostic ignored "-Wunused-parameter"

/* <tapi.h> is not used: its prototypes give each parameter its type, and
 * the calls below that need a device look at the first one only */
#define LINEERR_BADDEVICEID             0x80000002
#define LINEERR_INCOMPATIBLEAPIVERSION  0x8000000C
#define LINEERR_INIFILECORRUPT          0x8000000E
#define LINEERR_INVALAPPHANDLE          0x80000014
#define LINEERR_INVALCALLHANDLE         0x80000018
#define LINEERR_INVALCOUNTRYCODE        0x80000022
#define LINEERR_INVALLINEHANDLE         0x8000002B
#define LINEERR_INVALPARAM              0x80000032
#define LINEERR_INVALPOINTER            0x80000035
#define LINEERR_LINEMAPPERFAILED        0x80000040
#define LINEERR_NOMEM                   0x80000044
#define LINEERR_NOTREGISTERED           0x80000047
#define LINEERR_OPERATIONFAILED         0x80000048
#define LINEERR_STRUCTURETOOSMALL       0x8000004D
#define LINEERR_UNINITIALIZED           0x80000050
#define LINEERR_INVALFEATURE            0x80000055
#define PHONEERR_BADDEVICEID            0x90000002
#define PHONEERR_INCOMPATIBLEAPIVERSION 0x90000003
#define PHONEERR_INVALAPPHANDLE         0x90000007
#define PHONEERR_INVALPARAM             0x90000012
#define PHONEERR_INVALPHONEHANDLE       0x90000013
#define PHONEERR_INVALPOINTER           0x90000015
#define PHONEERR_NOMEM                  0x9000001A
#define PHONEERR_OPERATIONFAILED        0x9000001C
#define PHONEERR_OPERATIONUNAVAIL       0x9000001D
#define PHONEERR_STRUCTURETOOSMALL      0x90000021
#define PHONEERR_UNINITIALIZED          0x90000022
#define TAPIERR_NOREQUESTRECIPIENT      (-2)
#define TAPIERR_INVALWINDOWHANDLE       (-5)
#define TAPIERR_REQUESTFAILED           (-16)
#define LINEMAPPER                      0xFFFFFFFF

/* LINEINITIALIZEEXPARAMS and PHONEINITIALIZEEXPARAMS */
struct init_ex {
    DWORD total, needed, used, options;
    HANDLE handle;                  /* the event given out */
    DWORD key;
};
enum { OPT_WINDOW = 1, OPT_EVENT = 2, OPT_PORT = 3 };

/* a registered application: its address is the handle */
struct app {
    struct app *next;
    HANDLE event;                   /* messages through an event */
    int requests;                   /* a recipient of dialing requests */
};
enum { LINE, PHONE };
static struct app *apps[2];
static CRITICAL_SECTION lock;

static struct app *app_find(int kind, HANDLE h)
{
    struct app *a;
    EnterCriticalSection(&lock);
    for (a = apps[kind]; a && a != (struct app *)h; a = a->next)
        ;
    LeaveCriticalSection(&lock);
    return a;
}

static LONG app_new(int kind, HANDLE *out, HANDLE event)
{
    struct app *a = mem_alloc(sizeof *a);
    if (!a)
        return (LONG)(kind == LINE ? LINEERR_NOMEM : PHONEERR_NOMEM);
    a->event = event;
    EnterCriticalSection(&lock);
    a->next = apps[kind];
    apps[kind] = a;
    LeaveCriticalSection(&lock);
    if (out)
        *out = a;
    return 0;
}

/* what a call on a device, an open line, a call or a phone gives */
static LONG line_error(DWORD e) { return (LONG)(apps[LINE] ? e : LINEERR_UNINITIALIZED); }
static LONG phone_error(DWORD e) { return (LONG)(apps[PHONE] ? e : PHONEERR_UNINITIALIZED); }

static LONG app_error(int kind, HANDLE h, DWORD e)
{
    if (!app_find(kind, h))
        e = kind == LINE ? LINEERR_INVALAPPHANDLE : PHONEERR_INVALAPPHANDLE;
    return kind == LINE ? line_error(e) : phone_error(e);
}

static LONG initialize(int kind, HANDLE *out, HINSTANCE inst, void *cb, DWORD *n)
{
    char name[MAX_PATH];
    if (!cb)
        return (LONG)(kind == LINE ? LINEERR_INVALPOINTER : PHONEERR_INVALPOINTER);
    if (inst && !GetModuleFileNameA(inst, name, sizeof name))
        return (LONG)(kind == LINE ? LINEERR_INVALPARAM : PHONEERR_INVALPARAM);
    LONG r = app_new(kind, out, NULL);
    if (!r && n)
        *n = 0;
    return r;
}

/* Version 2.0 is what Windows 98 SE speaks: anything newer gets that */
static LONG initialize_ex(int kind, HANDLE *out, HINSTANCE inst, void *cb, DWORD *n, DWORD *ver, struct init_ex *p)
{
    int line = kind == LINE;
    if (ver && *ver < 0x20000)
        return (LONG)(line ? LINEERR_INCOMPATIBLEAPIVERSION : PHONEERR_INCOMPATIBLEAPIVERSION);
    if (p && p->total < sizeof *p)
        return (LONG)(line ? LINEERR_STRUCTURETOOSMALL : PHONEERR_STRUCTURETOOSMALL);
    DWORD how = p ? p->options & 3 : OPT_WINDOW;
    if (how == OPT_PORT)            /* no completion ports on Windows 98 */
        return (LONG)(line ? LINEERR_INVALFEATURE : PHONEERR_OPERATIONUNAVAIL);
    HANDLE event = NULL;
    LONG r;
    if (how == OPT_EVENT) {
        if (!(event = CreateEventA(NULL, TRUE, FALSE, NULL)))
            return (LONG)(line ? LINEERR_NOMEM : PHONEERR_NOMEM);
        r = app_new(kind, out, event);
        if (r)
            CloseHandle(event);
        if (!r && n)
            *n = 0;
    } else
        r = initialize(kind, out, inst, cb, n);
    if (r)
        return r;
    if (ver)
        *ver = 0x20000;
    if (p) {
        p->needed = p->used = sizeof *p;
        if (event)
            p->handle = event;
    }
    return 0;
}

static LONG app_end(int kind, HANDLE h)
{
    struct app **l, *a;
    EnterCriticalSection(&lock);
    for (l = &apps[kind]; *l && *l != (struct app *)h; l = &(*l)->next)
        ;
    if ((a = *l))
        *l = a->next;
    LeaveCriticalSection(&lock);
    if (!a)
        return app_error(kind, h, 0);
    if (a->event) {
        SetEvent(a->event);         /* a thread in lineGetMessage */
        CloseHandle(a->event);
    }
    mem_free(a);
    return 0;
}

/* Without a device there is never a message: the wait ends with the time
 * or with the application */
static LONG get_message(int kind, HANDLE h, DWORD ms)
{
    struct app *a = app_find(kind, h);
    if (a && a->event)
        WaitForSingleObject(a->event, ms);
    a = app_find(kind, h);
    if (!a || !a->event)
        return (LONG)(kind == LINE ? LINEERR_INVALAPPHANDLE : PHONEERR_INVALAPPHANDLE);
    return (LONG)(kind == LINE ? LINEERR_OPERATIONFAILED : PHONEERR_OPERATIONFAILED);
}

EXPORT LONG WINAPI lineInitialize(HANDLE *a, HINSTANCE i, void *cb, LPCSTR name, DWORD *n) { return initialize(LINE, a, i, cb, n); }
EXPORT LONG WINAPI lineInitializeExA(HANDLE *a, HINSTANCE i, void *cb, LPCSTR name, DWORD *n, DWORD *v, struct init_ex *p) { return initialize_ex(LINE, a, i, cb, n, v, p); }
EXPORT LONG WINAPI lineInitializeExW(HANDLE *a, HINSTANCE i, void *cb, LPCWSTR name, DWORD *n, DWORD *v, struct init_ex *p) { return initialize_ex(LINE, a, i, cb, n, v, p); }
EXPORT LONG WINAPI lineShutdown(HANDLE a) { return app_end(LINE, a); }
EXPORT LONG WINAPI lineGetMessage(HANDLE a, void *m, DWORD ms) { return get_message(LINE, a, ms); }
EXPORT LONG WINAPI phoneInitialize(HANDLE *a, HINSTANCE i, void *cb, LPCSTR name, DWORD *n) { return initialize(PHONE, a, i, cb, n); }
EXPORT LONG WINAPI phoneInitializeExA(HANDLE *a, HINSTANCE i, void *cb, LPCSTR name, DWORD *n, DWORD *v, struct init_ex *p) { return initialize_ex(PHONE, a, i, cb, n, v, p); }
EXPORT LONG WINAPI phoneInitializeExW(HANDLE *a, HINSTANCE i, void *cb, LPCWSTR name, DWORD *n, DWORD *v, struct init_ex *p) { return initialize_ex(PHONE, a, i, cb, n, v, p); }
EXPORT LONG WINAPI phoneShutdown(HANDLE a) { return app_end(PHONE, a); }
EXPORT LONG WINAPI phoneGetMessage(HANDLE a, void *m, DWORD ms) { return get_message(PHONE, a, ms); }

/* The calls that need a device. The number is that of the parameters; the first decides.
 * ANS: the three names of a call with text, AW: the two of a newer one. */
#define P1 DWORD a
#define P2 P1, DWORD b
#define P3 P2, DWORD c
#define P4 P3, DWORD d
#define P5 P4, DWORD e
#define P6 P5, DWORD f
#define P7 P6, DWORD g
#define P9 P7, DWORD h, DWORD i
#define P10 P9, DWORD j
#define P12 P10, DWORD k, DWORD l
#define ONE(name, n, r) EXPORT LONG WINAPI name(P##n) { return r; }
#define AW(name, n, r) ONE(name##A, n, r) ONE(name##W, n, r)
#define ANS(name, n, r) ONE(name, n, r) AW(name, n, r)
#define ON_CALL line_error(LINEERR_INVALCALLHANDLE)
#define ON_LINE line_error(LINEERR_INVALLINEHANDLE)
#define ON_DEVICE line_error(LINEERR_BADDEVICEID)
#define ON_APP app_error(LINE, (HANDLE)a, LINEERR_BADDEVICEID)
#define ON_PHONE phone_error(PHONEERR_INVALPHONEHANDLE)
#define ON_PHONE_DEVICE phone_error(PHONEERR_BADDEVICEID)
#define ON_PHONE_APP app_error(PHONE, (HANDLE)a, PHONEERR_BADDEVICEID)

ONE(lineAccept, 3, ON_CALL)
ONE(lineAddToConference, 2, ON_CALL)
ONE(lineAnswer, 3, ON_CALL)
ANS(lineBlindTransfer, 3, ON_CALL)
ONE(lineCompleteCall, 4, ON_CALL)
ONE(lineCompleteTransfer, 4, ON_CALL)
ONE(lineDeallocateCall, 1, ON_CALL)
ANS(lineDial, 3, ON_CALL)
ONE(lineDrop, 3, ON_CALL)
ANS(lineGatherDigits, 7, ON_CALL)
ANS(lineGenerateDigits, 4, ON_CALL)
ONE(lineGenerateTone, 5, ON_CALL)
ANS(lineGetCallInfo, 2, ON_CALL)
ONE(lineGetCallStatus, 2, ON_CALL)
ONE(lineGetConfRelatedCalls, 2, ON_CALL)
ANS(lineHandoff, 3, ON_CALL)
ONE(lineHold, 1, ON_CALL)
ONE(lineMonitorDigits, 2, ON_CALL)
ONE(lineMonitorMedia, 2, ON_CALL)
ONE(lineMonitorTones, 3, ON_CALL)
ANS(linePrepareAddToConference, 3, ON_CALL)
ANS(lineRedirect, 3, ON_CALL)
ONE(lineReleaseUserUserInfo, 1, ON_CALL)
ONE(lineRemoveFromConference, 1, ON_CALL)
ONE(lineSecureCall, 1, ON_CALL)
ONE(lineSendUserUserInfo, 3, ON_CALL)
ONE(lineSetAppSpecific, 2, ON_CALL)
ONE(lineSetCallData, 3, ON_CALL)
ONE(lineSetCallParams, 5, ON_CALL)
ONE(lineSetCallPrivilege, 2, ON_CALL)
ONE(lineSetCallQualityOfService, 5, ON_CALL)
ONE(lineSetCallTreatment, 2, ON_CALL)
ONE(lineSetMediaMode, 2, ON_CALL)
ANS(lineSetupTransfer, 3, ON_CALL)
ONE(lineSwapHold, 2, ON_CALL)
ONE(lineUnhold, 1, ON_CALL)

ONE(lineAgentSpecific, 5, ON_LINE)
ONE(lineClose, 1, ON_LINE)
ONE(lineDevSpecific, 5, ON_LINE)
ONE(lineDevSpecificFeature, 4, ON_LINE)
ANS(lineForward, 7, ON_LINE)
ANS(lineGetAddressID, 5, ON_LINE)
ANS(lineGetAddressStatus, 3, ON_LINE)
AW(lineGetAgentActivityList, 3, ON_LINE)
AW(lineGetAgentGroupList, 3, ON_LINE)
AW(lineGetAgentStatus, 3, ON_LINE)
ANS(lineGetID, 6, ON_LINE)
ANS(lineGetLineDevStatus, 2, ON_LINE)
ONE(lineGetNewCalls, 4, ON_LINE)
ONE(lineGetNumRings, 3, ON_LINE)
ONE(lineGetStatusMessages, 3, ON_LINE)
ANS(lineMakeCall, 5, ON_LINE)
ANS(linePark, 4, ON_LINE)
ANS(linePickup, 5, ON_LINE)
ONE(lineProxyMessage, 6, ON_LINE)
ONE(lineProxyResponse, 3, ON_LINE)
ONE(lineSetAgentActivity, 3, ON_LINE)
ONE(lineSetAgentGroup, 3, ON_LINE)
ONE(lineSetAgentState, 4, ON_LINE)
ONE(lineSetLineDevStatus, 3, ON_LINE)
ONE(lineSetMediaControl, 12, ON_LINE)
ONE(lineSetNumRings, 3, ON_LINE)
ONE(lineSetStatusMessages, 3, ON_LINE)
ONE(lineSetTerminal, 7, ON_LINE)
ANS(lineSetupConference, 6, ON_LINE)
ONE(lineUncompleteCall, 2, ON_LINE)
ANS(lineUnpark, 4, ON_LINE)

ANS(lineConfigDialog, 3, ON_DEVICE)
ANS(lineConfigDialogEdit, 6, ON_DEVICE)
ANS(lineGetDevConfig, 3, ON_DEVICE)
ANS(lineGetIcon, 3, ON_DEVICE)
ANS(lineSetDevConfig, 4, ON_DEVICE)

ANS(lineGetAddressCaps, 6, ON_APP)
AW(lineGetAgentCaps, 5, ON_APP)
ANS(lineGetDevCaps, 5, ON_APP)
ONE(lineNegotiateAPIVersion, 6, ON_APP)
ONE(lineNegotiateExtVersion, 6, ON_APP)
ANS(lineOpen, 9, b == LINEMAPPER ? (LONG)LINEERR_LINEMAPPERFAILED : ON_APP)

ONE(phoneClose, 1, ON_PHONE)
ONE(phoneDevSpecific, 3, ON_PHONE)
ANS(phoneGetButtonInfo, 3, ON_PHONE)
ONE(phoneGetData, 4, ON_PHONE)
ONE(phoneGetDisplay, 2, ON_PHONE)
ONE(phoneGetGain, 3, ON_PHONE)
ONE(phoneGetHookSwitch, 2, ON_PHONE)
ANS(phoneGetID, 3, ON_PHONE)
ONE(phoneGetLamp, 3, ON_PHONE)
ONE(phoneGetRing, 3, ON_PHONE)
ANS(phoneGetStatus, 2, ON_PHONE)
ONE(phoneGetStatusMessages, 4, ON_PHONE)
ONE(phoneGetVolume, 3, ON_PHONE)
ANS(phoneSetButtonInfo, 3, ON_PHONE)
ONE(phoneSetData, 4, ON_PHONE)
ONE(phoneSetDisplay, 5, ON_PHONE)
ONE(phoneSetGain, 3, ON_PHONE)
ONE(phoneSetHookSwitch, 3, ON_PHONE)
ONE(phoneSetLamp, 3, ON_PHONE)
ONE(phoneSetRing, 3, ON_PHONE)
ONE(phoneSetStatusMessages, 4, ON_PHONE)
ONE(phoneSetVolume, 3, ON_PHONE)

ANS(phoneConfigDialog, 3, ON_PHONE_DEVICE)
ANS(phoneGetIcon, 3, ON_PHONE_DEVICE)
ANS(phoneGetDevCaps, 5, ON_PHONE_APP)
ONE(phoneNegotiateAPIVersion, 6, ON_PHONE_APP)
ONE(phoneNegotiateExtVersion, 6, ON_PHONE_APP)
ONE(phoneOpen, 7, ON_PHONE_APP)

/* No location is entered (Windows 98 asks for it when the first modem is
 * installed): there is nothing to translate a number with. */
ANS(lineGetTranslateCaps, 3, (LONG)LINEERR_INIFILECORRUPT)
ANS(lineTranslateAddress, 7, (LONG)LINEERR_INIFILECORRUPT)
ANS(lineTranslateDialog, 5, (LONG)LINEERR_INIFILECORRUPT)
ONE(lineSetCurrentLocation, 2, (LONG)LINEERR_INIFILECORRUPT)
ANS(lineSetTollList, 4, (LONG)LINEERR_INIFILECORRUPT)

/* No providers, and none of Windows 98's can be added: they need its
 * telephony server and VCOMM */
ANS(lineAddProvider, 3, (LONG)LINEERR_OPERATIONFAILED)
ONE(lineConfigProvider, 2, (LONG)LINEERR_INVALPARAM)
ONE(lineRemoveProvider, 2, (LONG)LINEERR_INVALPARAM)

/* LINEPROVIDERLIST and LINECOUNTRYLIST: total, needed and used size, the
 * number of entries, their size and place */
static LONG empty_list(DWORD ver, DWORD *p)
{
    if (!p)
        return (LONG)LINEERR_INVALPOINTER;
    if (ver < 0x10003 || ver > 0x20000)
        return (LONG)LINEERR_INCOMPATIBLEAPIVERSION;
    if (p[0] < 24)
        return (LONG)LINEERR_STRUCTURETOOSMALL;
    p[1] = p[2] = 24;
    p[3] = p[4] = p[5] = 0;
    return 0;
}

ANS(lineGetProviderList, 2, empty_list(a, (DWORD *)b))

/* Windows 98 knows the countries' dialing rules: we have none */
static LONG country(DWORD id, DWORD ver, DWORD *p)
{
    LONG r = empty_list(ver, p);
    return !r && id ? (LONG)LINEERR_INVALCOUNTRYCODE : r;
}
ANS(lineGetCountry, 3, country(a, b, (DWORD *)c))

/* Requests to dial from other programs (tapiRequestMakeCall): a program
 * can register for them, but none are passed on */
EXPORT LONG WINAPI lineRegisterRequestRecipient(HANDLE h, DWORD reg, DWORD modes, DWORD on)
{
    struct app *a = app_find(LINE, h);
    if (!a)
        return app_error(LINE, h, 0);
    if (!on && !a->requests)
        return (LONG)LINEERR_OPERATIONFAILED;
    a->requests = on != 0;
    return 0;
}
ANS(lineGetRequest, 3, app_error(LINE, (HANDLE)a, LINEERR_NOTREGISTERED))
ANS(tapiRequestMakeCall, 4, TAPIERR_NOREQUESTRECIPIENT)
ANS(tapiRequestMediaCall, 10, TAPIERR_NOREQUESTRECIPIENT)
ONE(tapiRequestDrop, 2, TAPIERR_INVALWINDOWHANDLE)

EXPORT LONG WINAPI tapiGetLocationInfoA(LPSTR cc, LPSTR city)
{
    if (cc) *cc = 0;
    if (city) *city = 0;
    return TAPIERR_REQUESTFAILED;
}
EXPORT LONG WINAPI tapiGetLocationInfo(LPSTR cc, LPSTR city) { return tapiGetLocationInfoA(cc, city); }
EXPORT LONG WINAPI tapiGetLocationInfoW(LPWSTR cc, LPWSTR city)
{
    if (cc) *cc = 0;
    if (city) *city = 0;
    return TAPIERR_REQUESTFAILED;
}

/* Which program gets a call of a media mode or a request first: kept in
 * TELEPHON.INI, as Windows 95 does */
static void priority_key(char *key, const char *app, DWORD media, DWORD request)
{
    snprintf_(key, MAX_PATH + 24, "%s,%x,%x", path_base(app), media, request);
}

EXPORT LONG WINAPI lineSetAppPriorityA(LPCSTR app, DWORD media, void *ext, DWORD request, LPCSTR extname, DWORD priority)
{
    char key[MAX_PATH + 24], v[12];
    if (!app)
        return (LONG)LINEERR_INVALPOINTER;
    priority_key(key, app, media, request);
    snprintf_(v, sizeof v, "%u", priority);
    WritePrivateProfileStringA("HandoffPriorities", key, priority ? v : NULL, "TELEPHON.INI");
    return 0;
}
EXPORT LONG WINAPI lineGetAppPriorityA(LPCSTR app, DWORD media, void *ext, DWORD request, DWORD *extname, DWORD *priority)
{
    char key[MAX_PATH + 24];
    if (!app || !priority)
        return (LONG)LINEERR_INVALPOINTER;
    priority_key(key, app, media, request);
    *priority = GetPrivateProfileIntA("HandoffPriorities", key, 0, "TELEPHON.INI");
    return 0;
}
EXPORT LONG WINAPI lineSetAppPriority(LPCSTR a, DWORD m, void *e, DWORD r, LPCSTR n, DWORD p) { return lineSetAppPriorityA(a, m, e, r, n, p); }
EXPORT LONG WINAPI lineGetAppPriority(LPCSTR a, DWORD m, void *e, DWORD r, DWORD *n, DWORD *p) { return lineGetAppPriorityA(a, m, e, r, n, p); }
EXPORT LONG WINAPI lineSetAppPriorityW(LPCWSTR app, DWORD m, void *e, DWORD r, LPCWSTR n, DWORD p)
{
    char s[MAX_PATH];
    return lineSetAppPriorityA(app && WideCharToMultiByte(CP_ACP, 0, app, -1, s, sizeof s, NULL, NULL) ? s : NULL, m, e, r, NULL, p);
}
EXPORT LONG WINAPI lineGetAppPriorityW(LPCWSTR app, DWORD m, void *e, DWORD r, DWORD *n, DWORD *p)
{
    char s[MAX_PATH];
    return lineGetAppPriorityA(app && WideCharToMultiByte(CP_ACP, 0, app, -1, s, sizeof s, NULL, NULL) ? s : NULL, m, e, r, n, p);
}

EXPORT BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r)
{
    if (why == DLL_PROCESS_ATTACH)
        InitializeCriticalSection(&lock);
    return TRUE;
}
