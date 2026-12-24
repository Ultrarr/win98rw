/* COMCTL32.DLL for win98rw: most-recently-used lists (CreateMRUList and
 * friends, imported by ordinal; the shell's Run and Find dialogs and many
 * programs keep their history with them).
 *
 * A list lives in a registry key: values "a", "b", ... hold the items and
 * "MRUList" holds their letters, most recent first. Adding an item that
 * is already there moves its letter to the front; a new item takes the
 * next free letter, or the oldest one's once the list is full. String
 * lists store REG_SZ, MRU_BINARY lists REG_BINARY. Changes are written at
 * once unless MRU_CACHEWRITE, then when the list is freed.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "cc.h"

#define MRU_BINARY 1
#define MRU_CACHEWRITE 2

typedef int (CALLBACK *MRUSTRCMP)(LPCSTR, LPCSTR);
typedef int (CALLBACK *MRUBINCMP)(LPCVOID, LPCVOID, DWORD);

typedef struct {
    DWORD cbSize;
    UINT uMax;
    UINT fFlags;
    HKEY hKey;
    LPCSTR lpszSubKey;
    void *lpfnCompare;
} MRUINFOA_;

typedef struct {
    DWORD cbSize;
    UINT uMax;
    UINT fFlags;
    HKEY hKey;
    LPCWSTR lpszSubKey;
    void *lpfnCompare;
} MRUINFOW_;

struct item {
    DWORD size;
    BYTE data[1];
};

struct mru {
    UINT max, flags;
    HKEY key;
    void *cmp;
    int wide;                   /* made by a W call: its callback takes WCHARs */
    char order[27];             /* letters, most recent first */
    struct item *it[26];        /* by letter */
    int dirty;
};

static void save(struct mru *m)
{
    for (int i = 0; m->order[i]; i++) {
        int k = m->order[i] - 'a';
        char name[2] = { m->order[i], 0 };
        if (m->it[k])
            RegSetValueExA(m->key, name, 0, m->flags & MRU_BINARY ? REG_BINARY : REG_SZ,
                           m->it[k]->data, m->it[k]->size);
    }
    RegSetValueExA(m->key, "MRUList", 0, REG_SZ, (const BYTE *)m->order, lstrlenA(m->order) + 1);
    m->dirty = 0;
}

static void changed(struct mru *m)
{
    if (m->flags & MRU_CACHEWRITE)
        m->dirty = 1;
    else
        save(m);
}

static struct item *new_item(const void *data, DWORD size)
{
    struct item *it = Alloc(sizeof *it + size);
    if (it) {
        it->size = size;
        if (data)
            memcpy(it->data, data, size);
    }
    return it;
}

static void load(struct mru *m)
{
    char list[64];
    DWORD type, cb = sizeof list;
    if (RegQueryValueExA(m->key, "MRUList", NULL, &type, (LPBYTE)list, &cb) || type != REG_SZ)
        return;
    list[sizeof list - 1] = 0;
    int n = 0;
    for (int i = 0; list[i] && n < (int)m->max && n < 26; i++) {
        char ch = list[i];
        if (ch < 'a' || ch > 'z' || m->it[ch - 'a'])
            continue;
        char name[2] = { ch, 0 };
        DWORD size = 0;
        if (RegQueryValueExA(m->key, name, NULL, &type, NULL, &size) || !size)
            continue;
        struct item *it = new_item(NULL, size);
        if (!it)
            break;
        if (RegQueryValueExA(m->key, name, NULL, &type, it->data, &size)) {
            Free(it);
            continue;
        }
        m->it[ch - 'a'] = it;
        m->order[n++] = ch;
    }
    m->order[n] = 0;
}

static HANDLE create(UINT max, UINT flags, HKEY parent, LPCSTR sub, void *cmp, int wide)
{
    if (!parent || !sub)
        return NULL;
    struct mru *m = Alloc(sizeof *m);
    if (!m)
        return NULL;
    m->max = imin(imax((int)max, 1), 26);
    m->flags = flags;
    m->cmp = cmp;
    m->wide = wide;
    DWORD disp;
    if (RegCreateKeyExA(parent, sub, 0, NULL, 0, KEY_ALL_ACCESS, NULL, &m->key, &disp)) {
        Free(m);
        return NULL;
    }
    load(m);
    SetLastError(0);
    return m;
}

