/* What QUARTZ asks our MCIAVI32 beside the documented items: the time of
 * the play in ms, which goes on between the frames (MCI's position is that
 * of the frame shown). Stopped, it is the position. Another MCI driver
 * refuses the item.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef MCICLOCK_H
#define MCICLOCK_H
#define MCI_W98_STATUS_CLOCK 0x57390001u
#endif
