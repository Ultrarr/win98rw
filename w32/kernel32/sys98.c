/* KERNEL32.DLL for win98rw: small calls that only Windows 9x has, or that
 * it answers in its own way: what a process is (GetProcessFlags), the
 * product's name, wake-up requests of devices, handle contexts, completion
 * ports, the caches of the national language calls, and setting the
 * computer's name and the time.
 *
 * What they return was measured on Windows 98 SE with tools/apiprobe
 * (groups "process", "settings" and "files").
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "k32.h"
#include "../../common/vendor/registry.h"

static BOOL no(DWORD err)
{
    SETERR(err);
    return FALSE;
}

/* -------------------------------------------------------- processes */

/* a running process by its id (0 is none) */
static struct proc *proc_by_pid(DWORD pid)
{
    for (u32 i = 0; i < proc_tab.cap; i++)
        if (pid && procs[i].state == P_RUN && procs[i].pid == pid)
            return &procs[i];
    SETERR(ERROR_INVALID_PARAMETER);
    return NULL;
}

#define PF_CONSOLE 0x20             /* the program is a console one */
#define PF_FILES_OEM 0x40           /* SetFileApisToOEM */
#define PF_SERVICE 0x100            /* RegisterServiceProcess */
#define PF_WIN32 0x200              /* our name: every Win32 process has it */

EXPORT DWORD WINAPI GetProcessFlags(DWORD pid)
{
    struct proc *p = proc_by_pid(pid);
    if (!p)
        return (DWORD)-1;
    return PF_WIN32 | (p->service ? PF_SERVICE : 0) | (AreFileApisANSI() ? 0 : PF_FILES_OEM) |
           (p->console ? PF_CONSOLE : 0);
}

/* Windows 9x: a "service" process is left out of the Close Program list
 * and lives on through a logoff. Recorded, the list is USER32's. */
EXPORT DWORD WINAPI RegisterServiceProcess(DWORD pid, DWORD type)
{
    struct proc *p = pid ? proc_by_pid(pid) : cur;
    if (type > 1)
        return (DWORD)no(ERROR_INVALID_PARAMETER);
    if (p)
        p->service = (u8)type;
    return p != NULL;
}

EXPORT UINT WINAPI GetErrorMode(void) { return cur->error_mode; }

/* copied like lstrcpyn's; 0, or with room for nothing its length */
EXPORT DWORD WINAPI GetProductName(LPSTR b, int n)
{
    static const char name[] = "Windows 98 ";
    if (n <= 0)
        return sizeof name - 1;
    if (b)
        lstrcpynA(b, name, n);
    return 0;
}

EXPORT BOOL WINAPI GetDaylightFlag(void) { return FALSE; }
EXPORT BOOL WINAPI SetDaylightFlag(BOOL on) { return TRUE; }

/* slots for the system DLLs; Windows 9x keeps them apart, a program cannot
 * tell */
EXPORT DWORD WINAPI TlsAllocInternal(void) { return TlsAlloc(); }
EXPORT BOOL WINAPI TlsFreeInternal(DWORD i) { return TlsFree(i); }

/* ---------------------------------------------------------- handles */

EXPORT DWORD WINAPI GetHandleContext(HANDLE h) { return (DWORD)no(ERROR_INVALID_HANDLE); }
EXPORT BOOL WINAPI SetHandleContext(HANDLE h, DWORD c) { return no(ERROR_INVALID_HANDLE); }

/* the device behind an open file: it has power, and wakes nothing up */
EXPORT BOOL WINAPI GetDevicePowerState(HANDLE h, BOOL *on)
{
    if (h_ref(h, H_FILE) < 0)
        return no(ERROR_INVALID_PARAMETER);
    *on = TRUE;
    SETERR(0);
    return TRUE;
}

EXPORT BOOL WINAPI RequestDeviceWakeup(HANDLE h) { return no(h_ref(h, H_FILE) < 0 ? ERROR_INVALID_PARAMETER : 0); }
EXPORT BOOL WINAPI CancelDeviceWakeupRequest(HANDLE h)
{
    return h_ref(h, H_FILE) < 0 ? no(ERROR_INVALID_PARAMETER) : FALSE;
}
EXPORT BOOL WINAPI SetMessageWaitingIndicator(HANDLE h, ULONG n) { return no(ERROR_INVALID_PARAMETER); }

