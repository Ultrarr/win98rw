/* D3DIM.DLL: what cmd.c and pipe.c share.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef W98RW_D3DIM_PIPE_H
#define W98RW_D3DIM_PIPE_H
#include "d3di.h"

#define CMD_MAX 65536
#define BATCH_MAX 65536         /* bytes of vertices that wait, as with Windows 98 SE */
#define BATCH_DRAW 128          /* a program's transformed vertices: more are not copied but drawn at once.
                                 * SE's limit lies between 120 and 150 */

extern struct device *batching;     /* the device whose commands wait for more, or NULL */

/* a command with room for len bytes behind it; NULL: it cannot fit */
D3DHAL_DP2COMMAND *begin_cmd(struct device *d, BYTE op, WORD count, DWORD len);
#endif
