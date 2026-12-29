/* ADVAPI32.DLL for win98rw: the registry (Reg*A) and the few other calls
 * Windows 98's ADVAPI32 answers.
 *
 * The registry itself is in the kernel (kernel/regapi.c), shared with the
 * VxDs; it is reached through the DPMI host's vendor entry point
 * (INT 2Fh AX=168Ah, "W98RW"). A changed hive is written back to
 * SYSTEM.DAT or USER.DAT two seconds after the last change, or ten after
 * the first when a program keeps writing (from the
 * first program that waits for messages then), when a program that uses
 * the registry ends, and by RegFlushKey: the kernel hands over the file
 * image, this DLL writes it (the old file is kept as SYSTEM.DA0 /
 * USER.DA0, like Windows 98's backup). So a setting survives the power
 * switch soon after it was made, not only an orderly exit.
 *
 * The Unicode registry calls and the NT security calls fail with
 * ERROR_CALL_NOT_IMPLEMENTED, as they do on Windows 98.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define WIN32_LEAN_AND_MEAN
#define _ADVAPI32_
#include <windows.h>
#include "../lib/vendor.h"
#include "writer.h"
#include "../../common/vendor/registry.h"

#define EXPORT __declspec(dllexport)
typedef unsigned int u32;

#pragma GCC diagnostic ignored "-Wunused-parameter"

/* ------------------------------------------------- the kernel's API */

/* the registry calls of the vendor API (kernel/regapi.c):
 * fn with up to 12 dword arguments; a Win32 error code */
static LONG kcall(u32 fn, u32 a0, u32 a1, u32 a2, u32 a3, u32 a4, u32 a5, u32 a6, u32 a7,
                  u32 a8, u32 a9, u32 a10, u32 a11)
{
    u32 args[12] = { a0, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11 }, b = (u32)args;
    if (!vendor_have())
        return ERROR_CALL_NOT_IMPLEMENTED;
    return (LONG)vendor(fn, &b, NULL, NULL, 0);
}
#define K(fn, ...) kcall_n(fn, __VA_ARGS__, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0)
#define kcall_n(fn, a, b, c, d, e, f, g, h, i, j, k, l, ...) \
    kcall(fn, (u32)(a), (u32)(b), (u32)(c), (u32)(d), (u32)(e), (u32)(f), (u32)(g), (u32)(h), \
          (u32)(i), (u32)(j), (u32)(k), (u32)(l))

/* ------------------------------------------------------ saving hives */

/* Only a full disk can justify making space by removing a backup. */
static DWORD write_file(const char *path, const void *buf, DWORD n)
{
    HANDLE h = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        DWORD err = GetLastError();
        return err ? err : ERROR_WRITE_FAULT;
    }
    DWORD put = 0;
    BOOL ok = WriteFile(h, buf, n, &put, NULL);
    DWORD err = ok ? ERROR_SUCCESS : GetLastError();
    if (!ok && !err)
        err = ERROR_WRITE_FAULT;
    if (ok && put != n)
        err = ERROR_DISK_FULL;
    if (!CloseHandle(h) && !err)
        err = ERROR_WRITE_FAULT;
    if (err)
        DeleteFileA(path);
    return err;
}

static void plain(const char *path)  /* Windows 98 marks its hives read-only */
{
    SetFileAttributesA(path, FILE_ATTRIBUTE_NORMAL);
}

/* a file in the registry's directory (at most 127 characters) */
static char *hive_file(char *p, const char *dir, const char *name, const char *ext)
{
    return lstrcatA(lstrcatA(lstrcpyA(p, dir), name), ext);
}

