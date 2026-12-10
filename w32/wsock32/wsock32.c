/* WSOCK32.DLL for win98rw: Windows Sockets 1.1 without a network.
 *
 * The system has no network stack (docs/PLAN.md: no networking). Programs
 * that link WinSock for optional features (Winamp's streaming, update
 * checks) must still load and run: WSAStartup succeeds with version 1.1,
 * the byte-order and address helpers work, and everything that would
 * touch the network fails with WSAENETDOWN (name lookups with
 * WSAHOST_NOT_FOUND). Ordinals are those of the WinSock 1.1 specification
 * (wsock32.def), since programs import WSOCK32 by ordinal.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define WINSOCK_API_LINKAGE
#include "../lib/mini.h"
#include <winsock.h>

static int last_err;

int WINAPI WSAGetLastError(void) { return last_err; }
void WINAPI WSASetLastError(int e) { last_err = e; }
static int fail(int e) { last_err = e; return SOCKET_ERROR; }
#define DOWN() fail(WSAENETDOWN)

int WINAPI WSAStartup(WORD ver, LPWSADATA d)
{
    if (!d)
        return WSAEFAULT;
    if (LOBYTE(ver) < 1)
        return WSAVERNOTSUPPORTED;
    memset(d, 0, sizeof *d);
    d->wVersion = MAKEWORD(1, 1);
    d->wHighVersion = MAKEWORD(1, 1);
    strncpy_(d->szDescription, "win98rw sockets (no network)", sizeof d->szDescription);
    strncpy_(d->szSystemStatus, "Not connected", sizeof d->szSystemStatus);
    /* the limits Windows 9x's WinSock 1.1 reports: programs check them
     * even when they never connect (Half-Life: "Insufficient number of
     * windows sockets") */
    d->iMaxSockets = 256;
    d->iMaxUdpDg = 65467;
    return 0;
}
int WINAPI WSACleanup(void) { return 0; }

u_long WINAPI htonl(u_long x) { return __builtin_bswap32(x); }
u_long WINAPI ntohl(u_long x) { return __builtin_bswap32(x); }
u_short WINAPI htons(u_short x) { return (u_short)(x << 8 | x >> 8); }
u_short WINAPI ntohs(u_short x) { return (u_short)(x << 8 | x >> 8); }

unsigned long WINAPI inet_addr(const char *s)
{
    if (!s)
        return INADDR_NONE;
    u32 a = 0;
    for (int part = 0; part < 4; part++) {
        if (*s < '0' || *s > '9')
            return INADDR_NONE;
        u32 v = 0;
        while (*s >= '0' && *s <= '9')
            v = v * 10 + (u32)(*s++ - '0');
        if (v > 255)
            return INADDR_NONE;
        a |= v << (part * 8);
        if (part < 3 && *s++ != '.')
            return INADDR_NONE;
    }
    return *s && *s != ' ' ? INADDR_NONE : a;
}

char *WINAPI inet_ntoa(struct in_addr a)
{
    static char b[16];
    u8 *p = (u8 *)&a;
    snprintf_(b, sizeof b, "%u.%u.%u.%u", p[0], p[1], p[2], p[3]);
    return b;
}

