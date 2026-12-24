/* QUARTZ.DLL for win98rw: its COM classes and AMGetErrorText. Private to each process at 70800000h.
 *
 * Written from the DirectShow documentation; the class IDs are the
 * documented CLSID_FilterGraph, CLSID_FilterGraphNoThread and
 * CLSID_FilterMapper.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "quartz.h"

const struct com_class com_classes[] = {
    COM_CLASS(&CLSID_FilterGraph, graph_create, .name = "Filter Graph"),
    COM_CLASS(&CLSID_FilterGraphNoThread, graph_create, .name = "Filter Graph no thread"),
    COM_CLASS(&CLSID_FilterMapper, mapper_create, .name = "Filter Mapper"),
};
const unsigned com_nclasses = sizeof com_classes / sizeof com_classes[0];

EXPORT HRESULT WINAPI DllRegisterServer(void) { return com_register(); }
EXPORT HRESULT WINAPI DllUnregisterServer(void) { return com_unregister(); }
EXPORT BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }

/* ------------------------------------------------------ AMGetErrorText */

static const struct {
    HRESULT r;
    const char *text;
} texts[] = {
    { S_OK, "The operation completed successfully." },
    { E_NOTIMPL, "Not implemented." },
    { E_NOINTERFACE, "No such interface supported." },
    { E_POINTER, "Invalid pointer." },
    { E_INVALIDARG, "An invalid parameter was passed to the function." },
    { E_OUTOFMEMORY, "Out of memory." },
    { E_ABORT, "The operation was aborted." },
    { E_FAIL, "Unspecified error." },
    { HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND), "The system cannot find the file specified." },
    { VFW_E_NOT_FOUND, "An object or name was not found." },
    { VFW_E_CANNOT_RENDER, "No combination of filters could be found to render the stream." },
    { VFW_E_UNSUPPORTED_STREAM, "The file format is invalid or the stream is not supported." },
    { VFW_E_WRONG_STATE, "The operation could not be performed because the filter is in the wrong state." },
    { VFW_E_NO_PALETTE_AVAILABLE, "There is no palette available for this video." },
};

EXPORT DWORD WINAPI AMGetErrorTextA(HRESULT r, LPSTR buf, DWORD n)
{
    if (!buf || !n)
        return 0;
    for (u32 i = 0; i < sizeof texts / sizeof texts[0]; i++)
        if (texts[i].r == r) {
            strncpy_(buf, texts[i].text, n);
            return strlen(buf);
        }
    return 0;
}

EXPORT DWORD WINAPI AMGetErrorTextW(HRESULT r, LPWSTR buf, DWORD n)
{
    char a[128];
    if (!buf || !n || !AMGetErrorTextA(r, a, sizeof a))
        return 0;
    int k = MultiByteToWideChar(CP_ACP, 0, a, -1, buf, (int)n);
    if (!k)
        buf[n - 1] = 0, k = (int)n;
    return (DWORD)(k - 1);
}
