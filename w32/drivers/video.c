/* Build one DLL per chip with the same code as the host chip tests.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "video.h"

static const struct video_host *host;
#define kdrv_map host->kdrv_map
#define vbe_vram_bytes host->vbe_vram_bytes
#define vbe_set_vram_bytes host->vbe_set_vram_bytes
#define strncpy_ host->strncpy_
#define stricmp_ host->stricmp_
#define memset host->memset
#include DRIVER_SOURCE

EXPORT const void *W98RW_Video1(const void *services, void *request)
{
    struct video_probe *p = request;
    host = services;
    if (p->pci)
        return PCI_PROBE(p->pci, p->acc, p->ops) ? host : NULL;
#ifdef VLB_PROBE
    if (!p->acc)
        return VLB_IDENTIFY(&p->phys) ? host : NULL;
    return VLB_PROBE(p->phys, p->acc, p->ops) ? host : NULL;
#else
    return NULL;
#endif
}
