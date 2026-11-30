/* SPDX-License-Identifier: GPL-2.0-or-later
 * Windows 95/98 registry files (CREG): SYSTEM.DAT holds
 * HKEY_LOCAL_MACHINE, USER.DAT HKEY_USERS. */
#ifndef COMMON_CREG_H
#define COMMON_CREG_H
#include "reg.h"

#define CREG_BAD 1                  /* not a registry file, or damaged */
#define CREG_MEMORY 2

/* Adds the keys and values of a CREG image under top (merging with what
 * is there). 0 or CREG_BAD/CREG_MEMORY; on an error part of it may have
 * been added. */
int creg_load(struct rkey *top, const uint8_t *img, uint32_t len);
/* Writes top and its subtree as a CREG image into buf when cap is
 * enough; returns the size needed (0 if the tree cannot be saved). */
uint32_t creg_save(const struct rkey *top, uint8_t *buf, uint32_t cap);
#endif
