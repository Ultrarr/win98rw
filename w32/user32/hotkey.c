/* USER32.DLL for win98rw: hot keys (RegisterHotKey, WM_HOTKEY).
 * Windows 98 SE's answers: docs/testing/win32.md, "Hot keys" (HOTKPROB).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "msgint.h"

#ifndef MOD_WIN
#define MOD_WIN 8
#endif

/* pid 0: a free place */
static struct hotkey { HWND h; int id; UINT mods, vk; DWORD pid, tid; } *hot;
static int nhot, hot_cap;

static struct hotkey *hot_find(UINT mods, UINT vk)
{
    for (int i = 0; i < nhot; i++)
        if (hot[i].pid && hot[i].vk == vk && hot[i].mods == mods)
            return &hot[i];
    return NULL;
}

/* the window (NULL: the calling thread) and the number */
static struct hotkey *hot_of(HWND h, int id)
{
    for (int i = 0; i < nhot; i++)
        if (hot[i].pid && hot[i].h == h && hot[i].id == id && hot[i].tid == MET())
            return &hot[i];
    return NULL;
}

/* a window of the calling thread, or none */
static int hot_window(HWND h)
{
    struct wnd *w = h ? W(h) : NULL;
    return !h || (w && w->tid == MET());
}

/* Refusals leave the last error alone, as on SE. The same window and number
 * again take the new key in place of the old one. */
EXPORT BOOL WINAPI RegisterHotKey(HWND h, int id, UINT mods, UINT vk)
{
    if (!hot_window(h) || hot_find(mods, vk))
        return FALSE;
    struct hotkey *k = hot_of(h, id);
    for (int i = 0; !k && i < nhot; i++)
        if (!hot[i].pid)
            k = &hot[i];
    if (!k) {
        if (nhot == hot_cap && !more_room(&hot, nhot, &hot_cap, 16, sizeof *hot))
            return FALSE;
        k = &hot[nhot++];
    }
    *k = (struct hotkey){ h, id, mods, vk, ME(), MET() };
    return TRUE;
}

EXPORT BOOL WINAPI UnregisterHotKey(HWND h, int id)
{
    struct hotkey *k = hot_window(h) ? hot_of(h, id) : NULL;
    if (k)
        k->pid = 0;
    return k != NULL;
}

/* a window went (h), a thread (tid) or a process ended */
PROCESS_END void hotkeys_gone(HWND h, DWORD pid, DWORD tid)
{
    for (int i = 0; i < nhot; i++)
        if (hot[i].pid && (h ? hot[i].h == h : ENDED(hot[i].pid, hot[i].tid)))
            hot[i].pid = 0;
}

/* Key vk went down with shifts (the BIOS's flags) and the Windows key (win):
 * is it somebody's hot key? Then its owner is told, before the keys that
 * wait, and may take the foreground, and no window gets the key. */
int hotkey_down(int vk, u8 shifts, int win)
{
    UINT mods = (shifts & 8 ? MOD_ALT : 0) | (shifts & 4 ? MOD_CONTROL : 0) | (shifts & 3 ? MOD_SHIFT : 0) | (win ? MOD_WIN : 0);
    struct hotkey *k = nhot ? hot_find(mods, (UINT)vk) : NULL;
    if (!k)
        return 0;
    user_input(k->pid);
    if (post_to(k->h, k->pid, k->tid, WM_HOTKEY, (WPARAM)k->id, MAKELPARAM(mods, vk)))
        last_before_keys();
    return 1;
}
