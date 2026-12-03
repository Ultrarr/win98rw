/* SPDX-License-Identifier: GPL-2.0-or-later
 * Security and resources for WDM drivers (docs/WDM.md). Windows 98 has no
 * security: every check passes and objects get no security descriptor, as
 * on Windows 98's NTKERN. Images keep no resource section we look into, so
 * LdrFindResource_U finds nothing (KsLoadResource then fails cleanly).
 * Written from the Windows DDK documentation of these functions. */
#include "ntk.h"

VOID NTAPI SeCaptureSubjectContext(PSECURITY_SUBJECT_CONTEXT c) { memset(c, 0, sizeof *c); }
VOID NTAPI SeReleaseSubjectContext(PSECURITY_SUBJECT_CONTEXT c) { (void)c; }
BOOLEAN NTAPI SeSinglePrivilegeCheck(LUID p, KPROCESSOR_MODE m) { (void)p; (void)m; return TRUE; }

NTSTATUS NTAPI SeAssignSecurity(PSECURITY_DESCRIPTOR parent, PSECURITY_DESCRIPTOR explicit_, PSECURITY_DESCRIPTOR *out,
                                BOOLEAN dir, PSECURITY_SUBJECT_CONTEXT c, PGENERIC_MAPPING map, POOL_TYPE pool)
{
    (void)parent; (void)explicit_; (void)dir; (void)c; (void)map; (void)pool;
    *out = NULL;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI SeQuerySecurityDescriptorInfo(PSECURITY_INFORMATION info, PSECURITY_DESCRIPTOR sd, PULONG len,
                                             PSECURITY_DESCRIPTOR *object)
{
    (void)info; (void)sd; (void)object;
    *len = 0;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI SeSetSecurityDescriptorInfo(PVOID object, PSECURITY_INFORMATION info, PSECURITY_DESCRIPTOR sd,
                                           PSECURITY_DESCRIPTOR *object_sd, POOL_TYPE pool, PGENERIC_MAPPING map)
{
    (void)object; (void)info; (void)sd; (void)object_sd; (void)pool; (void)map;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI LdrFindResource_U(PVOID base, PULONG_PTR path, ULONG level, PVOID *entry)
{
    (void)base; (void)path; (void)level; (void)entry;
    return STATUS_RESOURCE_DATA_NOT_FOUND;
}

NTSTATUS NTAPI LdrAccessResource(PVOID base, PVOID entry, PVOID *data, PULONG size)
{
    (void)base; (void)entry; (void)data; (void)size;
    return STATUS_RESOURCE_DATA_NOT_FOUND;
}
