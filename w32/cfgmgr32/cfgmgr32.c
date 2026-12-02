/* CFGMGR32.DLL for win98rw: the Configuration Manager's user-mode calls.
 *
 * Programs use it to read the resources of devices. This first version
 * finds no device nodes: CM_Locate_DevNode answers CR_NO_SUCH_DEVNODE and
 * the calls that walk a node's resources CR_NO_MORE_LOG_CONF /
 * CR_NO_MORE_RES_DES, which programs take as "nothing to report". The
 * kernel's own CONFIGMG tree can be put behind these later.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define _CFGMGR32_
#include "../lib/mini.h"
#include <cfgmgr32.h>

EXPORT CONFIGRET WINAPI CM_Locate_DevNodeA(PDEVINST dn, DEVINSTID_A id, ULONG flags)
{
    if (dn)
        *dn = 0;
    return dn ? CR_NO_SUCH_DEVNODE : CR_INVALID_POINTER;
}

EXPORT CONFIGRET WINAPI CM_Get_First_Log_Conf(PLOG_CONF lc, DEVINST dn, ULONG flags)
{
    if (lc)
        *lc = 0;
    return CR_NO_MORE_LOG_CONF;
}

EXPORT CONFIGRET WINAPI CM_Get_Next_Res_Des(PRES_DES rd, RES_DES cur, RESOURCEID for_id, PRESOURCEID id, ULONG flags)
{
    if (rd)
        *rd = 0;
    return CR_NO_MORE_RES_DES;
}

EXPORT CONFIGRET WINAPI CM_Get_Res_Des_Data_Size(PULONG size, RES_DES rd, ULONG flags)
{
    if (size)
        *size = 0;
    return CR_INVALID_RES_DES;
}

EXPORT CONFIGRET WINAPI CM_Get_Res_Des_Data(RES_DES rd, PVOID buf, ULONG len, ULONG flags) { return CR_INVALID_RES_DES; }
EXPORT CONFIGRET WINAPI CM_Free_Log_Conf_Handle(LOG_CONF lc) { return CR_SUCCESS; }
EXPORT CONFIGRET WINAPI CM_Free_Res_Des_Handle(RES_DES rd) { return CR_SUCCESS; }
EXPORT CONFIGRET WINAPI CM_Get_Child(PDEVINST c, DEVINST dn, ULONG flags) { if (c) *c = 0; return CR_NO_SUCH_DEVNODE; }
EXPORT CONFIGRET WINAPI CM_Get_Sibling(PDEVINST s, DEVINST dn, ULONG flags) { if (s) *s = 0; return CR_NO_SUCH_DEVNODE; }
EXPORT CONFIGRET WINAPI CM_Get_Parent(PDEVINST p, DEVINST dn, ULONG flags) { if (p) *p = 0; return CR_NO_SUCH_DEVNODE; }
EXPORT CONFIGRET WINAPI CM_Get_DevNode_Status(PULONG st, PULONG prob, DEVINST dn, ULONG flags) { return CR_NO_SUCH_DEVNODE; }
EXPORT CONFIGRET WINAPI CM_Get_Device_IDA(DEVINST dn, PSTR buf, ULONG len, ULONG flags) { return CR_NO_SUCH_DEVNODE; }

EXPORT BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }
