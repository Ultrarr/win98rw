/* KERNEL32.DLL for win98rw: mailslots (CreateMailslot), as Windows 98 SE
 * has them on a computer without a network. docs/testing/win32.md#mailslots
 * has what was measured there and where we differ.
 *
 * A mailslot is a queue of messages in the shared heap, so every process
 * sees the same one. The handle CreateMailslot gives (H_SLOT) only reads.
 * CreateFile on \\.\mailslot\NAME gives one that only writes (H_SLOTW):
 * it keeps the name, not the mailslot, which need not exist before the
 * write. A name on another computer or a domain takes every message and
 * nobody hears it, as with any datagram.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "k32.h"

#define MAX_SLOTS 1024
#define MAX_WRITERS 4096
#define SLOT_ROOM 0x10000u          /* the messages of one mailslot, each with its head */

struct mail {
    struct mail *next;
    u32 size;
    u8 data[];
};

struct slot {
    u32 refs;                       /* handles; 0: free */
    u32 max, timeout;               /* the longest message (0: any); how long ReadFile waits */
    u32 count, used;
    struct mail *first, *last;
    char name[MAX_PATH];            /* after \\.\mailslot\ */
};
struct writer {
    u32 refs;
    int remote;                     /* another computer's mailslot */
    char name[MAX_PATH];
};
static struct dyntab slot_tab = DYNTAB_INIT(struct slot, MAX_SLOTS);
static struct dyntab writer_tab = DYNTAB_INIT(struct writer, MAX_WRITERS);
#define slots ((struct slot *)slot_tab.base)
#define writers ((struct writer *)writer_tab.base)

/* ---------------------------------------------------------------- names */

static int sep(char c) { return c == '\\' || c == '/'; }

/* what follows "mailslot\" in s, or NULL */
static const char *after_mailslot(const char *s)
{
    static const char word[] = "mailslot";
    for (int i = 0; i < 8; i++)
        if ((s[i] | 0x20) != word[i])
            return NULL;
    return sep(s[8]) ? s + 9 : NULL;
}

/* one spelling for a name: backslashes, no dot at the end; 0: too long */
static int name_copy(char *to, const char *s)
{
    int n = 0;
    for (; s[n]; n++) {
        if (n == MAX_PATH - 1)
            return 0;
        to[n] = s[n] == '/' ? '\\' : s[n];
    }
    while (n && to[n - 1] == '.')
        n--;
    to[n] = 0;
    return 1;
}

static struct slot *slot_named(const char *name)
{
    for (u32 i = 0; i < slot_tab.cap; i++)
        if (slots[i].refs && !stricmp_(slots[i].name, name))
            return &slots[i];
    return NULL;
}

/* ----------------------------------------------------- handles and life */

void slot_addref(u8 type, u16 ref)
{
    if (type == H_SLOT)
        slots[ref - 1].refs++;
    else
        writers[ref - 1].refs++;
}

static void mail_drop(struct slot *s)
{
    struct mail *m = s->first;
    s->first = m->next;
    if (!s->first)
        s->last = NULL;
    s->count--;
    s->used -= sizeof *m + m->size;
    HeapFree(W98RW_SharedHeap(), 0, m);
}

void slot_release(u8 type, u16 ref)
{
    if (type == H_SLOTW) {
        if (writers[ref - 1].refs)
            writers[ref - 1].refs--;
        return;
    }
    struct slot *s = &slots[ref - 1];
    if (!s->refs || --s->refs)
        return;
    while (s->first)
        mail_drop(s);
    k32_wake(0);                    /* a thread that still reads it looks again */
}

static struct slot *slot_of(HANDLE h)
{
    int r = h_ref(h, H_SLOT);
    return r > 0 ? &slots[r - 1] : NULL;
}

int slot_is(HANDLE h)
{
    return h_ref(h, H_SLOT) > 0 || h_ref(h, H_SLOTW) > 0;
}

/* a handle that is no mailslot's own: ACCESS_DENIED for one of something
 * else, INVALID_HANDLE for none */
static BOOL not_a_slot(HANDLE h)
{
    u32 i = (u32)h / 4;
    SETERR((u32)h & 3 || i >= h_cap || handles[i].type == H_FREE ? ERROR_INVALID_HANDLE : ERROR_ACCESS_DENIED);
    return FALSE;
}

EXPORT HANDLE WINAPI CreateMailslotA(LPCSTR name, DWORD max, DWORD timeout, LPSECURITY_ATTRIBUTES sa)
{
    (void)sa;
    char own[MAX_PATH];
    if (!name || !name[0]) {
        SETERR(ERROR_PATH_NOT_FOUND);
        return INVALID_HANDLE_VALUE;
    }
    if (!sep(name[0]) || !sep(name[1]) || name[2] != '.' || !sep(name[3])) {
        SETERR(ERROR_INVALID_NAME);     /* made on this computer only */
        return INVALID_HANDLE_VALUE;
    }
    const char *s = after_mailslot(name + 4);
    if (!s || !s[0] || strlen(name) >= MAX_PATH || !name_copy(own, s) || !own[0]) {
        SETERR(ERROR_PATH_NOT_FOUND);
        return INVALID_HANDLE_VALUE;
    }
    if (slot_named(own)) {
        SETERR(ERROR_ALREADY_EXISTS);
        return INVALID_HANDLE_VALUE;
    }
    u32 i = 0;
    while (i < slot_tab.cap && slots[i].refs)
        i++;
    if (i == slot_tab.cap && !tab_grow(&slot_tab, i + 1)) {
        SETERR(ERROR_NOT_ENOUGH_MEMORY);
        return INVALID_HANDLE_VALUE;
    }
    HANDLE h = h_new(H_SLOT, (u16)(i + 1));
    if (h == INVALID_HANDLE_VALUE) {
        SETERR(ERROR_TOO_MANY_OPEN_FILES);
        return h;
    }
    struct slot *t = &slots[i];
    memset(t, 0, sizeof *t);
    t->refs = 1;
    t->max = max > 0xFFFF ? 0xFFFF : max;
    t->timeout = timeout;
    strcpy_(t->name, own);
    return h;
}

