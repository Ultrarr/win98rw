/* SPDX-License-Identifier: GPL-2.0-or-later
 * The standard display adapter of a PCI display controller that no
 * installed driver names (docs/cleanroom/configmg.md, "A display adapter
 * without a driver"). Windows 98 SE gives such a card the generic entry
 * "Standard PCI Graphics Adapter (VGA)", matched by its class code
 * PCI\CC_0300, at its first boot. The kernel does the same, so that the
 * card has a hardware key and a Display driver key; DRVINST and the
 * Control Panel treat that entry as no driver, so that a matching driver
 * of a pack can still replace it. Shared by the kernel (CONFIGMG), the
 * driver installer and the control panel. */
#ifndef COMMON_STDVGA_H
#define COMMON_STDVGA_H
#include <stdint.h>
#include "reg.h"

#define STDVGA_DESC "Standard PCI Graphics Adapter (VGA)"
#define STDVGA_MATCH "PCI\\CC_0300"

/* HardwareID, CompatibleIDs and HWRevision of a PCI function, as Windows
 * 98's PCI enumerator writes them, into its hardware key ek when they are
 * missing. id: vendor | device << 16 (register 0), sub: register 2Ch,
 * rev: revision, cc: base class << 16 | subclass << 8 | interface. */
void stdvga_ids(struct rkey *ek, uint32_t id, uint32_t sub, uint32_t rev, uint32_t cc);

/* 1 if the driver key Display\NNNN named by driver is the standard
 * adapter written by stdvga_install. */
int stdvga_is(const char *driver);

/* Writes the standard adapter for the hardware key ek: a new driver key
 * Display\NNNN and Class, ClassGUID, DeviceDesc, Mfg and Driver in ek.
 * Returns the driver key's name (Display\NNNN) or 0. */
const char *stdvga_install(struct rkey *ek);

/* The driver key of a hardware key that took another driver over the
 * standard adapter: removes the old one, if old names a standard
 * adapter key that no other hardware key uses. */
void stdvga_drop(const char *old);
#endif
