/* SPDX-License-Identifier: GPL-2.0-or-later
 * The installed display driver between the kernel (kernel/dispdrv.c),
 * GDI32 (w32/gdi32/drv.c) and DRVINST. */
#ifndef COMMON_DISPDRV_H
#define COMMON_DISPDRV_H

/* below HKEY_DYN_DATA, only when this start uses the driver of the key */
#define DISPDRV_KEY "win98rw\\Display"
#define DISPDRV_DRIVER "Driver"     /* DEFAULT\drv of the driver key */
#define DISPDRV_MARK "Mark"         /* what goes into DISPDRV_STS */
#define DISPDRV_DIR "Dir"           /* the kernel's Windows directory, with its backslash */

/* in DISPDRV_DIR: a start of the driver that has not ended */
#define DISPDRV_STS "DISPDRV.STS"
#endif
