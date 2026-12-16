/* USER32.DLL for win98rw: WM_POWERBROADCAST, standby and suspend.
 *
 * The kernel asks the APM BIOS for its events (kernel/apm.c); a thread of
 * USER32 (W98RW_PowerThread, the shell starts it) waits for them without
 * being run (KERNEL32's W98RW_WaitPower) and tells every top-level window,
 * as Windows 98 does (docs/cleanroom/apm.md):
 *   battery low                  PBT_APMBATTERYLOW
 *   mains or battery changed     PBT_APMPOWERSTATUSCHANGE
 *   woke from suspend, standby   PBT_APMRESUMESUSPEND, PBT_APMRESUMESTANDBY
 *   woke after a critical one    PBT_APMRESUMECRITICAL
 *   an OEM event (0400h-04FFh)   PBT_APMOEMEVENT, the code in lParam
 * A standby or suspend request of the BIOS (the lid, a key, a timer) is
 * asked of the programs (PBT_APMQUERYSTANDBY/PBT_APMQUERYSUSPEND); any
 * one answering BROADCAST_QUERY_DENY stops it (PBT_APMQUERY*FAILED and
 * the BIOS is told no), else they are told (PBT_APMSTANDBY/PBT_APMSUSPEND)
 * and the machine sleeps. A critical suspend is not asked. KERNEL32's
 * SetSystemPowerState comes here too (W98RW_PowerSleep).
 *
 * A window that does not answer within HUNG_MS is passed over (our
 * choice: as ExitWindowsEx, one hung program does not keep the machine
 * awake or the others waiting).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"
#include "../lib/vendor.h"
#include "../../common/vendor/platform.h"

#ifndef PBT_APMQUERYSUSPEND
#define PBT_APMQUERYSUSPEND 0x0000
#define PBT_APMQUERYSTANDBY 0x0001
#define PBT_APMQUERYSUSPENDFAILED 0x0002
#define PBT_APMQUERYSTANDBYFAILED 0x0003
#define PBT_APMSUSPEND 0x0004
#define PBT_APMSTANDBY 0x0005
#define PBT_APMRESUMECRITICAL 0x0006
#define PBT_APMRESUMESUSPEND 0x0007
#define PBT_APMRESUMESTANDBY 0x0008
#define PBT_APMBATTERYLOW 0x0009
#define PBT_APMPOWERSTATUSCHANGE 0x000A
#define PBT_APMOEMEVENT 0x000B
#endif
#ifndef BROADCAST_QUERY_DENY
#define BROADCAST_QUERY_DENY 0x424D5144
#endif

/* WM_POWERBROADCAST to every top-level window; 1 when one said no */
static int broadcast(WPARAM what, LPARAM lp)
{
    int denied = 0;
    HWND list[256];
    int n = 0;
    wnd_init();
    for (struct wnd *w = desktop->child; w && n < 256; w = w->next)
        list[n++] = w->h;           /* a window may go while another answers */
    for (int i = 0; i < n; i++) {
        DWORD_PTR r = 0;
        if (IsWindow(list[i]) &&
            SendMessageTimeoutA(list[i], WM_POWERBROADCAST, what, lp, SMTO_ABORTIFHUNG, HUNG_MS, &r) &&
            r == BROADCAST_QUERY_DENY)
            denied = 1;
    }
    return denied;
}

/* ask (unless force), tell, sleep: TRUE once the machine has woken */
static BOOL go_to_sleep(BOOL suspend, BOOL force, int request)
{
    unsigned b;
    if (!force && broadcast(suspend ? PBT_APMQUERYSUSPEND : PBT_APMQUERYSTANDBY, 1)) {
        broadcast(suspend ? PBT_APMQUERYSUSPENDFAILED : PBT_APMQUERYSTANDBYFAILED, 0);
        if (request) {
            b = 5;                  /* the BIOS's request is refused */
            vendor(W98RW_APM_SET_STATE, &b, NULL, NULL, 0);
        }
        return FALSE;
    }
    broadcast(suspend ? PBT_APMSUSPEND : PBT_APMSTANDBY, 0);
    b = suspend ? 2 : 1;
    if (vendor(W98RW_APM_SET_STATE, &b, NULL, NULL, 0)) {
        SetLastError(ERROR_GEN_FAILURE);
        return FALSE;
    }
    return TRUE;                    /* PBT_APMRESUME* come from the power thread */
}

/* KERNEL32's SetSystemPowerState */
EXPORT BOOL WINAPI W98RW_PowerSleep(BOOL suspend, BOOL force)
{
    return go_to_sleep(suspend, force, 0);
}

static void event(unsigned code)
{
    switch (code) {
    case 0x0001: case 0x0009:       /* standby request */
        go_to_sleep(FALSE, FALSE, 1);
        break;
    case 0x0002: case 0x000A:       /* suspend request */
        go_to_sleep(TRUE, FALSE, 1);
        break;
    case 0x0008:                    /* critical suspend: not asked */
        go_to_sleep(TRUE, TRUE, 1);
        break;
    case 0x0003:
        broadcast(PBT_APMRESUMESUSPEND, 0);
        break;
    case 0x0004:
        broadcast(PBT_APMRESUMECRITICAL, 0);
        break;
    case 0x000B:
        broadcast(PBT_APMRESUMESTANDBY, 0);
        break;
    case 0x0005:
        broadcast(PBT_APMBATTERYLOW, 0);
        break;
    case 0x0006:
        broadcast(PBT_APMPOWERSTATUSCHANGE, 0);
        break;
    default:
        if (code >= 0x0400 && code <= 0x04FF)
            broadcast(PBT_APMOEMEVENT, (LPARAM)code);
    }
}

EXPORT DWORD WINAPI W98RW_PowerThread(LPVOID unused)
{
    (void)unused;
    DWORD (WINAPI *wait)(DWORD) =
        (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "W98RW_WaitPower");
    if (!wait)
        return 1;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    DWORD next = wait(0xFFFFFFFFu);     /* the count now: returns at once (or never, without APM) */
    for (;;) {
        DWORD last = wait(next);
        while (next != last) {
            unsigned b = next, c = 0;
            if (vendor(W98RW_APM_EVENT, &b, &c, NULL, 0))
                break;
            if (c - next > 16)
                next = c - 16;      /* the ring went round: the oldest are gone */
            else {
                if (b)
                    event(b);
                next++;
            }
            last = c;
        }
        next = last;
    }
}
