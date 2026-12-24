/* SPDX-License-Identifier: GPL-2.0-or-later
 * What the parts of CONFIGMG share: configmg.c (the tree, its boot nodes
 * and the services on them), cmnode.c (nodes drivers make: resources,
 * start, stop, removal, power) and cmrange.c (range lists). */
#pragma once
#include "kernel.h"
#include "vmmint.h"
#include "../common/reg.h"

#define CR_SUCCESS 0x00
#define CR_DEFAULT 0x01
#define CR_INVALID_POINTER 0x03
#define CR_INVALID_DEVNODE 0x05
#define CR_INVALID_LOG_CONF 0x07
#define CR_NO_SUCH_DEVNODE 0x0D
#define CR_NO_MORE_LOG_CONF 0x0E
#define CR_NO_MORE_RES_DES 0x0F
#define CR_FAILURE 0x13
#define CR_BUFFER_SMALL 0x1A
#define CR_DEVICE_NOT_THERE 0x24
#define CR_NO_SUCH_VALUE 0x25

#define ResType_Mem 1
#define ResType_IO 2
#define ResType_DMA 3
#define ResType_IRQ 4
#define IRQD_SHARE 1            /* the flags of an IRQ_DES */
#define IRQD_LEVEL 2            /* level triggered, 0: edge */

#define BASIC_LOG_CONF 0
#define FILTERED_LOG_CONF 1
#define ALLOC_LOG_CONF 2
#define BOOT_LOG_CONF 3
#define CR_OUT_OF_MEMORY 0x02
#define CR_INVALID_FLAG 0x04
#define CR_INVALID_RES_DES 0x06
#define CR_ALREADY_SUCH_DEVNODE 0x10
#define CR_INVALID_RANGE_LIST 0x11
#define CR_INVALID_RANGE 0x12
#define CR_REMOVE_VETOED 0x17
#define CR_NO_ARBITRATOR 0x1B
#define CR_REGISTRY_ERROR 0x1D
#define CR_INVALID_DATA 0x1F
#define CR_NOT_DISABLEABLE 0x28

#define RD_MAGIC 0x73655244u        /* 'DRes' */
#define LC_MAGIC 0x666E434Cu        /* 'LCnf' */

struct resdes {                     /* the handle is the address of data[] */
    u32 magic;
    struct resdes *next;
    u32 type, len;
    u8 data[];
};

/* The data of an I/O and of a memory descriptor: what is allocated, then
 * the one possible range the kernel's own descriptors have. */
struct PACKED io_res {
    u16 count, type, base, end, flags;
    u8 alias, decode;
    u16 align, nports, min, max, rflags;
    u8 ralias, rdecode;
};

struct PACKED mem_des {
    u16 count, type;
    u32 base, end;
    u16 flags, res;
};

struct PACKED mem_res {
    struct mem_des d;
    u32 align, nbytes, min, max;
    u16 rflags, rres;
};

struct logconf {
    u32 magic;
    struct logconf *next;
    struct devnode *dn;
    u32 flags, prio;
    struct resdes *rd;
};

struct devnode {
    struct devnode *parent, *child, *sibling;
    char id[200];                   /* MAX_DEVICE_ID_LEN */
    struct logconf *lc;
    u32 handler, refdata, drflags, enumh, private_dw;
    struct ddb *driver;
    u32 problem;                    /* CM_PROB_*, 0 none */
    u8 pci, bus, dev, fn;
    /* what a driver that made the node, or asks about it, sees (cmnode.c) */
    u8 made;                        /* by Create_DevNode: started and removed there */
    u8 pend;                        /* CM_PEND_*: work for cm_process */
    u8 running;                     /* had CONFIG_START and no CONFIG_STOP */
    u8 pwr, pwrcaps, pwrset;        /* CM_POWERSTATE_* bits; pwrset: capabilities were set */
    u32 st;                         /* DN_* bits, of a made or an ISA Plug and Play node */
    u8 csn, ldn;                    /* ISA Plug and Play: card number (0: another kind of node), logical device */
    u8 active;                      /* that is on: it has its resources even without a driver */
    u32 bustype, buslen;
    void *businfo;
};

#define CM_PROB_FAILED_START 10
#define CM_PROB_DISABLED 22
#define CM_PROB_DEVICE_NOT_THERE 24
#define DN_HAS_PROBLEM 0x400
#define CM_PROB_NOT_CONFIGURED 1
#define CM_PROB_DEVLOADER_FAILED 2
#define CM_PROB_FAILED_FILTER 7
#define CM_PROB_DEVLOADER_NOT_FOUND 8
#define CM_PROB_NORMAL_CONFLICT 12

#define DN_DRIVER_LOADED 0x2
#define DN_ENUM_LOADED 0x4
#define DN_STARTED 0x8
#define DN_NEED_TO_ENUM 0x20
#define DN_NOT_FIRST_TIME 0x40
#define DN_HAS_MARK 0x200
#define DN_FILTERED 0x800
#define DN_DISABLEABLE 0x2000
#define DN_REMOVABLE 0x4000
#define DN_APM_ENUMERATOR 0x8000000
#define DN_APM_DRIVER 0x10000000

#define CONFIG_FILTER 0
#define CONFIG_START 1
#define CONFIG_STOP 2
#define CONFIG_TEST 3
#define CONFIG_REMOVE 4
#define CONFIG_ENUMERATE 5
#define CONFIG_APM 8
#define CONFIG_TEST_FAILED 9
#define CONFIG_TEST_SUCCEEDED 10
#define CONFIG_PREREMOVE 12
#define CONFIG_PREREMOVE2 14
#define CONFIG_BEGIN_PNP_MODE 0x13

