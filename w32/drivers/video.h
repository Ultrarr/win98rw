/* GDI32 and one shared 2D driver. SPDX-License-Identifier: GPL-2.0-or-later */
#include "../gdi32/gdi.h"

struct video_host {
    __typeof__(&kdrv_map) kdrv_map;
    __typeof__(&vbe_vram_bytes) vbe_vram_bytes;
    __typeof__(&vbe_set_vram_bytes) vbe_set_vram_bytes;
    __typeof__(&strncpy_) strncpy_;
    __typeof__(&stricmp_) stricmp_;
    __typeof__(&memset) memset;
};

struct video_probe {
    const struct pci_dev *pci;      /* NULL on VLB */
    struct w98rw_accel *acc;        /* NULL for identification alone */
    struct accel_ops *ops;
    u32 phys;
};