static HANDLE create_a(const MRUINFOA_ *info, int exact)
{
    if (!info || (exact && info->cbSize != sizeof *info))
        return NULL;
    return create(info->uMax, info->fFlags, info->hKey, info->lpszSubKey, info->lpfnCompare, 0);
}

static HANDLE create_w(const MRUINFOW_ *info)
{
    char sub[MAX_PATH];
    if (!info || !info->lpszSubKey)
        return NULL;
    if (!WideCharToMultiByte(CP_ACP, 0, info->lpszSubKey, -1, sub, sizeof sub, NULL, NULL))
        return NULL;
    return create(info->uMax, info->fFlags, info->hKey, sub, info->lpfnCompare, 1);
}

EXPORT HANDLE WINAPI CreateMRUListA(const MRUINFOA_ *info) { return create_a(info, 1); }

EXPORT HANDLE WINAPI CreateMRUListLazyA(const MRUINFOA_ *info, DWORD a, DWORD b, DWORD c)
{
    (void)a, (void)b, (void)c;
    return create_a(info, 0);
}

EXPORT HANDLE WINAPI CreateMRUListW(const MRUINFOW_ *info) { return create_w(info); }

EXPORT HANDLE WINAPI CreateMRUListLazyW(const MRUINFOW_ *info, DWORD a, DWORD b, DWORD c)
{
    (void)a, (void)b, (void)c;
    return create_w(info);
}

EXPORT void WINAPI FreeMRUList(HANDLE h)
{
    struct mru *m = h;
    if (!m)
        return;
    if (m->dirty)
        save(m);
    for (int i = 0; i < 26; i++)
        Free(m->it[i]);
    RegCloseKey(m->key);
    Free(m);
}

static int same(struct mru *m, const struct item *it, const void *data, DWORD size)
{
    if (m->flags & MRU_BINARY) {
        if (m->cmp)
            return !((MRUBINCMP)m->cmp)(it->data, data, size);
        return it->size == size && !memcmp(it->data, data, size);
    }
    if (m->cmp && !m->wide)
        return !((MRUSTRCMP)m->cmp)((LPCSTR)it->data, (LPCSTR)data);
    return !lstrcmpiA((LPCSTR)it->data, (LPCSTR)data);
}

/* position in the list (0 = most recent) and its letter's number, or -1 */
static int find(struct mru *m, const void *data, DWORD size, int *letter)
{
    for (int i = 0; m->order[i]; i++) {
        int k = m->order[i] - 'a';
        if (m->it[k] && same(m, m->it[k], data, size)) {
            if (letter)
                *letter = k;
            return i;
        }
    }
    return -1;
}

static int to_front(struct mru *m, int pos)
{
    char ch = m->order[pos];
    memmove(m->order + 1, m->order, pos);
    m->order[0] = ch;
    return ch - 'a';
}

static int add(struct mru *m, const void *data, DWORD size)
{
    int letter, pos = find(m, data, size, &letter);
    if (pos >= 0) {
        to_front(m, pos);
        changed(m);
        return letter;
    }
    struct item *it = new_item(data, size);
    if (!it)
        return -1;
    int n = lstrlenA(m->order);
    if (n < (int)m->max) {
        /* the first letter not in use */
        for (letter = 0; letter < 26 && m->it[letter]; letter++)
            ;
        memmove(m->order + 1, m->order, n + 1);
        m->order[0] = (char)('a' + letter);
    } else {
        letter = m->order[n - 1] - 'a';
        Free(m->it[letter]);
        to_front(m, n - 1);
    }
    m->it[letter] = it;
    changed(m);
    return letter;
}