#define PNP_NEW_DEVNODE 0x22            /* the control message */

#define CM_PEND_NEW 1               /* find its driver, give it resources, start it */
#define CM_PEND_START 2             /* start it again */
#define CM_PEND_ENUM 4              /* its enumerator looks for children */

/* configmg.c */
extern struct devnode cm_nodes[];
extern u32 cm_nnodes;
struct devnode *cm_dn(u32 handle);              /* NULL: not a node */
struct logconf *cm_alloc_conf(struct devnode *d);
struct logconf *cm_lc_add(struct devnode *d, u32 flags, u32 prio);
struct resdes *cm_rd_add(struct logconf *l, u32 type, const void *data, u32 len);
struct resdes *cm_rd_of(u32 h, struct logconf **owner);
void cm_lc_free(struct logconf *l);
void cm_lc_copy(struct logconf *to, const struct logconf *from);     /* the descriptors, behind those it has */
struct devnode *cm_node_new(const char *id);    /* below the root; NULL: no room */
void cm_node_free(struct devnode *d);           /* out of the tree; it has no children */
void cm_dyn_key(struct devnode *d);
int cm_disabled(const char *id);
int cm_pci_bus(u32 i);                          /* the i-th PCI bus that was scanned, -1 past the last */
/* offers d to the VxD its software key names, loading it if need be: 0, or CM_PROB_* */
u32 cm_offer_driver(struct devnode *d);
int cm_has_mf_children(struct devnode *d);      /* Enumerator=*CONFIGMG */
void cm_mf_children(struct devnode *d);         /* makes the nodes of its Childnnnn keys */

/* isapnp.c */
void isapnp_program(struct devnode *d, int on); /* its resources into the card and on, or off */

/* cmnode.c */
int cm_io_in_use(u32 port);
void cm_later(struct devnode *d, u8 what);      /* CM_PEND_*, done by cm_process */
void cm_process(void);                          /* now: at the end of the boot, or from an event */
void cm_start_again(struct devnode *d);         /* CONFIG_START for one that ran before */
void cm_booted(void);                           /* from now on cm_later has an event do it */

/* cmrange.c */
struct range { struct range *next; u32 a, b; };
struct rlist { struct rlist *next; struct range *first; };
struct rlist *cm_rl_new(void);
void cm_rl_free(struct rlist *l);
int cm_rl_add(struct rlist *l, u32 a, u32 b);   /* 0: no memory */
/* the first n free values from..to, on the alignment mask; 0: none */
int cm_rl_find(const struct rlist *l, u32 from, u32 to, u32 n, u32 mask, u32 *out);
/* the services (their numbers are in configmg.c) */
u32 cm_create_range_list(u32 *out, u32 fl);
u32 cm_free_range_list(u32 h, u32 fl);
u32 cm_add_range(u32 a, u32 b, u32 h, u32 fl);
u32 cm_delete_range(u32 a, u32 b, u32 h, u32 fl);
u32 cm_test_range(u32 a, u32 b, u32 h, u32 fl);
u32 cm_dup_range_list(u32 from, u32 to, u32 fl);
u32 cm_invert_range_list(u32 from, u32 to, u32 max, u32 fl);
u32 cm_intersect_range_list(u32 a, u32 b, u32 to, u32 fl);
u32 cm_merge_range_list(u32 a, u32 b, u32 to, u32 fl);
u32 cm_subtract_range_list(u32 a, u32 b, u32 to, u32 fl);
u32 cm_first_range(u32 h, u32 *a, u32 *b, u32 *el, u32 fl);
u32 cm_next_range(u32 *el, u32 *a, u32 *b, u32 fl);
u32 cm_dump_range_list(u32 h, u32 fl);
u32 cm_find_range(u32 *out, u32 from, u32 len, u32 mask, u32 end, u32 h, u32 fl);
u32 cm_query_remove(u32 dn, u32 fl);
u32 cm_remove(u32 dn, u32 fl);
u32 cm_disable(u32 dn, u32 fl);
u32 cm_enable(u32 dn, u32 fl);
u32 cm_reenumerate(u32 dn, u32 fl);
u32 cm_setup(u32 dn, u32 fl);
u32 cm_reset_marks(u32 dn, u32 fl);
u32 cm_remove_unmarked(u32 dn, u32 fl);
u32 cm_modify_rd(u32 *out, u32 rd, u32 type, const void *data, u32 len, u32 fl);
u32 cm_free_size(u32 *size, u32 dn, u32 type, u32 fl);
u32 cm_free_data(void *data, u32 len, u32 dn, u32 type, u32 fl);
u32 cm_register_devloader(struct ddb *dd, u32 fl);
u32 cm_read_log_confs(u32 dn, u32 fl);
#define BusType_PCI 4
#define BusType_ISAPNP 0x10
u32 cm_set_bus_info(u32 dn, u32 type, u32 len, const void *info, u32 fl);
u32 cm_get_bus_info(u32 dn, u32 *type, u32 *size, void *info, u32 fl);
u32 cm_add_id(u32 dn, const char *id, u32 fl);
u32 cm_get_prof(const char *id, u32 cfg, u32 *value, u32 fl);
u32 cm_set_prof(const char *id, u32 cfg, u32 value, u32 fl);
u32 cm_set_power(u32 dn, u32 state, u32 fl);
u32 cm_get_power(u32 dn, u32 *state, u32 fl);
u32 cm_set_pwrcaps(u32 dn, u32 caps, u32 fl);
u32 cm_get_pwrcaps(u32 dn, u32 *caps, u32 fl);
