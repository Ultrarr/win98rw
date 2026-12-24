/* What the Win32 test programs and probes without a C library share, on
 * top of the programs' own header (memset, memcpy, debug_out, spawn).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef GUEST_H
#define GUEST_H
#include "../../apps/app.h"

/* the messages that wait now */
static inline void pump(void)
{
    MSG m;
    while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) {
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
}

/* the switch /c or -c, in either case, in a command line */
static inline int has(const char *cmd, char c)
{
    for (; *cmd; cmd++)
        if ((*cmd == '/' || *cmd == '-') && (cmd[1] | 0x20) == c)
            return 1;
    return 0;
}

#endif
