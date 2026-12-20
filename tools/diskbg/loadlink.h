/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef H03_LOADLINK_H
#define H03_LOADLINK_H

/* This is the known WAITDLL fixture: one KERNEL32 import descriptor and
 * five named imports. Check the actual slots, not just a non-NULL base. */
static int linked(HMODULE h)
{
    if (!h)
        return 0;
    BYTE *base = (BYTE *)h;
    IMAGE_NT_HEADERS32 *nt = (void *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    IMAGE_IMPORT_DESCRIPTOR *imp = (void *)(base +
        nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress);
    if (!imp->OriginalFirstThunk || !imp->FirstThunk || !imp->Name || imp[1].Name ||
        lstrcmpiA((char *)base + imp->Name, "KERNEL32.DLL"))
        return 0;
    HMODULE k = GetModuleHandleA("KERNEL32.DLL");
    DWORD *names = (DWORD *)(base + imp->OriginalFirstThunk);
    DWORD *iat = (DWORD *)(base + imp->FirstThunk);
    for (int i = 0; i < 5; ++i) {
        if (!names[i] || (names[i] & IMAGE_ORDINAL_FLAG32) || !iat[i] ||
            iat[i] != (DWORD)(UINT_PTR)GetProcAddress(k, (char *)base + names[i] + 2))
            return 0;
    }
    return !names[5] && !iat[5];
}

static int signaled(HANDLE h) { return WaitForSingleObject(h, LIMIT) == WAIT_OBJECT_0; }

#endif
