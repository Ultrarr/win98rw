/* USER32.DLL for win98rw: WinEvents (SetWinEventHook, NotifyWinEvent) and
 * the list of the hooks that hear of them. The other files say what
 * happened with ev() (user.h), which costs one comparison while nobody
 * listens. Which events Windows 98 SE sends, and in which order, is in
 * docs/testing/win32.md, "Less common exports of USER32" (APIPROBE,
 * group events).
 *
 * An out-of-context hook's events wait here until its thread looks for a
 * message; they do not show in the thread's queue status. An in-context
 * hook is called at once by the thread that caused the event. We load no
 * DLL into another process: there an in-context hook gets its events as
 * an out-of-context one does.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"

#define MAX_EVHOOKS 64
static struct evhook {
    WINEVENTPROC fn;                      /* may be NULL: it hears nothing */
    HWINEVENTHOOK h;                       /* 0: the entry is free */
    DWORD lo, hi;
    DWORD pid, tid;                 /* whose events; 0: all */
    DWORD me, mt;                   /* who set it */
    DWORD flags;
} hooks[MAX_EVHOOKS];
int ev_hooks;                       /* how many: ev() looks at it */
int ev_quiet;                       /* menu.c is at its own windows */
static DWORD serial;                /* a handle is not used twice soon */

/* what out-of-context hooks have not heard yet, the oldest first */
#define MAX_WAITING 4096            /* a thread that never looks costs no more */
static struct waiting {
    struct waiting *next;
    HWINEVENTHOOK to;
    DWORD mt, event;
    HWND h;
    LONG obj, child;
    DWORD tid, ms;
} *first, *last;
static int waits;

static void drop(struct waiting *before, struct waiting *e)
{
    *(before ? &before->next : &first) = e->next;
    if (last == e)
        last = before;
    waits--;
    mem_free(e);
}

static struct evhook *hook_of(HWINEVENTHOOK h)
{
    for (int i = 0; h && i < MAX_EVHOOKS; i++)
        if (hooks[i].h == h)
            return &hooks[i];
    return NULL;
}

static void take_away(struct evhook *k)
{
    for (struct waiting *e = first, *p = NULL, *n; e; e = n) {
        n = e->next;
        if (e->to == k->h)
            drop(p, e);
        else
            p = e;
    }
    k->h = NULL;
    ev_hooks--;
}

void ev_tell(DWORD event, HWND h, LONG obj, LONG child)
{
    if (ev_quiet)
        return;
    struct wnd *w = W(h);
    DWORD tid = w && w->tid ? w->tid : MET(), pid = w && w->tid ? w->pid : ME();
    /* nobody hears what a thread that never looked for a message says of no window */
    if (!h && !has_queue(0))
        return;
    HWINEVENTHOOK todo[MAX_EVHOOKS];       /* a hook's procedure may end hooks, or set new ones */
    int n = 0;
    for (int i = 0; i < MAX_EVHOOKS; i++)
        if (hooks[i].h)
            todo[n++] = hooks[i].h;
    for (int i = 0; i < n; i++) {
        struct evhook *k = hook_of(todo[i]);
        if (!k || !k->fn || (LONG)event < (LONG)k->lo || (LONG)event > (LONG)k->hi || (k->pid && k->pid != pid) ||
            (k->tid && k->tid != tid) || ((k->flags & WINEVENT_SKIPOWNTHREAD) && k->mt == tid) ||
            ((k->flags & WINEVENT_SKIPOWNPROCESS) && k->me == pid))
            continue;
        DWORD ms = GetTickCount();
        if ((k->flags & WINEVENT_INCONTEXT) && k->me == ME()) {
            k->fn(k->h, event, h, obj, child, tid, ms);
            continue;
        }
        struct waiting *e = waits < MAX_WAITING ? mem_alloc(sizeof *e) : NULL;
        if (!e)
            continue;
        *e = (struct waiting){ NULL, k->h, k->mt, event, h, obj, child, tid, ms };
        *(last ? &last->next : &first) = e;
        last = e;
        waits++;
        if (k->mt != MET())
            wake_now(k->mt);
    }
}

/* msg.c: this thread looks for a message */
void ev_deliver(void)
{
    DWORD me = MET();
    for (int left = waits; left > 0; left--) {      /* those that come meanwhile wait for the next look */
        struct waiting *e = first, *p = NULL;
        while (e && e->mt != me)
            p = e, e = e->next;
        if (!e)
            return;
        struct waiting d = *e;
        struct evhook *k = hook_of(e->to);
        drop(p, e);
        if (k)
            k->fn(k->h, d.event, d.h, d.obj, d.child, d.tid, d.ms);
    }
}

PROCESS_END void ev_end(DWORD pid, DWORD tid)
{
    for (int i = 0; ev_hooks && i < MAX_EVHOOKS; i++)
        if (hooks[i].h && (tid ? hooks[i].mt == tid : hooks[i].me == pid))
            take_away(&hooks[i]);
}

EXPORT HWINEVENTHOOK WINAPI SetWinEventHook(DWORD lo, DWORD hi, HMODULE mod, WINEVENTPROC fn, DWORD pid, DWORD tid, DWORD flags)
{
    if (flags & ~(WINEVENT_INCONTEXT | WINEVENT_SKIPOWNPROCESS | WINEVENT_SKIPOWNTHREAD))
        return NULL;
    if (flags & WINEVENT_INCONTEXT) {
        char name[4];
        if (!mod)
            return NULL;
        if (!GetModuleFileNameA(mod, name, sizeof name)) {
            SetLastError(ERROR_INVALID_PARAMETER);
            return NULL;
        }
    }
    if (!fn)
        SetLastError(ERROR_SUCCESS);    /* as Windows 98 does; it hears nothing */
    has_queue(1);
    for (int i = 0; i < MAX_EVHOOKS; i++)
        if (!hooks[i].h) {
            serial = (serial + 1) & 0x3FF;
            hooks[i] = (struct evhook){ fn, (HWINEVENTHOOK)(0x6E000000 | (serial << 8) | (DWORD)(i + 1)), lo, hi, pid, tid, ME(), MET(), flags };
            ev_hooks++;
            return hooks[i].h;
        }
    SetLastError(ERROR_NOT_ENOUGH_MEMORY);
    return NULL;
}

/* only by the thread that set it */
EXPORT BOOL WINAPI UnhookWinEvent(HWINEVENTHOOK h)
{
    struct evhook *k = hook_of(h);
    if (!k || k->mt != MET())
        return FALSE;
    take_away(k);
    return TRUE;
}

EXPORT VOID WINAPI NotifyWinEvent(DWORD event, HWND h, LONG obj, LONG child) { ev(event, h, obj, child); }
