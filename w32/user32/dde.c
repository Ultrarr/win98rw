/* DDE messages for win98rw: packed lParams and the way WM_DDE_* messages
 * carry their memory from one process to another (docs/cleanroom/dde.md).
 * DDEML itself is in ddeml.c and uses nothing but these messages, so a
 * program that speaks DDE by hand and one that uses DDEML understand
 * each other.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"
#include <dde.h>
#include "ddepriv.h"

/* ------------------------------------------------------ packed lParams */

/* the messages whose lParam holds two values wider than a word */
static int packed(UINT m)
{
    return m == WM_DDE_ACK || m == WM_DDE_ADVISE || m == WM_DDE_DATA || m == WM_DDE_POKE;
}

/* h is a block of this process's global memory of n bytes or more */
static int gvalid(HGLOBAL h, u32 n)
{
    if (!IS_PRIVATE(h))
        return 0;
    SIZE_T size = GlobalSize(h);
    return size != (SIZE_T)-1 && size >= n;
}

EXPORT LPARAM WINAPI PackDDElParam(UINT m, UINT_PTR lo, UINT_PTR hi)
{
    if (packed(m)) {
        UINT_PTR *p = (UINT_PTR *)GlobalAlloc(GMEM_DDESHARE, 2 * sizeof *p);
        if (!p)
            return 0;
        p[0] = lo;
        p[1] = hi;
        return (LPARAM)p;
    }
    if (m == WM_DDE_EXECUTE)
        return (LPARAM)hi;
    return (LPARAM)MAKELONG(lo, hi);
}

/* A packed lParam that is no block of ours is taken as two words in
 * place (our choice): programs brought over from 16-bit Windows post
 * MAKELONG(status, atom) without PackDDElParam. */
EXPORT BOOL WINAPI UnpackDDElParam(UINT m, LPARAM lp, PUINT_PTR lo, PUINT_PTR hi)
{
    if (packed(m)) {
        if (!lp) {
            if (lo) *lo = 0;
            if (hi) *hi = 0;
            return FALSE;
        }
        if (gvalid((HGLOBAL)lp, 2 * sizeof(UINT_PTR))) {
            UINT_PTR *p = (UINT_PTR *)lp;
            if (lo) *lo = p[0];
            if (hi) *hi = p[1];
            return TRUE;
        }
    } else if (m == WM_DDE_EXECUTE) {
        if (lo) *lo = 0;
        if (hi) *hi = (UINT_PTR)lp;
        return TRUE;
    }
    if (lo) *lo = LOWORD(lp);
    if (hi) *hi = HIWORD(lp);
    return TRUE;
}

EXPORT BOOL WINAPI FreeDDElParam(UINT m, LPARAM lp)
{
    if (packed(m) && gvalid((HGLOBAL)lp, 0))
        GlobalFree((HGLOBAL)lp);
    return TRUE;
}

EXPORT LPARAM WINAPI ReuseDDElParam(LPARAM lp, UINT in, UINT out, UINT_PTR lo, UINT_PTR hi)
{
    if (packed(in) && packed(out) && gvalid((HGLOBAL)lp, 2 * sizeof(UINT_PTR))) {
        UINT_PTR *p = (UINT_PTR *)lp;
        p[0] = lo;
        p[1] = hi;
        return lp;
    }
    FreeDDElParam(in, lp);
    return PackDDElParam(out, lo, hi);
}

/* ------------------------------------------- from process to process
 * Global memory belongs to one process. When a WM_DDE_* message with a
 * memory handle is posted to a window of another process, PostMessage
 * copies the memory into a block of the shared heap (the "wire" block)
 * and the queue holds that; the receiver's GetMessage or PeekMessage
 * makes global memory of its own from it and a packed lParam of its own.
 * The pack of the sender is freed once the message is posted; its memory
 * stays its own.
 *
 * WM_DDE_EXECUTE's handle comes back in the WM_DDE_ACK that answers it,
 * and the client frees it then: the pair of handles, the client's and
 * the server's copy, is remembered, and the server's ACK takes the
 * client's handle back (the server's copy is freed there). */

#define WIRE_MAGIC 0x57454444u      /* "DDEW" */
struct wire {
    u32 magic;
    UINT_PTR lo, hi;
    HGLOBAL orig;                   /* the sender's handle (NULL: no memory goes along) */
    u32 size;
    u8 data[1];
};

#define MAX_PAIRS 64
static struct pair { HWND client, server; HGLOBAL c, s; } pairs[MAX_PAIRS];
static int pair_next;

static struct wire *wire_of(UINT m, LPARAM lp)
{
    if (!packed(m) && m != WM_DDE_EXECUTE)
        return NULL;
    if ((u32)lp < 0xB8000000u || (u32)lp > 0xBFFFFFF0u || IsBadReadPtr((void *)lp, sizeof(struct wire)))
        return NULL;
    struct wire *x = (struct wire *)lp;
    return x->magic == WIRE_MAGIC ? x : NULL;
}

