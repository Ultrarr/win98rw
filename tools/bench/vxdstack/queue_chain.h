/* SPDX-License-Identifier: GPL-2.0-or-later
 * Only thread indices survive relocation of the DPMI thread table.
 * Each live semaphore owns its own pair of endpoints. */
#ifndef VQ_CHAIN_H
#define VQ_CHAIN_H
struct vq_chain { u32 head, tail; };
struct waiter;
void vq_park(struct vq_chain *, struct regs *, u32, struct waiter *);
struct waiter *vq_unlink(struct vq_chain *, u32);
struct waiter *vq_drop(struct vq_chain *);
struct waiter *vq_pick(struct vq_chain *, u32, u32 *);
int vq_empty(const struct vq_chain *);
int vq_preempts(struct vq_chain *, u32);
u32 vq_outranked(struct vq_chain *, u32, u32);
#endif
