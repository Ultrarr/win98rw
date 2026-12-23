/* SPDX-License-Identifier: GPL-2.0-or-later
 * Finding drivers for the devices of this computer in a driver pack: a
 * directory tree of Windows 95/98 driver folders, each with its INF files
 * (docs/DRIVERPACK.md).
 *
 *   index   every model line of every INF of the pack, one line per id,
 *           in <pack>\DRVINDEX.TXT (made by the build, or again on the
 *           computer when it is missing or when asked)
 *   devices the computer's devices with the ids Windows 98's enumerators
 *           give them (PCI functions, PnP BIOS nodes), hardware ids first,
 *           then compatible ids
 *   match   each device takes the INF model whose ids match one of its
 *           own, ranked as Windows 98 ranks them: a device hardware id
 *           matching a model's hardware id first, compatible ids after,
 *           earlier ids in each list before later ones; among equal ranks
 *           the newer DriverVer date, then the higher version, then the
 *           earlier INF in the index. */
#ifndef DRVINST_MATCH_H
#define DRVINST_MATCH_H

#define HW_MAXIDS 12
#define HW_MAXCAND 6

struct hw_match {
    unsigned rank;              /* lower is better (see match.c) */
    unsigned long date;         /* DriverVer as yyyymmdd, 0 none */
    unsigned short ver[4];      /* DriverVer's version */
    unsigned order;             /* line of the index */
    char id[80];                /* the id both have */
    char inf[160];              /* path of the INF below the pack */
    char section[64];           /* the model's install section */
    char desc[96];              /* the model's description */
    char cls[32];               /* the INF's Class */
};

struct hw_dev {
    char instance[200];         /* its key below HKLM\Enum */
    char what[64];              /* what the computer says it is */
    char ids[HW_MAXIDS][80];
    int nids, nhw;              /* ids[0..nhw-1] hardware ids, the rest compatible */
    char driver[64];            /* Driver= of its Enum key, "" none */
    int ncand;
    struct hw_match cand[HW_MAXCAND];   /* best first */
};

/* Writes <pack>\DRVINDEX.TXT; returns the number of INF files read, -1 if
 * the index cannot be written. Messages go to stdout unless quiet. */
int drvpack_index(const char *pack, int quiet);

/* The devices of this computer (none on the host); returns how many. */
int hw_scan(struct hw_dev *d, int max);
/* Only those that a card's driver made nodes for. */
int hw_scan_children(struct hw_dev *d, int max);
/* A driver was installed for this key below HKLM\Enum: if another driver
 * made its node, the kernel starts it now. */
void hw_start_node(const char *key);
/* A device from a description, for tests and for the host:
 *   PCI:vvvv:dddd[:ssssssss[:rr[:cccccc]]]   a PCI function
 *   *PNP0B00 or ESS1879                       a PnP BIOS / ISA id
 * Returns 0, -1 if the text is not one of those. */
int hw_from_text(struct hw_dev *d, const char *text);
/* A PCI function's ids and Enum key (cls: class, subclass, interface).
 * path: the instance of a function behind a PCI-to-PCI bridge (such as
 * 000800), NULL or "" on bus 0 (BUS_bb&DEV_dd&FUNC_ff). */
void hw_pci_ids(struct hw_dev *d, unsigned ven, unsigned dev, unsigned long sub, unsigned rev,
                unsigned long cls, int bus, int slot, int fn, const char *path);
/* A PnP BIOS node: compressed EISA ids (the first the node's own). */
void hw_pnp_ids(struct hw_dev *d, const unsigned long *eisa, int n, int handle, unsigned long type);
/* A node of the kernel's tree that none of the buses above has (an ISA Plug
 * and Play device, a function a driver made a node for): its key below
 * HKLM\Enum and that key's HardwareID, CompatibleIDs and DeviceDesc, NULL
 * or "" when missing. Without HardwareID the key itself is the id. */
void hw_node_ids(struct hw_dev *d, const char *key, const char *hw, const char *compat, const char *desc);
/* Driver= of each device's Enum key, from the registry reg.c holds. */
void hw_read_drivers(struct hw_dev *d, int n);

/* Fills the candidates of each device from the pack's index (made first
 * when missing); returns the number of index lines, -1 without an index. */
int drvpack_match(const char *pack, struct hw_dev *d, int n);

/* Installs candidate k of a device for its own Enum key; 0 or a message
 * (drv_install's). ctx as for drv_install: windir, quiet, sep. */
struct drv_ctx;
const char *drvpack_install(struct drv_ctx *c, const char *pack, struct hw_dev *d, int k,
                            char *key, int keycap);

#endif
