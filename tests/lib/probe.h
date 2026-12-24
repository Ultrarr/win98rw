/* The log of a probe that also runs on Windows 98: a file there, and the
 * emulator's debug console in both. One that writes from several threads
 * defines PROBE_THREADS first.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef PROBE_H
#define PROBE_H
#include "guest.h"

static HANDLE log_file;                 /* NULL: the debug console alone */
#ifdef PROBE_THREADS
static CRITICAL_SECTION log_cs;
#endif

/* C:\NAME.LOG from now on: OPEN_ALWAYS goes on after what it has,
 * CREATE_ALWAYS starts it anew. 0: no such file. */
static inline int log_open(const char *name, DWORD how)
{
    char path[MAX_PATH];
    wsprintfA(path, "C:\\%s.LOG", name);
    HANDLE f = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, how, 0, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return 0;
    log_file = f;
    return 1;
}

/* a line, on the disk before the next one: the probe may hang the machine.
 * Several of its processes may write to the file. */
static void note(const char *s)
{
#ifdef PROBE_THREADS
    EnterCriticalSection(&log_cs);
#endif
    if (log_file) {
        DWORD n;
        SetFilePointer(log_file, 0, NULL, FILE_END);
        WriteFile(log_file, s, (DWORD)lstrlenA(s), &n, NULL);
        WriteFile(log_file, "\r\n", 2, &n, NULL);
        FlushFileBuffers(log_file);
    }
    debug_out(s);
    debug_out("\n");
#ifdef PROBE_THREADS
    LeaveCriticalSection(&log_cs);
#endif
}

#endif
