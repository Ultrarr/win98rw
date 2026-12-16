/* SPDX-License-Identifier: GPL-2.0-or-later
 * W98RW vendor API function numbers in EAX. */
#ifndef W98RW_VENDOR_PLATFORM_H
#define W98RW_VENDOR_PLATFORM_H

/* Power management (kernel/apm.c). */
#define W98RW_APM_VERSION              0x460
#define W98RW_APM_STATUS               0x461
#define W98RW_APM_EVENT                0x462
#define W98RW_APM_SET_STATE            0x463

/* AGP aperture (kernel/gart.c). */
#define W98RW_GART_RESERVE             0x464
#define W98RW_GART_COMMIT              0x465
#define W98RW_GART_UNCOMMIT            0x466
#define W98RW_GART_FREE                0x467
/* Exclusive end of this dispatch range. */
#define W98RW_GART_LIMIT               0x468

#endif