static LONG save_hive(const char *dir, u32 hive)
{
    const char *name = hive ? "USER" : "SYSTEM";
    char tmp[160], dat[160], old[160];
    hive_file(tmp, dir, name, ".$$$");
    hive_file(dat, dir, name, ".DAT");
    hive_file(old, dir, name, ".DA0");
    DWORD len = 0;
    LONG r = K(W98RW_REG_HIVE_IMAGE, hive, 0, &len);
    if (r)
        return r;
    void *buf = HeapAlloc(GetProcessHeap(), 0, len);
    if (!buf)
        return ERROR_OUTOFMEMORY;
    DWORD version = 0;
    r = K(W98RW_REG_HIVE_SNAPSHOT, hive, buf, &len, &version);
    if (r) {
        HeapFree(GetProcessHeap(), 0, buf);
        return r;
    }
    DWORD attr = GetFileAttributesA(dat);
    int have = attr != INVALID_FILE_ATTRIBUTES;
    if ((!have && GetLastError() != ERROR_FILE_NOT_FOUND) || (have && (attr & FILE_ATTRIBUTE_DIRECTORY))) {
        HeapFree(GetProcessHeap(), 0, buf);
        return ERROR_REGISTRY_IO_FAILED;
    }
    DWORD err = write_file(tmp, buf, len);
    if (have && (err == ERROR_DISK_FULL || err == ERROR_HANDLE_DISK_FULL)) {
        if (!(GetFileAttributesA(old) & FILE_ATTRIBUTE_DIRECTORY)) {
            plain(old);
            if (DeleteFileA(old))
                err = write_file(tmp, buf, len);
        }
    }
    HeapFree(GetProcessHeap(), 0, buf);
    if (err)
        return ERROR_REGISTRY_IO_FAILED;
    /* Leave the previous backup available for rollback until both
     * renames have succeeded. Never unlink the current hive. */
    char spare[MAX_PATH];
    int aside = 0;
    if (have) {
        DWORD backup = GetFileAttributesA(old);
        if (backup != INVALID_FILE_ATTRIBUTES) {
            if ((backup & FILE_ATTRIBUTE_DIRECTORY) || !GetTempFileNameA(dir, "REG", 0, spare) || !DeleteFileA(spare))
                goto failed;
            plain(old);
            if (!MoveFileA(old, spare))
                goto failed;
            aside = 1;
        }
        plain(dat);
        if (!MoveFileA(dat, old))
            goto failed;
    }
    if (!MoveFileA(tmp, dat)) {
        if (have)
            MoveFileA(old, dat);
        goto failed;
    }
    if (aside)
        DeleteFileA(spare);
    return K(W98RW_REG_HIVE_COMMIT, hive, version);

failed:
    if (aside)
        MoveFileA(spare, old);
    DeleteFileA(tmp);
    return ERROR_REGISTRY_IO_FAILED;
}

static LONG save_changed(void)
{
    char dir[128];
    DWORD dirty = 0;
    LONG r = K(W98RW_REG_HIVE_INFO, dir, &dirty), r2 = ERROR_SUCCESS;
    if (r)
        return r;
    for (u32 h = 0; h < 2; h++)
        if (dirty & (1u << h)) {
            LONG e = save_hive(dir, h);
            if (e)
                r2 = e;
            else if (h == 0) {      /* SYSTEM.REG was imported into the hive */
                char p[160];
                DeleteFileA(hive_file(p, dir, "SYSTEM", ".REG"));
            }
        }
    return r2;
}

/* Changes made through this DLL wait to be written: `changed` since
 * changed_at (GetTickCount). All of this is one copy for every process
 * (the DLL is in the shared arena). */
#define SAVE_DELAY 2000u            /* ms of quiet before the hives are written */
#define SAVE_LATEST 10000u          /* or since the first change, when a program keeps writing */
#define SAVE_RETRY 30000u           /* after a write that failed (a full or read-only disk) */
static int changed, failed;
static CRITICAL_SECTION writer;
static DWORD changes;
static DWORD changed_at, first_at, failed_at;   /* the last change, the first one not written */

