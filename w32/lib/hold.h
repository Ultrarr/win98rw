/* A critical section held from here to the end of the block, whichever
 * way it is left.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef HOLD_H
#define HOLD_H
static inline CRITICAL_SECTION *hold_enter(CRITICAL_SECTION *cs) { EnterCriticalSection(cs); return cs; }
static inline void hold_leave(CRITICAL_SECTION **cs) { LeaveCriticalSection(*cs); }
#define HOLD(cs) __attribute__((cleanup(hold_leave), unused)) CRITICAL_SECTION *held_ = hold_enter(cs)
#endif