/* PostMessage of a WM_DDE_* message to window w of another process */
BOOL dde_post_remote(struct wnd *w, UINT m, WPARAM wp, LPARAM lp)
{
    if (!packed(m) && m != WM_DDE_EXECUTE) {
        if (post(w->h, m, wp, lp))
            return TRUE;
        SetLastError(ERROR_NOT_ENOUGH_QUOTA);
        return FALSE;
    }
    UINT_PTR lo = 0, hi = 0;
    HGLOBAL data = NULL;
    int pi = -1;
    if (m == WM_DDE_EXECUTE) {
        data = (HGLOBAL)lp;
        hi = (UINT_PTR)lp;
    } else {
        if (!UnpackDDElParam(m, lp, &lo, &hi)) {
            SetLastError(ERROR_INVALID_PARAMETER);
            return FALSE;
        }
        if (m == WM_DDE_ACK) {
            /* the answer to an EXECUTE names the commands' handle */
            for (int i = 0; hi > 0xFFFF && i < MAX_PAIRS; i++)
                if (pairs[i].s == (HGLOBAL)hi && pairs[i].server == (HWND)wp && pairs[i].client == w->h) {
                    pi = i;
                    hi = (UINT_PTR)pairs[i].c;
                    break;
                }
        } else {
            data = (HGLOBAL)lo;
        }
    }
    SIZE_T n = 0;
    if (data) {
        n = gvalid(data, 0) ? GlobalSize(data) : (SIZE_T)-1;
        if (n == (SIZE_T)-1) {
            SetLastError(ERROR_INVALID_PARAMETER);
            return FALSE;
        }
    }
    struct wire *x = mem_alloc_raw((unsigned)(sizeof *x + n));
    if (!x) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    x->magic = WIRE_MAGIC;
    x->lo = lo;
    x->hi = hi;
    x->orig = data;
    x->size = (u32)n;
    if (n)
        memcpy(x->data, data, (unsigned)n);
    if (!post(w->h, m, wp, (LPARAM)x)) {
        x->magic = 0;
        mem_free(x);
        SetLastError(ERROR_NOT_ENOUGH_QUOTA);
        return FALSE;
    }
    if (pi >= 0) {
        GlobalFree(pairs[pi].s);
        memset(&pairs[pi], 0, sizeof pairs[pi]);
    }
    if (m != WM_DDE_EXECUTE)
        FreeDDElParam(m, lp);
    return TRUE;
}

/* a message of the queue is about to be given to its thread: what came
 * over the wire becomes this process's own (in place, so that a message
 * seen with PM_NOREMOVE is the same one when it is taken) */
void dde_msg_in(MSG *m)
{
    struct wire *x = wire_of(m->message, m->lParam);
    if (!x)
        return;
    HGLOBAL h = NULL;
    if (x->orig) {
        h = GlobalAlloc(GMEM_DDESHARE, x->size);
        if (h && x->size)
            memcpy(h, x->data, x->size);
    }
    if (m->message == WM_DDE_EXECUTE) {
        m->lParam = (LPARAM)h;
        if (h) {
            struct pair *p = &pairs[pair_next++ % MAX_PAIRS];
            p->client = (HWND)m->wParam;
            p->server = m->hwnd;
            p->c = x->orig;
            p->s = h;
        }
    } else if (m->message == WM_DDE_ACK) {
        m->lParam = PackDDElParam(WM_DDE_ACK, x->lo, x->hi);
    } else {
        m->lParam = PackDDElParam(m->message, (UINT_PTR)h, x->hi);
    }
    x->magic = 0;
    mem_free(x);
}

/* a message of the queue is dropped (its window is gone) */
void dde_msg_dropped(MSG *m)
{
    struct wire *x = wire_of(m->message, m->lParam);
    if (x) {
        x->magic = 0;
        mem_free(x);
        m->lParam = 0;              /* the entry may be looked at again before it leaves the queue */
    }
}

/* window h is gone: its EXECUTE handles stay with their processes */
void dde_window_gone(HWND h)
{
    for (int i = 0; i < MAX_PAIRS; i++)
        if (pairs[i].client == h || pairs[i].server == h)
            memset(&pairs[i], 0, sizeof pairs[i]);
    ddeml_window_gone(h);
}

/* ------------------------------------------- the NT security calls
 * Windows 98 has no security to take over from the client: both succeed. */
EXPORT BOOL WINAPI DdeSetQualityOfService(HWND client, const SECURITY_QUALITY_OF_SERVICE *qnew,
                                          PSECURITY_QUALITY_OF_SERVICE qprev)
{
    (void)client; (void)qnew;
    if (qprev) {
        memset(qprev, 0, sizeof *qprev);
        qprev->Length = sizeof *qprev;
        qprev->ImpersonationLevel = SecurityImpersonation;
        qprev->ContextTrackingMode = SECURITY_STATIC_TRACKING;
        qprev->EffectiveOnly = TRUE;
    }
    return TRUE;
}
EXPORT BOOL WINAPI ImpersonateDdeClientWindow(HWND client, HWND server) { (void)client; (void)server; return TRUE; }