static LONG save(void)
{
    if (!take_writer(&writer))
        return ERROR_BUSY;
    /* Keep the idle retry pending if this thread exits during I/O. */
    DWORD before = changes;
    LONG r = save_changed();
    failed = r != ERROR_SUCCESS;
    if (failed) {
        failed_at = GetTickCount();
        if (!changed)
            first_at = changed_at = failed_at;
        changed = 1;
    } else if (changes == before)
        changed = 0;
    LeaveCriticalSection(&writer);
    return r;
}

static int hooked;                  /* KERNEL32 calls idle_save */
static void WINAPI idle_save(void);

/* on: KERNEL32 calls idle_save from every wait for messages; off: no more.
 * Only while a change waits: each Sleep(0) of every program pays for it. */
static void idle_hook(int on)
{
    static void (WINAPI *add)(void (WINAPI *)(void)), (WINAPI *drop)(void (WINAPI *)(void));
    if (!add) {
        HMODULE k = GetModuleHandleA("KERNEL32");
        add = (void *)GetProcAddress(k, "W98RW_AddIdleHook");
        drop = (void *)GetProcAddress(k, "W98RW_RemoveIdleHook");
    }
    if (add && drop)
        (on ? add : drop)(idle_save);
    hooked = on;
}

static void WINAPI idle_save(void)
{
    if (!changed) {
        idle_hook(0);
        return;
    }
    DWORD now = GetTickCount();
    if ((now - changed_at >= SAVE_DELAY || now - first_at >= SAVE_LATEST) &&
        (!failed || now - failed_at >= SAVE_RETRY))
        save();
}

/* KERNEL32 calls this in every shared DLL when a process ends */
EXPORT void WINAPI W98RW_ProcessEnd(DWORD pid)
{
    if (changed)
        save();
}

/* r: the result of a call that changes the registry */
static LONG wrote(LONG r)
{
    if (r != ERROR_SUCCESS)
        return r;
    changes++;
    changed_at = GetTickCount();
    if (!changed)
        first_at = changed_at;
    changed = 1;
    if (!hooked)
        idle_hook(1);
    return r;
}

/* The CREG image of a hive (0 HKEY_LOCAL_MACHINE, 1 HKEY_USERS) as the
 * kernel has it now; buf NULL: *len gets the size. For the win98rw tools
 * that edit the registry as a whole (common/regstore.c). */
EXPORT LONG WINAPI W98RW_GetHive(DWORD hive, BYTE *buf, DWORD *len)
{
    if (!len || hive > 1)
        return ERROR_INVALID_PARAMETER;
    return K(W98RW_REG_HIVE_IMAGE, hive, buf, len);
}

/* ---------------------------------------------------------- registry */

EXPORT LONG WINAPI RegOpenKeyA(HKEY k, LPCSTR sub, PHKEY out)
{
    if (!out)
        return ERROR_INVALID_PARAMETER;
    *out = NULL;
    return K(VMM_REG_OPEN_KEY, k, sub, out);
}

EXPORT LONG WINAPI RegOpenKeyExA(HKEY k, LPCSTR sub, DWORD opt, REGSAM sam, PHKEY out)
{
    return RegOpenKeyA(k, sub, out);
}

EXPORT LONG WINAPI RegCreateKeyA(HKEY k, LPCSTR sub, PHKEY out)
{
    if (!out)
        return ERROR_INVALID_PARAMETER;
    *out = NULL;
    return wrote(K(VMM_REG_CREATE_KEY, k, sub, out));
}

EXPORT LONG WINAPI RegCreateKeyExA(HKEY k, LPCSTR sub, DWORD res, LPSTR cls, DWORD opt, REGSAM sam,
                                    LPSECURITY_ATTRIBUTES sa, PHKEY out, LPDWORD disp)
{
    if (!out)
        return ERROR_INVALID_PARAMETER;
    LONG r = RegOpenKeyA(k, sub, out);
    if (r == ERROR_SUCCESS) {
        if (disp)
            *disp = REG_OPENED_EXISTING_KEY;
        return r;
    }
    if (r != ERROR_FILE_NOT_FOUND)
        return r;
    r = RegCreateKeyA(k, sub, out);
    if (r == ERROR_SUCCESS && disp)
        *disp = REG_CREATED_NEW_KEY;
    return r;
}

