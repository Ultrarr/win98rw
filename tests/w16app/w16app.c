/* W16APP.EXE - a 16-bit Windows program in C (Open Watcom, Win16 large
 * model) for W16TEST: KERNEL32's CreateProcess runs it as a Win16 task
 * (W16RUN.EXE, w16/task16.c). It checks its command line, module name,
 * environment and local heap, sends a message to its own window (a call
 * back into the task on its own stack) and runs a message loop; it ends
 * with exit code 42, or 10 + the number of the check that failed.
 * With the command line "devices" it checks SETUPX's device installation
 * functions instead (devices below), ending with 43 or 50 + the check.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <stdlib.h>
#include <string.h>

static int bad;

/* SETUPX's device installation (w16/setupx16.c): the layouts of
 * docs/cleanroom/setupx.md, imported by ordinal (the wlink line in the
 * Makefile) */
#pragma pack(1)
typedef struct DEVICE_INFO {
    WORD cbSize;
    struct DEVICE_INFO FAR *lpNextDi;
    char szDescription[256];
    DWORD dnDevnode;
    DWORD hRegKey;
    char szRegSubkey[256];
    char szClassName[32];
    DWORD Flags;
    WORD hwndParent;
    struct DRIVER_NODE FAR *lpCompatDrvList, FAR *lpClassDrvList, FAR *lpSelectedDriver;
    WORD atDriverPath, atTempInfFile;
    char rest[120];
} DEVICE_INFO, FAR *LPDEVICE_INFO;
typedef struct DRIVER_NODE {
    struct DRIVER_NODE FAR *lpNextDN;
    WORD Rank, InfType, InfDate;
    LPSTR lpszDescription, lpszSectionName;
    WORD atInfFileName, atMfgName, atProviderName;
    DWORD Flags, dwPrivateData;
    LPSTR lpszDrvDescription, lpszHardwareID, lpszCompatIDs;
} DRIVER_NODE, FAR *LPDRIVER_NODE;
#pragma pack()
WORD FAR PASCAL DiGetClassDevs(LPDEVICE_INFO FAR *, LPCSTR, WORD, WORD);
WORD FAR PASCAL DiBuildCompatDrvList(LPDEVICE_INFO);
WORD FAR PASCAL DiBuildClassDrvList(LPDEVICE_INFO);
WORD FAR PASCAL DiCallClassInstaller(WORD, LPDEVICE_INFO);
WORD FAR PASCAL DiDestroyDeviceInfoList(LPDEVICE_INFO);
#define DI_ENUMSINGLEINF 0x00010000L
#define DIF_INSTALLDEVICE 2
#define DIF_SELECTBESTCOMPATDRV 0x17

/* TESTDRV.INF's second device (ROOT\W98RW0001\0000, which DRVINST /T
 * installed before) in the MEDIA class: its compatible drivers from that
 * INF alone, the best of them selected and installed again */
static int devices(void)
{
    LPDEVICE_INFO list, d;
    LPDRIVER_NODE n;
    int k, count = 0;
    if (DiGetClassDevs(&list, "MEDIA", 0, 0) != 0 || !list)
        return 51;
    for (d = list; d; d = d->lpNextDi) {
        k = lstrlen(d->szRegSubkey);
        if (d->cbSize >= 600 && k > 15 && lstrcmpi(d->szRegSubkey + k - 15, "\\W98RW0001\\0000") == 0)
            break;
    }
    if (!d)
        return 52;
    d->atDriverPath = GlobalAddAtom("C:\\TESTDRV.INF");
    d->Flags |= DI_ENUMSINGLEINF;
    if (DiBuildCompatDrvList(d) != 0 || !d->lpCompatDrvList)
        return 53;
    for (n = d->lpCompatDrvList; n; n = n->lpNextDN)
        count++;
    n = d->lpCompatDrvList;
    if (count != 1 || n->Rank != 0 || lstrcmpi(n->lpszSectionName, "TestOther") != 0 ||
        lstrcmpi(n->lpszHardwareID, "ROOT\\W98RW0001") != 0)
        return 54;
    if (DiBuildClassDrvList(d) != 0)
        return 55;
    count = 0;
    for (n = d->lpClassDrvList; n; n = n->lpNextDN)
        count++;
    if (count != 2)
        return 56;
    if (DiCallClassInstaller(DIF_SELECTBESTCOMPATDRV, d) != 0 || d->lpSelectedDriver != d->lpCompatDrvList)
        return 57;
    if (DiCallClassInstaller(DIF_INSTALLDEVICE, d) != 0)
        return 58;
    if (DiDestroyDeviceInfoList(list) != 0)
        return 59;
    return 43;
}

LRESULT FAR PASCAL __export AppProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_USER + 5:
        return (LRESULT)w * 3;
    case WM_USER + 6:
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(bad ? bad : 42);
        return 0;
    }
    return DefWindowProc(h, m, w, l);
}

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    char path[128];
    WNDCLASS wc;
    HWND h;
    MSG msg;
    HLOCAL l;
    int n;
    if (prev)
        return 10;
    if (lstrcmp(cmd, "devices") == 0)
        return devices();
    if (lstrcmp(cmd, "hello 16") != 0)
        return cmd[0] == ' ' ? 18 : cmd[0] == 'h' ? 19 : 17;
    n = GetModuleFileName(inst, path, sizeof path);
    if (n < 10 || lstrcmpi(path + n - 10, "W16APP.EXE") != 0)
        return 11;
    l = LocalAlloc(LMEM_FIXED, 100);
    if (!l)
        return 12;
    LocalFree(l);
    if (!getenv("PATH"))
        return 13;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = AppProc;
    wc.hInstance = inst;
    wc.lpszClassName = "W16APP";
    if (!RegisterClass(&wc))
        return 14;
    h = CreateWindow("W16APP", "W16APP", WS_OVERLAPPEDWINDOW, 0, 0, 100, 80, NULL, NULL, inst, NULL);
    if (!h)
        return 15;
    if (SendMessage(h, WM_USER + 5, 7, 0) != 21)
        bad = 16;
    PostMessage(h, WM_USER + 6, 0, 0);
    while (GetMessage(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    return msg.wParam;
}
