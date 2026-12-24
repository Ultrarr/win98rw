/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "../../tests/lib/guest.h"

/* MOV EAX, 4D5250xxh: written as code since it is an immediate */
static void phase(int n)
{
#ifdef PHASE
    static BYTE code[] = { 0xB8, 0, 0x50, 0x52, 0x4D, 0xC3 };
    static BYTE *at;
    if (!at) {
        at = VirtualAlloc(NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        for (int i = 0; i < 32; i++)
            for (int k = 0; k < 6; k++)
                at[i * 16 + k] = k == 1 ? (BYTE)i : code[k];
    }
    ((void (*)(void))(at + n * 16))();
#else
    (void)n;
#endif
}