EXPORT INT WINAPI AddMRUStringA(HANDLE h, LPCSTR s)
{
    struct mru *m = h;
    if (!m)
        return -1;
    if (!s)
        return 0;
    return add(m, s, lstrlenA(s) + 1);
}

EXPORT INT WINAPI AddMRUStringW(HANDLE h, LPCWSTR s)
{
    char b[1024];
    if (!h)
        return -1;
    if (!s)
        return 0;
    if (!WideCharToMultiByte(CP_ACP, 0, s, -1, b, sizeof b, NULL, NULL))
        return -1;
    return AddMRUStringA(h, b);
}

EXPORT INT WINAPI AddMRUData(HANDLE h, LPCVOID data, DWORD size)
{
    struct mru *m = h;
    if (!m || !data)
        return -1;
    return add(m, data, size);
}

EXPORT INT WINAPI FindMRUStringA(HANDLE h, LPCSTR s, LPINT letter)
{
    struct mru *m = h;
    if (!m || !s)
        return -1;
    return find(m, s, lstrlenA(s) + 1, letter);
}

EXPORT INT WINAPI FindMRUStringW(HANDLE h, LPCWSTR s, LPINT letter)
{
    char b[1024];
    if (!h || !s || !WideCharToMultiByte(CP_ACP, 0, s, -1, b, sizeof b, NULL, NULL))
        return -1;
    return FindMRUStringA(h, b, letter);
}

EXPORT INT WINAPI FindMRUData(HANDLE h, LPCVOID data, DWORD size, LPINT letter)
{
    struct mru *m = h;
    if (!m || !data)
        return -1;
    return find(m, data, size, letter);
}

EXPORT BOOL WINAPI DelMRUString(HANDLE h, INT pos)
{
    struct mru *m = h;
    if (!m || pos < 0 || pos >= lstrlenA(m->order))
        return FALSE;
    int k = m->order[pos] - 'a';
    char name[2] = { m->order[pos], 0 };
    Free(m->it[k]);
    m->it[k] = NULL;
    memmove(m->order + pos, m->order + pos + 1, lstrlenA(m->order) - pos);
    RegDeleteValueA(m->key, name);
    changed(m);
    return TRUE;
}

/* The item at a position; NULL with *answer when there is none, or the
 * number of items was asked for (no buffer, or a position below 0). */
static struct item *item_at(struct mru *m, INT pos, const void *buf, INT *answer)
{
    int n = m ? lstrlenA(m->order) : 0;
    *answer = m && (pos < 0 || !buf) ? n : -1;
    return *answer < 0 && pos < n ? m->it[m->order[pos] - 'a'] : NULL;
}

/* the item at a position: strings are cut to the buffer and the full
 * length returned; data is copied as far as it fits and its size returned */
EXPORT INT WINAPI EnumMRUListA(HANDLE h, INT pos, LPVOID buf, DWORD size)
{
    struct mru *m = h;
    INT answer;
    struct item *it = item_at(m, pos, buf, &answer);
    if (!it)
        return answer;
    if (m->flags & MRU_BINARY) {
        memcpy(buf, it->data, imin((int)size, (int)it->size));
        return (int)it->size;
    }
    int len = lstrlenA((LPCSTR)it->data);
    if (size) {
        int c = imin(len, (int)size - 1);
        memcpy(buf, it->data, c);
        ((char *)buf)[c] = 0;
    }
    return len;
}

EXPORT INT WINAPI EnumMRUListW(HANDLE h, INT pos, LPVOID buf, DWORD size)
{
    struct mru *m = h;
    INT answer;
    struct item *it = item_at(m, pos, buf, &answer);
    if (!it)
        return answer;
    if (m->flags & MRU_BINARY)
        return EnumMRUListA(h, pos, buf, size);
    int len = MultiByteToWideChar(CP_ACP, 0, (LPCSTR)it->data, -1, NULL, 0) - 1;
    if (size) {
        WCHAR *w = buf;
        int c = MultiByteToWideChar(CP_ACP, 0, (LPCSTR)it->data, -1, w, (int)size);
        if (!c)
            w[size - 1] = 0;
    }
    return len;
}