/* CreateFile on \\COMPUTER\mailslot\NAME; 0: the name is no mailslot's.
 * The mailslot is looked for when something is written. */
int slot_open(LPCSTR name, DWORD access, DWORD flags, HANDLE *out)
{
    const char *p, *s;
    if (name[0] != '\\' || name[1] != '\\')
        return 0;
    for (p = name + 2; *p && !sep(*p); p++)
        ;
    if (p == name + 2 || !*p || !(s = after_mailslot(p + 1)))
        return 0;
    *out = INVALID_HANDLE_VALUE;
    if (!(access & GENERIC_WRITE) || (access & GENERIC_READ)) {
        SETERR(ERROR_INVALID_PARAMETER);
        return 1;
    }
    if (flags & FILE_FLAG_OVERLAPPED) {
        SETERR(ERROR_NOT_SUPPORTED);
        return 1;
    }
    u32 i = 0;
    while (i < writer_tab.cap && writers[i].refs)
        i++;
    if (i == writer_tab.cap && !tab_grow(&writer_tab, i + 1)) {
        SETERR(ERROR_NOT_ENOUGH_MEMORY);
        return 1;
    }
    if (!name_copy(writers[i].name, s)) {
        SETERR(ERROR_PATH_NOT_FOUND);
        return 1;
    }
    HANDLE h = h_new(H_SLOTW, (u16)(i + 1));
    if (h == INVALID_HANDLE_VALUE) {
        SETERR(ERROR_TOO_MANY_OPEN_FILES);
        return 1;
    }
    writers[i].refs = 1;
    writers[i].remote = !(name[2] == '.' && p == name + 3);
    *out = h;
    return 1;
}

/* ------------------------------------------------------------- messages */

/* One message a call. An empty mailslot is waited for as long as it says;
 * with no waiting at all the call succeeds with 0 bytes. */
BOOL slot_read(HANDLE h, LPVOID buf, DWORD n, LPDWORD got, LPOVERLAPPED ov)
{
    struct slot *s = slot_of(h);
    if (got)
        *got = 0;
    if (!s) {
        SETERR(ERROR_ACCESS_DENIED);    /* the writing end */
        return FALSE;
    }
    if (ov) {
        SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (!n)
        return TRUE;
    u32 from = GetTickCount();
    while (!s->first) {
        u32 limit = s->timeout, gone = GetTickCount() - from;
        if (!limit)
            return TRUE;
        if (limit != MAILSLOT_WAIT_FOREVER && gone >= limit) {
            SETERR(ERROR_ACCESS_DENIED);
            return FALSE;
        }
        k32_wait(limit == MAILSLOT_WAIT_FOREVER ? INFINITE : limit - gone, 0);
        if (!(s = slot_of(h))) {        /* closed meanwhile */
            SETERR(ERROR_INVALID_HANDLE);
            return FALSE;
        }
    }
    struct mail *m = s->first;
    if (m->size > n) {                  /* it stays for a larger buffer */
        SETERR(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    memcpy(buf, m->data, m->size);
    if (got)
        *got = m->size;
    mail_drop(s);
    return TRUE;
}

BOOL slot_write(HANDLE h, LPCVOID buf, DWORD n, LPDWORD put, LPOVERLAPPED ov)
{
    int r = h_ref(h, H_SLOTW);
    if (put)
        *put = 0;
    if (r <= 0) {
        SETERR(ERROR_ACCESS_DENIED);    /* the reading end */
        return FALSE;
    }
    if (ov) {
        SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (!writers[r - 1].remote) {
        struct slot *s = slot_named(writers[r - 1].name);
        if (!s) {
            SETERR(ERROR_FILE_NOT_FOUND);
            return FALSE;
        }
        if (!s->max || n <= s->max) {   /* a longer one is lost, and the writer does not hear of it */
            struct mail *m;
            if (n > SLOT_ROOM || s->used + sizeof *m + n > SLOT_ROOM ||
                !(m = HeapAlloc(W98RW_SharedHeap(), 0, sizeof *m + n))) {
                SETERR(ERROR_SEM_TIMEOUT);
                return FALSE;
            }
            m->next = NULL;
            m->size = n;
            memcpy(m->data, buf, n);
            if (s->last)
                s->last->next = m;
            else
                s->first = m;
            s->last = m;
            s->count++;
            s->used += sizeof *m + n;
            k32_wake(0);
        }
    }
    if (put)
        *put = n;
    return TRUE;
}

EXPORT BOOL WINAPI GetMailslotInfo(HANDLE h, LPDWORD max, LPDWORD next, LPDWORD count, LPDWORD timeout)
{
    struct slot *s = slot_of(h);
    if (!s)
        return not_a_slot(h);
    if (max)
        *max = s->max;
    if (next)
        *next = s->first ? s->first->size : MAILSLOT_NO_MESSAGE;
    if (count)
        *count = s->count;
    if (timeout)
        *timeout = s->timeout;
    return TRUE;
}

EXPORT BOOL WINAPI SetMailslotInfo(HANDLE h, DWORD timeout)
{
    struct slot *s = slot_of(h);
    if (!s)
        return not_a_slot(h);
    s->timeout = timeout;
    k32_wake(0);                        /* a reader waits by the new time */
    return TRUE;
}
