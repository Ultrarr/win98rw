/* SPDX-License-Identifier: GPL-2.0-or-later */
/* How long a list view with 1000 items takes in each of its views: filled,
 * painted for the first time, scrolled by steps and painted again. Run
 * through scripts/wndgap.sh with PROBE=LVTIME, on Windows 98 SE from
 * StartUp or WIN.INI. With PHASE each operation is a phase of tools/qprof,
 * counted from 1. */
#include <windows.h>
#include <commctrl.h>
#include "opphase.h"

#define ITEMS 1000
#define STEPS 30
static HWND top, list;
static int sideways;                    /* the list view scrolls by columns */

static void pump(void)
{
    MSG m;
    while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE))
        DispatchMessageA(&m);
}

static void step(int code)
{
    SendMessageA(list, sideways ? WM_HSCROLL : WM_VSCROLL, code, 0);
    UpdateWindow(list);
}

static int fill(void)
{
    LVITEMA it;
    char text[40];
    ZeroMemory(&it, sizeof it);
    it.mask = LVIF_TEXT | LVIF_IMAGE;
    it.pszText = text;
    for (int i = 0; i < ITEMS; i++) {
        /* a third of the labels take two lines under an icon */
        wsprintfA(text, i % 3 ? "Item %d" : "Item %d with more text", i);
        it.iItem = i;
        it.iImage = i % 4;
        if (SendMessageA(list, LVM_INSERTITEMA, 0, (LPARAM)&it) != i)
            return 0;
    }
    return 1;
}
static int first(void) { return UpdateWindow(list); }
static int down(void)
{
    for (int i = 0; i < STEPS; i++)
        step(SB_LINEDOWN);
    return 1;
}
static int pairs(void)
{
    for (int i = 0; i < STEPS; i++) {
        step(SB_LINEDOWN);
        step(SB_LINEUP);
    }
    return 1;
}
static int pages(void)
{
    for (int i = 0; i < 5; i++)
        step(SB_PAGEDOWN);
    return 1;
}
static int again(void)
{
    for (int i = 0; i < 10; i++) {
        InvalidateRect(list, NULL, TRUE);
        UpdateWindow(list);
    }
    return 1;
}
/* the first items are in sight again */
static int choose(void)
{
    LVITEMA it;
    ZeroMemory(&it, sizeof it);
    it.stateMask = LVIS_SELECTED | LVIS_FOCUSED;
    for (int i = 0; i < 2 * STEPS; i++) {
        it.state = i & 1 ? 0 : LVIS_SELECTED | LVIS_FOCUSED;
        SendMessageA(list, LVM_SETITEMSTATE, i / 2 % 8, (LPARAM)&it);
        UpdateWindow(list);
    }
    return 1;
}

static const struct op { const char *name; int (*fn)(void); } ops[] = {
    { "fill", fill }, { "first", first }, { "down-30", down }, { "pairs-30", pairs }, { "pages-5", pages },
    { "again-10", again }, { "select-60", choose },
};
#define NOPS ((int)(sizeof ops / sizeof ops[0]))

static HIMAGELIST pictures(int size)
{
    static const LPCSTR id[4] = { IDI_APPLICATION, IDI_HAND, IDI_QUESTION, IDI_EXCLAMATION };
    HIMAGELIST l = ImageList_Create(size, size, ILC_COLORDDB | ILC_MASK, 4, 4);
    for (int i = 0; i < 4; i++)
        ImageList_ReplaceIcon(l, -1, LoadIconA(NULL, id[i]));
    return l;
}

void WINAPI start(void)
{
    static const struct { const char *name; DWORD style; } view[] = {
        { "icon", LVS_ICON }, { "small", LVS_SMALLICON }, { "list", LVS_LIST }, { "report", LVS_REPORT },
    };
    LVCOLUMNA c;
    char line[120];
    LARGE_INTEGER a, b, f;
    InitCommonControls();
    QueryPerformanceFrequency(&f);
#ifndef PHASE
    Sleep(4000);                                /* the desktop is up */
#endif
    top = CreateWindowExA(WS_EX_TOPMOST, "STATIC", "", WS_POPUP | WS_VISIBLE, 0, 0, 420, 320, NULL, NULL, NULL, NULL);
    UpdateWindow(top);
    pump();
    HIMAGELIST large = pictures(32), small = pictures(16);
    for (int v = 0; v < 4; v++) {
        /* a border: the same client area in both systems */
        list = CreateWindowExA(0, WC_LISTVIEWA, "", WS_CHILD | WS_VISIBLE | WS_BORDER | LVS_SHAREIMAGELISTS | LVS_SHOWSELALWAYS | view[v].style,
                               0, 0, 400, 300, top, (HMENU)1, NULL, NULL);
        SendMessageA(list, LVM_SETIMAGELIST, LVSIL_NORMAL, (LPARAM)large);
        SendMessageA(list, LVM_SETIMAGELIST, LVSIL_SMALL, (LPARAM)small);
        if (view[v].style == LVS_REPORT) {
            ZeroMemory(&c, sizeof c);
            c.mask = LVCF_TEXT | LVCF_WIDTH;
            c.pszText = (char *)"Name";
            c.cx = 300;
            SendMessageA(list, LVM_INSERTCOLUMNA, 0, (LPARAM)&c);
        }
        sideways = view[v].style == LVS_LIST;
        pump();
        for (int i = 0; i < NOPS; i++) {
            QueryPerformanceCounter(&a);
            phase(v * NOPS + i + 1);
            int ok = ops[i].fn();
            phase(0);
            QueryPerformanceCounter(&b);
            DWORD us = (DWORD)MulDiv((int)(b.QuadPart - a.QuadPart), 1000000, (int)f.QuadPart);
            wsprintfA(line, "LVTIME %s %s us=%lu%s\r\n", view[v].name, ops[i].name, us, ok ? "" : " FAIL");
            emit(line);
            if (ops[i].fn == again)
                SendMessageA(list, sideways ? WM_HSCROLL : WM_VSCROLL, SB_TOP, 0);
            if (ops[i].fn != fill)              /* or that would be the first painting */
                pump();
        }
        wsprintfA(line, "LVTIME %s bpp=%d\r\n", view[v].name, GetDeviceCaps(GetDC(NULL), BITSPIXEL));
        emit(line);
        DestroyWindow(list);
    }
    emit("LVTIME done\r\n");
    ExitProcess(0);
}