EXPORT LONG WINAPI RegCloseKey(HKEY k) { return K(VMM_REG_CLOSE_KEY, k); }

EXPORT LONG WINAPI RegDeleteKeyA(HKEY k, LPCSTR sub)
{
    if (!sub || !*sub)
        return ERROR_BADKEY;        /* the key itself: not on 9x */
    return wrote(K(VMM_REG_DELETE_KEY, k, sub));
}

EXPORT LONG WINAPI RegDeleteValueA(HKEY k, LPCSTR name) { return wrote(K(VMM_REG_DELETE_VALUE, k, name ? name : "")); }

EXPORT LONG WINAPI RegEnumKeyA(HKEY k, DWORD i, LPSTR name, DWORD cch)
{
    if (!name)
        return ERROR_INVALID_PARAMETER;
    return K(VMM_REG_ENUM_KEY, k, i, name, cch);
}

EXPORT LONG WINAPI RegEnumKeyExA(HKEY k, DWORD i, LPSTR name, LPDWORD cch, LPDWORD res, LPSTR cls,
                                  LPDWORD ccls, PFILETIME ft)
{
    if (!name || !cch)
        return ERROR_INVALID_PARAMETER;
    LONG r = K(VMM_REG_ENUM_KEY, k, i, name, *cch);
    if (r == ERROR_SUCCESS)
        *cch = (DWORD)lstrlenA(name);
    if (cls && ccls && *ccls)
        cls[0] = 0;
    if (ccls)
        *ccls = 0;
    if (ft)
        ft->dwLowDateTime = ft->dwHighDateTime = 0;
    return r;
}

EXPORT LONG WINAPI RegEnumValueA(HKEY k, DWORD i, LPSTR name, LPDWORD cch, LPDWORD res, LPDWORD type,
                                  LPBYTE data, LPDWORD cb)
{
    if (!name || !cch || (data && !cb))
        return ERROR_INVALID_PARAMETER;
    return K(VMM_REG_ENUM_VALUE, k, i, name, cch, 0, type, data, cb);
}

EXPORT LONG WINAPI RegQueryValueA(HKEY k, LPCSTR sub, LPSTR data, PLONG cb)
{
    return K(VMM_REG_QUERY_VALUE, k, sub, data, cb);
}

EXPORT LONG WINAPI RegQueryValueExA(HKEY k, LPCSTR name, LPDWORD res, LPDWORD type, LPBYTE data, LPDWORD cb)
{
    if (data && !cb)
        return ERROR_INVALID_PARAMETER;
    return K(VMM_REG_QUERY_VALUE_EX, k, name ? name : "", 0, type, data, cb);
}

EXPORT LONG WINAPI RegSetValueA(HKEY k, LPCSTR sub, DWORD type, LPCSTR data, DWORD cb)
{
    if (type != REG_SZ || !data)
        return ERROR_INVALID_PARAMETER;
    return wrote(K(VMM_REG_SET_VALUE, k, sub, type, data, cb));
}

EXPORT LONG WINAPI RegSetValueExA(HKEY k, LPCSTR name, DWORD res, DWORD type, const BYTE *data, DWORD cb)
{
    if (cb && !data)
        return ERROR_INVALID_PARAMETER;
    return wrote(K(VMM_REG_SET_VALUE_EX, k, name ? name : "", 0, type, data, cb));
}

