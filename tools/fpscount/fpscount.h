/* What the generated wrappers (tools/dxlog/gen.py --count) tell the frame
 * counter, after a call that succeeded.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef FPSCOUNT_H
#define FPSCOUNT_H
void count_level(DWORD flags);          /* 0: the desktop's mode is back */
void count_flip(struct wrap *t);
void count_blt(struct wrap *t, const RECT *r, int copy);
void count_bltfast(struct wrap *t, DWORD x, DWORD y, void *src, const RECT *sr);
void count_lock(struct wrap *t, const RECT *r, DWORD flags);
void count_unlock(struct wrap *t);
void count_dc(struct wrap *t);
#endif
