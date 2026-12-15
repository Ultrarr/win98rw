/* DDE inside USER32 (dde.c, ddeml.c).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef USER_DDE_H
#define USER_DDE_H

#define IS_DDE_MSG(m) ((m) >= WM_DDE_FIRST && (m) <= WM_DDE_LAST)

/* dde.c: WM_DDE_* messages between processes */
BOOL dde_post_remote(struct wnd *w, UINT m, WPARAM wp, LPARAM lp);
void dde_msg_in(MSG *m);
void dde_msg_dropped(MSG *m);
void dde_window_gone(HWND h);

/* ddeml.c */
void ddeml_window_gone(HWND h);
void ddeml_end(DWORD pid, DWORD tid);   /* a process (tid 0) or a thread ends */

#endif
