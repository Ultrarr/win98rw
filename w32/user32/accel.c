/* USER32.DLL for win98rw: keyboard accelerators.
 * The tables are the RT_ACCELERATOR resource format: 8-byte
 * entries (flags, key, command, padding), the last one flagged 80h.
 * TranslateAccelerator turns a matching WM_KEYDOWN/WM_SYSKEYDOWN (virtual
 * key entries) or WM_CHAR/WM_SYSCHAR (character entries) into WM_COMMAND
 * with HIWORD(wParam) = 1, unless the command is a disabled item of the
 * window's menu.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"

struct accel {
    u32 magic;
    int n;
    ACCEL a[];
};
#define ACC_MAGIC 0x4C434341u   /* "ACCL" */

static struct accel *acc_of(HACCEL h)
{
    struct accel *t = (struct accel *)h;
    return t && t->magic == ACC_MAGIC ? t : NULL;
}

static struct accel *acc_new(int n)
{
    struct accel *t = mem_alloc(sizeof *t + (unsigned)n * sizeof(ACCEL));
    if (t) {
        t->magic = ACC_MAGIC;
        t->n = n;
    }
    return t;
}

EXPORT HACCEL WINAPI CreateAcceleratorTableA(LPACCEL a, int n)
{
    if (!a || n <= 0) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    struct accel *t = acc_new(n);
    for (int i = 0; t && i < n; i++) {
        t->a[i] = a[i];
        t->a[i].fVirt &= 0x7F;
    }
    return (HACCEL)t;
}
EXPORT HACCEL WINAPI CreateAcceleratorTableW(LPACCEL a, int n) { return CreateAcceleratorTableA(a, n); }

EXPORT HACCEL WINAPI LoadAcceleratorsA(HINSTANCE inst, LPCSTR name)
{
    HRSRC r = FindResourceA(inst, name, (LPCSTR)RT_ACCELERATOR);
    if (!r)
        return NULL;
    const u8 *p = LockResource(LoadResource(inst, r));
    DWORD size = SizeofResource(inst, r);
    if (!p || size < 8)
        return NULL;
    int n = 0;
    while ((u32)(n + 1) * 8 <= size) {
        n++;
        if (p[(n - 1) * 8] & 0x80)
            break;
    }
    struct accel *t = acc_new(n);
    for (int i = 0; t && i < n; i++) {
        const u16 *e = (const u16 *)(p + i * 8);
        t->a[i].fVirt = (BYTE)(e[0] & 0x7F);
        t->a[i].key = e[1];
        t->a[i].cmd = e[2];
    }
    return (HACCEL)t;
}

EXPORT HACCEL WINAPI LoadAcceleratorsW(HINSTANCE inst, LPCWSTR name)
{
    char a[64];
    return LoadAcceleratorsA(inst, res_name(name, a, sizeof a));
}

EXPORT int WINAPI CopyAcceleratorTableA(HACCEL h, LPACCEL out, int n)
{
    struct accel *t = acc_of(h);
    if (!t)
        return 0;
    if (!out)
        return t->n;
    if (n > t->n)
        n = t->n;
    memcpy(out, t->a, (unsigned)n * sizeof(ACCEL));
    return n;
}
EXPORT int WINAPI CopyAcceleratorTableW(HACCEL h, LPACCEL out, int n) { return CopyAcceleratorTableA(h, out, n); }

EXPORT BOOL WINAPI DestroyAcceleratorTable(HACCEL h)
{
    struct accel *t = acc_of(h);
    if (!t)
        return FALSE;
    t->magic = 0;
    mem_free(t);
    return TRUE;
}

/* the menu item for cmd anywhere in m: its state, or -1 */
static int menu_state(HMENU m, UINT cmd, int depth)
{
    if (!m || depth > 4)
        return -1;
    int n = GetMenuItemCount(m);
    for (int i = 0; i < n; i++) {
        HMENU sub = GetSubMenu(m, i);
        if (sub) {
            int s = menu_state(sub, cmd, depth + 1);
            if (s >= 0)
                return s;
        } else if (GetMenuItemID(m, i) == cmd)
            return (int)GetMenuState(m, (UINT)i, MF_BYPOSITION);
    }
    return -1;
}

EXPORT int WINAPI TranslateAcceleratorA(HWND h, HACCEL ha, LPMSG msg)
{
    struct accel *t = acc_of(ha);
    if (!t || !msg || !h)
        return 0;
    UINT m = msg->message;
    int virt;
    if (m == WM_KEYDOWN || m == WM_SYSKEYDOWN)
        virt = 1;
    else if (m == WM_CHAR || m == WM_SYSCHAR)
        virt = 0;
    else
        return 0;
    int shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    int ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    int alt = (msg->lParam & 0x20000000) != 0 || (GetKeyState(VK_MENU) & 0x8000) != 0;
    for (int i = 0; i < t->n; i++) {
        ACCEL *a = &t->a[i];
        if (!!(a->fVirt & FVIRTKEY) != virt)
            continue;
        if (virt) {
            if (a->key != (WORD)msg->wParam || !!(a->fVirt & FSHIFT) != shift ||
                !!(a->fVirt & FCONTROL) != ctrl || !!(a->fVirt & FALT) != alt)
                continue;
        } else {
            if (a->key != (WORD)msg->wParam)
                continue;
            if ((a->fVirt & FALT) ? m != WM_SYSCHAR : m != WM_CHAR)
                continue;
        }
        int s = menu_state(GetMenu(h), a->cmd, 0);
        if (s >= 0 && (s & (MF_GRAYED | MF_DISABLED)))
            return 1;               /* eaten, as Windows does for a disabled item */
        if (IsIconic(h))
            return 1;
        SendMessageA(h, WM_COMMAND, MAKEWPARAM(a->cmd, 1), 0);
        return 1;
    }
    return 0;
}
EXPORT int WINAPI TranslateAcceleratorW(HWND h, HACCEL ha, LPMSG msg) { return TranslateAcceleratorA(h, ha, msg); }
