/* Shared by the built-in Win16 USER, GDI, MMSYSTEM and the smaller
 * modules (user16.c, gdi16.c, dialog16.c, sys16.c): calls into our
 * 32-bit DLLs by name, and the 16-bit handles of 32-bit
 * objects. Specification: docs/cleanroom/win16-thunks.md, section 7.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef API16_H
#define API16_H

#include "w16.h"

typedef u32 w16fn(struct w16frame *f);

/* USER32, GDI32 and WINMM by name: W16HOST does not import them, as GDI32
 * itself loads W16HOST for display drivers */
FARPROC w16_fn_of(const char *dll, const char *name);
#define CALL(dll, ret, name, proto, ...)                                    \
    ({ static ret (WINAPI *p_) proto;                                       \
       if (!p_) p_ = (ret (WINAPI *) proto)(void *)w16_fn_of(dll, #name);   \
       p_ ? p_(__VA_ARGS__) : (ret)0; })
#define U(ret, name, proto, ...) CALL("USER32.DLL", ret, name, proto, __VA_ARGS__)
#define G(ret, name, proto, ...) CALL("GDI32.DLL", ret, name, proto, __VA_ARGS__)
#define M(ret, name, proto, ...) CALL("WINMM.DLL", ret, name, proto, __VA_ARGS__)

/* Windows are below 10000h in our USER32 and pass as they are. Other
 * handles (DCs, GDI objects, cursors) that do not fit in 16 bits get a
 * slot: 16-bit handle = F000h | slot (our choice) */
u16 h16(u32 h);
u32 h32(u16 h);
void h16_drop(u32 h);           /* the object is gone: free its slot */
#define HW(f, o) ((HWND)(u32)A(f, o))
#define HG(f, o) ((HANDLE)h32(A(f, o)))

/* RECT16 / POINT16 */
static inline void rect_from16(const void *p, RECT *r)
{
    const s16 *s = (const s16 *)p;
    r->left = s[0]; r->top = s[1]; r->right = s[2]; r->bottom = s[3];
}
static inline void rect_to16(const RECT *r, void *p)
{
    s16 *s = (s16 *)p;
    s[0] = (s16)r->left; s[1] = (s16)r->top; s[2] = (s16)r->right; s[3] = (s16)r->bottom;
}

/* the RECT16 argument at o, in *r; NULL for a null pointer */
static inline RECT *rect_arg(struct w16frame *f, int o, RECT *r)
{
    const void *p = P(f, o);
    if (p)
        rect_from16(p, r);
    return p ? r : NULL;
}
void w16_msg_from16(const u8 *o, MSG *m);       /* user16.c: MSG16 */

/* dialog16.c: messages between 16-bit window/dialog procedures and USER32 */
u32 w16_call_wndproc(segptr proc, HWND h, UINT m, WPARAM wp, LPARAM lp, int *handled);
LRESULT w16_send16(HWND h, u16 m, u16 wp, u32 lp, int post);
u32 w16_send_from16(struct w16frame *f, HWND h, int o);  /* (msg, wParam, lParam) at o */
segptr w16_proc_of(HWND h);
segptr w16_class_proc_of(const char *name);     /* a 16-bit class's procedure, 0 none */
void w16_set_proc(HWND h, segptr p);
LRESULT CALLBACK w16_wp_thunk(HWND h, UINT m, WPARAM wp, LPARAM lp);
void w16_class_proc(const char *name, ATOM a, segptr proc);
void w16_class_forget(const char *name);
segptr w16_proc32_handle(WNDPROC p);
WNDPROC w16_proc32_of(segptr p);
w16fn DialogBox16, DialogBoxParam16, CreateDialog16, CreateDialogParam16, DialogBoxIndirect16, DialogBoxIndirectParam16,
    CreateDialogIndirect16, CreateDialogIndirectParam16, IsDialogMessage16, CallWindowProc16, DefDlgProc16;

/* nodev16.c: printing and ports without a printer and a modem */
extern u32 w16_cderr;                           /* CommDlgExtendedError */
w16fn SetAbortProc16, StartDoc16, StartPage16, PrintFails16, ResetDC16, Escape16, PrintDlg16, CommDlgExtendedError16,
    OpenComm16, CommFails16, SetCommState16, GetCommState16, ReadComm16, GetCommError16, CommClosed16, CommClosed16w,
    EscapeCommFunction16, BuildCommDCB16;

/* 16-bit PROPSHEETPAGE (COMMCTRL): byte offsets of its fields */
#define PSP16_FLAGS 4
#define PSP16_INST 8
#define PSP16_TEMPLATE 10       /* pszTemplate or pResource */
#define PSP16_ICON 14
#define PSP16_TITLE 18
#define PSP16_PROC 22
#define PSP16_LPARAM 26
#define PSP16_CALLBACK 30
#define PSP16_REFPARENT 34
#define PSP16_SIZE 38
void *w16_page32(segptr psp);           /* dialog16.c: a COMCTL32 page for it */

/* KERNEL's registry entries, SHELL's too (kernel16.c) */
w16fn RegOpenKey16, RegCreateKey16, RegCloseKey16, RegDeleteKey16, RegSetValue16, RegQueryValue16, RegEnumKey16;

#endif