EXPORT LONG WINAPI RegQueryInfoKeyA(HKEY k, LPSTR cls, LPDWORD ccls, LPDWORD res, LPDWORD subkeys,
                                     LPDWORD maxsub, LPDWORD maxcls, LPDWORD values, LPDWORD maxvname,
                                     LPDWORD maxvdata, LPDWORD secdesc, PFILETIME ft)
{
    return K(VMM_REG_QUERY_INFO_KEY, k, cls, ccls, 0, subkeys, maxsub, maxcls, values, maxvname, maxvdata, secdesc, ft);
}

EXPORT LONG WINAPI RegFlushKey(HKEY k)
{
    LONG r = K(VMM_REG_FLUSH_KEY, k);
    return r ? r : save();
}

EXPORT LONG WINAPI RegNotifyChangeKeyValue(HKEY k, BOOL sub, DWORD filter, HANDLE ev, BOOL async)
{
    return ERROR_CALL_NOT_IMPLEMENTED;
}

EXPORT LONG WINAPI RegConnectRegistryA(LPCSTR machine, HKEY k, PHKEY out)
{
    if (machine && *machine)
        return ERROR_BAD_NETPATH;
    return RegOpenKeyA(k, NULL, out);
}

/* Unicode registry: not on Windows 98 */
#define NOT_ON_9X(name, ...) EXPORT LONG WINAPI name(__VA_ARGS__) { return ERROR_CALL_NOT_IMPLEMENTED; }
NOT_ON_9X(RegOpenKeyW, HKEY k, LPCWSTR s, PHKEY o)
NOT_ON_9X(RegOpenKeyExW, HKEY k, LPCWSTR s, DWORD a, REGSAM b, PHKEY o)
NOT_ON_9X(RegCreateKeyW, HKEY k, LPCWSTR s, PHKEY o)
NOT_ON_9X(RegCreateKeyExW, HKEY k, LPCWSTR s, DWORD a, LPWSTR c, DWORD d, REGSAM e, LPSECURITY_ATTRIBUTES f, PHKEY o, LPDWORD g)
NOT_ON_9X(RegDeleteKeyW, HKEY k, LPCWSTR s)
NOT_ON_9X(RegDeleteValueW, HKEY k, LPCWSTR s)
NOT_ON_9X(RegEnumKeyW, HKEY k, DWORD i, LPWSTR n, DWORD c)
NOT_ON_9X(RegEnumKeyExW, HKEY k, DWORD i, LPWSTR n, LPDWORD c, LPDWORD r, LPWSTR l, LPDWORD m, PFILETIME f)
NOT_ON_9X(RegEnumValueW, HKEY k, DWORD i, LPWSTR n, LPDWORD c, LPDWORD r, LPDWORD t, LPBYTE d, LPDWORD b)
NOT_ON_9X(RegQueryValueW, HKEY k, LPCWSTR s, LPWSTR d, PLONG c)
NOT_ON_9X(RegQueryValueExW, HKEY k, LPCWSTR n, LPDWORD r, LPDWORD t, LPBYTE d, LPDWORD c)
NOT_ON_9X(RegSetValueW, HKEY k, LPCWSTR s, DWORD t, LPCWSTR d, DWORD c)
NOT_ON_9X(RegSetValueExW, HKEY k, LPCWSTR n, DWORD r, DWORD t, const BYTE *d, DWORD c)
NOT_ON_9X(RegQueryInfoKeyW, HKEY k, LPWSTR c, LPDWORD a, LPDWORD r, LPDWORD b, LPDWORD d, LPDWORD e, LPDWORD f, LPDWORD g, LPDWORD h, LPDWORD i, PFILETIME j)

/* ------------------------------------------------------------- other */

static BOOL fail(DWORD e)
{
    SetLastError(e);
    return FALSE;
}