SOCKET WINAPI socket(int af, int type, int proto) { DOWN(); return INVALID_SOCKET; }
SOCKET WINAPI accept(SOCKET s, struct sockaddr *a, int *n) { fail(WSAENOTSOCK); return INVALID_SOCKET; }
int WINAPI bind(SOCKET s, const struct sockaddr *a, int n) { return fail(WSAENOTSOCK); }
int WINAPI closesocket(SOCKET s) { return fail(WSAENOTSOCK); }
int WINAPI connect(SOCKET s, const struct sockaddr *a, int n) { return fail(WSAENOTSOCK); }
int WINAPI getpeername(SOCKET s, struct sockaddr *a, int *n) { return fail(WSAENOTSOCK); }
int WINAPI getsockname(SOCKET s, struct sockaddr *a, int *n) { return fail(WSAENOTSOCK); }
int WINAPI getsockopt(SOCKET s, int l, int o, char *v, int *n) { return fail(WSAENOTSOCK); }
int WINAPI setsockopt(SOCKET s, int l, int o, const char *v, int n) { return fail(WSAENOTSOCK); }
int WINAPI ioctlsocket(SOCKET s, long c, u_long *a) { return fail(WSAENOTSOCK); }
int WINAPI listen(SOCKET s, int b) { return fail(WSAENOTSOCK); }
int WINAPI recv(SOCKET s, char *b, int n, int f) { return fail(WSAENOTSOCK); }
int WINAPI recvfrom(SOCKET s, char *b, int n, int f, struct sockaddr *a, int *l) { return fail(WSAENOTSOCK); }
int WINAPI send(SOCKET s, const char *b, int n, int f) { return fail(WSAENOTSOCK); }
int WINAPI sendto(SOCKET s, const char *b, int n, int f, const struct sockaddr *a, int l) { return fail(WSAENOTSOCK); }
int WINAPI shutdown(SOCKET s, int h) { return fail(WSAENOTSOCK); }
int WINAPI select(int n, fd_set *r, fd_set *w, fd_set *e, const struct timeval *t)
{
    if (r) r->fd_count = 0;
    if (w) w->fd_count = 0;
    if (e) e->fd_count = 0;
    return fail(WSAEINVAL);
}
int WINAPI __WSAFDIsSet(SOCKET s, fd_set *f)
{
    for (u_int i = 0; f && i < f->fd_count; i++)
        if (f->fd_array[i] == s)
            return 1;
    return 0;
}

struct hostent *WINAPI gethostbyname(const char *n) { last_err = WSAHOST_NOT_FOUND; return NULL; }
struct hostent *WINAPI gethostbyaddr(const char *a, int n, int t) { last_err = WSAHOST_NOT_FOUND; return NULL; }
int WINAPI gethostname(char *n, int len)
{
    if (!n || len < 8)
        return fail(WSAEFAULT);
    strncpy_(n, "win98rw", (unsigned)len);
    return 0;
}
struct protoent *WINAPI getprotobyname(const char *n) { last_err = WSANO_DATA; return NULL; }
struct protoent *WINAPI getprotobynumber(int n) { last_err = WSANO_DATA; return NULL; }
struct servent *WINAPI getservbyname(const char *n, const char *p) { last_err = WSANO_DATA; return NULL; }
struct servent *WINAPI getservbyport(int port, const char *p) { last_err = WSANO_DATA; return NULL; }

int WINAPI WSAAsyncSelect(SOCKET s, HWND h, u_int m, long e) { return fail(WSAENOTSOCK); }
HANDLE WINAPI WSAAsyncGetHostByName(HWND h, u_int m, const char *n, char *b, int l) { DOWN(); return NULL; }
HANDLE WINAPI WSAAsyncGetHostByAddr(HWND h, u_int m, const char *a, int n, int t, char *b, int l) { DOWN(); return NULL; }
HANDLE WINAPI WSAAsyncGetProtoByName(HWND h, u_int m, const char *n, char *b, int l) { DOWN(); return NULL; }
HANDLE WINAPI WSAAsyncGetProtoByNumber(HWND h, u_int m, int n, char *b, int l) { DOWN(); return NULL; }
HANDLE WINAPI WSAAsyncGetServByName(HWND h, u_int m, const char *n, const char *p, char *b, int l) { DOWN(); return NULL; }
HANDLE WINAPI WSAAsyncGetServByPort(HWND h, u_int m, int port, const char *p, char *b, int l) { DOWN(); return NULL; }
int WINAPI WSACancelAsyncRequest(HANDLE h) { return fail(WSAEINVAL); }
FARPROC WINAPI WSASetBlockingHook(FARPROC f) { return NULL; }
int WINAPI WSAUnhookBlockingHook(void) { return 0; }
int WINAPI WSACancelBlockingCall(void) { return fail(WSAEINVAL); }
BOOL WINAPI WSAIsBlocking(void) { return FALSE; }
int WINAPI WSARecvEx(SOCKET s, char *b, int n, int *f) { return fail(WSAENOTSOCK); }

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }
