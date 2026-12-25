/* SPDX-License-Identifier: GPL-2.0-or-later
 * The monitor on the display adapter: its registry keys as Windows 98 SE's
 * detection writes them, and the refresh rates and sync ranges the VDD
 * works out from them for DISPLAYINFO (docs/cleanroom/configmg.md, "The
 * monitor's devnode"; docs/cleanroom/vdd.md, "Monitor data"). Shared by
 * the kernel (CONFIGMG, VDD) and the driver installer. */
#ifndef COMMON_MONITOR_H
#define COMMON_MONITOR_H
#include <stdint.h>
#include "reg.h"

#define EDID_SIZE 128

/* 1 if e starts as an EDID block does (the checksum is not looked at) */
int monitor_edid_ok(const uint8_t *e);

/* The hardware key (below HKLM\Enum) of the monitor on the adapter with
 * the device id adapter, into id. edid: the block the monitor sent, or 0
 * when there was no answer: then the monitor this adapter had last, else
 * the "Default Monitor". Missing keys are written with the generic driver;
 * what is there stays. Returns 0 when there is no room or memory. */
int monitor_node(char *id, uint32_t cap, const char *adapter, const uint8_t *edid);

/* 1 if the driver key Monitor\NNNN is a generic one written here, which a
 * driver from an INF may replace */
int monitor_is_generic(const char *driver);

/* info flags of DISPLAYINFO */
#define MON_NOT_ACTIVE 0x040        /* no monitor devnode */
#define MON_NOT_VALID 0x080         /* no sync ranges */
#define MON_DISABLED 0x100          /* the adapter's RefreshRate says not to use them */
#define MON_MAX_ONLY 0x200          /* only refresh_max is known */

struct monitor_info {
    uint16_t flags;
    uint16_t refresh_max, refresh_min, low_horz, high_horz, low_vert, high_vert;
    uint8_t hsync_pol, vsync_pol;   /* '+' or '-' */
};

/* The monitor's data at w x h. ek: its hardware key, dk: its driver key
 * (either may be 0); refresh: the adapter's DEFAULT\RefreshRate or 0. */
void monitor_info(struct monitor_info *o, struct rkey *ek, struct rkey *dk, const char *refresh, uint32_t w, uint32_t h);
#endif