EXPORT BOOL WINAPI GetUserNameA(LPSTR buf, LPDWORD n)
{
    char name[64] = "User";
    DWORD len = sizeof name, type;
    HKEY k;
    if (RegOpenKeyA(HKEY_LOCAL_MACHINE, "Network\\Logon", &k) == ERROR_SUCCESS) {
        if (RegQueryValueExA(k, "username", NULL, &type, (BYTE *)name, &len) != ERROR_SUCCESS ||
            type != REG_SZ || !name[0])
            lstrcpyA(name, "User");
        RegCloseKey(k);
    }
    name[sizeof name - 1] = 0;
    DWORD need = (DWORD)lstrlenA(name) + 1;
    if (!buf || !n || *n < need) {
        if (n)
            *n = need;
        return fail(ERROR_INSUFFICIENT_BUFFER);
    }
    lstrcpyA(buf, name);
    *n = need;
    return TRUE;
}

/* Security descriptors are plain data: building one works on Windows 98
 * too, and the objects it is then given to ignore it. InstallShield 5
 * builds one for its uninstaller log and gives up if it cannot. */
EXPORT BOOL WINAPI InitializeSecurityDescriptor(PSECURITY_DESCRIPTOR d, DWORD rev)
{
    if (!d || rev != SECURITY_DESCRIPTOR_REVISION)
        return fail(ERROR_INVALID_PARAMETER);
    SECURITY_DESCRIPTOR z = { .Revision = SECURITY_DESCRIPTOR_REVISION };
    *(SECURITY_DESCRIPTOR *)d = z;
    return TRUE;
}

EXPORT BOOL WINAPI IsValidSecurityDescriptor(PSECURITY_DESCRIPTOR d)
{
    return d && ((SECURITY_DESCRIPTOR *)d)->Revision == SECURITY_DESCRIPTOR_REVISION;
}

static SECURITY_DESCRIPTOR *sd_abs(PSECURITY_DESCRIPTOR d)
{
    SECURITY_DESCRIPTOR *s = d;
    if (!IsValidSecurityDescriptor(d) || (s->Control & SE_SELF_RELATIVE)) {
        fail(ERROR_INVALID_SECURITY_DESCR);
        return NULL;
    }
    return s;
}

EXPORT BOOL WINAPI SetSecurityDescriptorDacl(PSECURITY_DESCRIPTOR d, BOOL present, PACL acl, BOOL def)
{
    SECURITY_DESCRIPTOR *s = sd_abs(d);
    if (!s)
        return FALSE;
    s->Control &= ~(SE_DACL_PRESENT | SE_DACL_DEFAULTED);
    s->Dacl = present ? acl : NULL;
    if (present)
        s->Control |= SE_DACL_PRESENT | (def ? SE_DACL_DEFAULTED : 0);
    return TRUE;
}

#define SD_SID(name, field, defaulted)                                    \
    EXPORT BOOL WINAPI name(PSECURITY_DESCRIPTOR d, PSID sid, BOOL def)    \
    {                                                                      \
        SECURITY_DESCRIPTOR *s = sd_abs(d);                                \
        if (!s)                                                            \
            return FALSE;                                                  \
        s->field = sid;                                                    \
        s->Control = (s->Control & ~defaulted) | (def ? defaulted : 0);    \
        return TRUE;                                                       \
    }
SD_SID(SetSecurityDescriptorOwner, Owner, SE_OWNER_DEFAULTED)
SD_SID(SetSecurityDescriptorGroup, Group, SE_GROUP_DEFAULTED)