/* there are no completion ports, and no overlapped file input or output */
EXPORT BOOL WINAPI GetQueuedCompletionStatus(HANDLE port, LPDWORD n, PULONG_PTR key, LPOVERLAPPED *o, DWORD ms)
{
    if (o)
        *o = NULL;
    return no(ERROR_NOT_SUPPORTED);
}
static BOOL no_file_ex(HANDLE h)
{
    return no(h_ref(h, H_FILE) < 0 ? ERROR_INVALID_HANDLE : ERROR_NOT_SUPPORTED);
}
EXPORT BOOL WINAPI ReadFileEx(HANDLE h, LPVOID b, DWORD n, LPOVERLAPPED o, LPOVERLAPPED_COMPLETION_ROUTINE f)
{
    return no_file_ex(h);
}
EXPORT BOOL WINAPI WriteFileEx(HANDLE h, LPCVOID b, DWORD n, LPOVERLAPPED o, LPOVERLAPPED_COMPLETION_ROUTINE f)
{
    return no_file_ex(h);
}

/* -------------------------------------------------------- national */

/* the settings are read when they are asked for: no cache to throw away */
EXPORT BOOL WINAPI InvalidateNLSCache(void) { return TRUE; }
EXPORT BOOL WINAPI ResetNLSUserInfoCache(void) { return TRUE; }
EXPORT BOOL WINAPI NotifyNLSUserCache(DWORD a, DWORD b, DWORD c) { return FALSE; }

/* ----------------------------------------------- settings of the machine */

/* a REG_SZ value; 0 or the error */
u32 k32_reg_set(HKEY root, const char *key, const char *name, const char *v)
{
    u32 k = 0, a[3] = { (u32)root, (u32)key, (u32)&k };
    u32 e = k32_kcall(VMM_REG_CREATE_KEY, a);
    if (e)
        return e;
    u32 s[6] = { k, (u32)name, 0, REG_SZ, (u32)v, strlen(v) + 1 }, c[1] = { k };
    e = k32_kcall(VMM_REG_SET_VALUE_EX, s);
    k32_kcall(VMM_REG_FLUSH_KEY, c);
    k32_kcall(VMM_REG_CLOSE_KEY, c);
    return e;
}

#define NAME_KEY "System\\CurrentControlSet\\Control\\ComputerName\\ComputerName"
static char computer[MAX_COMPUTERNAME_LENGTH + 1];  /* as it was when Windows started */
static u8 computer_read;

static void computer_name(void)
{
    if (computer_read)
        return;
    if (!k32_reg_str(HKEY_LOCAL_MACHINE, NAME_KEY, "ComputerName", computer, sizeof computer) || !computer[0]) {
        DWORD k = GetEnvironmentVariableA("COMPUTERNAME", computer, sizeof computer);
        if (!k || k >= sizeof computer)
            lstrcpyA(computer, "WIN98RW");
    }
    computer_read = 1;
}

/* the registry's, or the DOS environment's COMPUTERNAME, or WIN98RW */
EXPORT BOOL WINAPI GetComputerNameA(LPSTR b, LPDWORD n)
{
    computer_name();
    DWORD k = strlen(computer);
    if (*n <= k) {
        *n = k + 1;
        return no(ERROR_BUFFER_OVERFLOW);
    }
    lstrcpyA(b, computer);
    *n = k;
    return TRUE;
}

/* the name the next start of Windows takes; any characters will do */
EXPORT BOOL WINAPI SetComputerNameA(LPCSTR name)
{
    computer_name();                    /* what GetComputerName goes on returning */
    if (!name)
        return TRUE;
    if (strlen(name) > MAX_COMPUTERNAME_LENGTH)
        return no(ERROR_BUFFER_OVERFLOW);
    u32 e = k32_reg_set(HKEY_LOCAL_MACHINE, NAME_KEY, "ComputerName", name);
    return e ? no(e) : TRUE;
}

/* The clock keeps the local time and there are no time zones (time.c), so
 * the system time is that. */
EXPORT BOOL WINAPI SetSystemTime(const SYSTEMTIME *t)
{
    FILETIME ft;
    if (t->wHour > 23 || t->wMinute > 59 || t->wSecond > 59 || !SystemTimeToFileTime(t, &ft))
        return no(ERROR_INVALID_DATA);
    return SetLocalTime(t);
}