/* NT security: not on Windows 98 */
#define ABSENT(ret, name, ...) EXPORT ret WINAPI name(__VA_ARGS__) { return (ret)fail(ERROR_CALL_NOT_IMPLEMENTED); }
#define NT_ONLY(name, ...) ABSENT(BOOL, name, __VA_ARGS__)
NT_ONLY(OpenProcessToken, HANDLE p, DWORD a, PHANDLE t)
NT_ONLY(OpenThreadToken, HANDLE p, DWORD a, BOOL s, PHANDLE t)
NT_ONLY(LookupPrivilegeValueA, LPCSTR s, LPCSTR n, PLUID l)
NT_ONLY(AdjustTokenPrivileges, HANDLE t, BOOL d, PTOKEN_PRIVILEGES n, DWORD l, PTOKEN_PRIVILEGES p, PDWORD r)
NT_ONLY(GetTokenInformation, HANDLE t, TOKEN_INFORMATION_CLASS c, LPVOID i, DWORD l, PDWORD r)
NT_ONLY(AllocateAndInitializeSid, PSID_IDENTIFIER_AUTHORITY a, BYTE n, DWORD s0, DWORD s1, DWORD s2, DWORD s3, DWORD s4, DWORD s5, DWORD s6, DWORD s7, PSID *s)
NT_ONLY(CheckTokenMembership, HANDLE t, PSID s, PBOOL m)
NT_ONLY(EqualSid, PSID a, PSID b)
NT_ONLY(CopySid, DWORD n, PSID d, PSID s)
NT_ONLY(SetThreadToken, PHANDLE th, HANDLE t)
NT_ONLY(SetTokenInformation, HANDLE t, TOKEN_INFORMATION_CLASS c, LPVOID i, DWORD l)
NT_ONLY(DuplicateToken, HANDLE t, SECURITY_IMPERSONATION_LEVEL l, PHANDLE n)
NT_ONLY(RevertToSelf, void)
NT_ONLY(PrivilegeCheck, HANDLE t, PPRIVILEGE_SET p, LPBOOL r)
NT_ONLY(MakeSelfRelativeSD, PSECURITY_DESCRIPTOR a, PSECURITY_DESCRIPTOR r, LPDWORD n)
NT_ONLY(MakeAbsoluteSD, PSECURITY_DESCRIPTOR r, PSECURITY_DESCRIPTOR a, LPDWORD an, PACL d, LPDWORD dn,
        PACL s, LPDWORD sn, PSID o, LPDWORD on, PSID g, LPDWORD gn)
NT_ONLY(GetSecurityDescriptorOwner, PSECURITY_DESCRIPTOR d, PSID *o, LPBOOL f)
NT_ONLY(GetSecurityDescriptorGroup, PSECURITY_DESCRIPTOR d, PSID *g, LPBOOL f)
NT_ONLY(GetSecurityDescriptorControl, PSECURITY_DESCRIPTOR d, PSECURITY_DESCRIPTOR_CONTROL c, LPDWORD r)
NT_ONLY(InitializeAcl, PACL a, DWORD n, DWORD r)
NT_ONLY(GetAce, PACL a, DWORD i, LPVOID *ace)
NT_ONLY(AddAccessAllowedAce, PACL a, DWORD r, DWORD m, PSID s)
NT_ONLY(AddAccessDeniedAce, PACL a, DWORD r, DWORD m, PSID s)
NT_ONLY(GetFileSecurityA, LPCSTR f, SECURITY_INFORMATION i, PSECURITY_DESCRIPTOR d, DWORD n, LPDWORD r)
NT_ONLY(SetFileSecurityA, LPCSTR f, SECURITY_INFORMATION i, PSECURITY_DESCRIPTOR d)
NT_ONLY(SetFileSecurityW, LPCWSTR f, SECURITY_INFORMATION i, PSECURITY_DESCRIPTOR d)
NT_ONLY(LookupAccountNameA, LPCSTR s, LPCSTR n, PSID sid, LPDWORD sn, LPSTR d, LPDWORD dn, PSID_NAME_USE u)
NT_ONLY(LookupAccountSidW, LPCWSTR s, PSID sid, LPWSTR n, LPDWORD nn, LPWSTR d, LPDWORD dn, PSID_NAME_USE u)

EXPORT PVOID WINAPI FreeSid(PSID s) { return NULL; }
ABSENT(DWORD, GetLengthSid, PSID s)
ABSENT(DWORD, GetSidLengthRequired, UCHAR n)
ABSENT(PUCHAR, GetSidSubAuthorityCount, PSID s)
EXPORT DWORD WINAPI GetSecurityDescriptorLength(PSECURITY_DESCRIPTOR d) { return 0; }
ABSENT(SERVICE_STATUS_HANDLE, RegisterServiceCtrlHandlerA, LPCSTR n, LPHANDLER_FUNCTION f)
NOT_ON_9X(RegGetKeySecurity, HKEY k, SECURITY_INFORMATION i, PSECURITY_DESCRIPTOR d, LPDWORD n)
NOT_ON_9X(RegSetKeySecurity, HKEY k, SECURITY_INFORMATION i, PSECURITY_DESCRIPTOR d)

/* event log: there is none; reports succeed and go nowhere */
EXPORT HANDLE WINAPI RegisterEventSourceA(LPCSTR server, LPCSTR source) { return (HANDLE)1; }
EXPORT BOOL WINAPI DeregisterEventSource(HANDLE h) { return TRUE; }
EXPORT BOOL WINAPI ReportEventA(HANDLE h, WORD type, WORD cat, DWORD id, PSID sid, WORD n, DWORD size,
                                 LPCSTR *strings, LPVOID data)
{
    return TRUE;
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID res)
{
    if (why == DLL_PROCESS_ATTACH)
        InitializeCriticalSection(&writer);
    if (why == DLL_PROCESS_DETACH && vendor_have()) {
        save();
        K(W98RW_REG_CLOSE_ALL, 0);
    }
    return TRUE;
}

/* the service control manager: Windows 98 has none, these calls fail
 * with ERROR_CALL_NOT_IMPLEMENTED as they do there */
ABSENT(SC_HANDLE, OpenSCManagerA, LPCSTR m, LPCSTR db, DWORD acc)
ABSENT(SC_HANDLE, OpenServiceA, SC_HANDLE m, LPCSTR name, DWORD acc)
ABSENT(SC_HANDLE, CreateServiceA, SC_HANDLE m, LPCSTR name, LPCSTR disp, DWORD acc, DWORD type, DWORD start,
                                    DWORD err, LPCSTR path, LPCSTR grp, LPDWORD tag, LPCSTR deps, LPCSTR user,
                                    LPCSTR pw)
ABSENT(BOOL, StartServiceA, SC_HANDLE s, DWORD n, LPCSTR *args)
ABSENT(BOOL, ControlService, SC_HANDLE s, DWORD c, LPSERVICE_STATUS st)
ABSENT(BOOL, DeleteService, SC_HANDLE s)
ABSENT(BOOL, CloseServiceHandle, SC_HANDLE s)
ABSENT(BOOL, QueryServiceStatus, SC_HANDLE h, LPSERVICE_STATUS s)
ABSENT(BOOL, QueryServiceConfigA, SC_HANDLE h, LPQUERY_SERVICE_CONFIGA c, DWORD n, LPDWORD r)
ABSENT(BOOL, ChangeServiceConfigA, SC_HANDLE h, DWORD t, DWORD st, DWORD e, LPCSTR p, LPCSTR g, LPDWORD tag,
        LPCSTR dep, LPCSTR u, LPCSTR pw, LPCSTR d)
ABSENT(BOOL, EnumDependentServicesA, SC_HANDLE h, DWORD st, LPENUM_SERVICE_STATUSA s, DWORD n, LPDWORD r, LPDWORD c)
ABSENT(BOOL, GetServiceDisplayNameA, SC_HANDLE h, LPCSTR k, LPSTR d, LPDWORD n)
ABSENT(BOOL, SetServiceStatus, SERVICE_STATUS_HANDLE h, LPSERVICE_STATUS s)
ABSENT(BOOL, StartServiceCtrlDispatcherA, const SERVICE_TABLE_ENTRYA *t)
