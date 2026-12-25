/* SPDX-License-Identifier: GPL-2.0-or-later
 * The I/O supervisor's packets and control blocks, as Windows 98's block
 * device drivers see them (docs/cleanroom/ios.md). The layouts are those
 * of the Windows 95/98 DDK reference (IOS chapter): byte-packed, with the
 * padding the DDK structures carry themselves. */
#ifndef IOS_H
#define IOS_H
#include "types.h"

#define PK __attribute__((packed))

/* driver registration packet (DDB_Reference_Data of a layer driver) */
struct PK drp {
    char eyecatch[8] __attribute__((nonstring)); /* "XXXXXXXX", no NUL */
    u32 lgn;                        /* load group mask: bit n = layer n */
    u32 aer;                        /* asynchronous event routine */
    u32 ilb;
    char name[16] __attribute__((nonstring));
    u8 revision;
    u32 feature;
    u16 if_req;
    u8 bus_type;
    u16 reg_result;
    u32 ref_data;
    u8 res1[2];
    u32 res2;
};
_Static_assert(sizeof(struct drp) == 0x38, "DRP");

#define DRP_TSD_BIT 7
#define DRP_VSD_9_BIT 17
#define DRP_MISC_PD_BIT 19
#define DRP_ESDI_PD_BIT 22
#define DRP_IOS_REG_BIT 31
#define DRP_PORT_MASK 0x7EF80000u   /* port registration: bits 19..22, 23, 25..30 (21 = NT port: noncompliant) */
#define DRP_NONCOMPLIANT_MASK 0x00200005u   /* IFS, FSD, NT port driver */
#define DRP_REMAIN_RESIDENT 1
#define DRP_MINIMIZE 2
#define DRP_ABORT 3
#define DRP_INVALID_LAYER 4
#define DRP_FC_IO_FOR_INQ_AEP 0x40
#define DRP_FC_HALF_SEC 0x2000
#define DRP_FC_2_SECS 0x4000
#define DRP_FC_4_SECS 0x8000
#define DRP_FC_DYNALOAD 0x10000
#define DRP_FC_NEED_PRELOAD 0x20000
#define DRP_FC_NEED_PRE_POST_LOAD 0x40000

/* linkage block: filled by IOS_Register */
struct PK ilb {
    u32 service_rtn, dprintf_rtn, wait_10th_sec, internal_request;
    u32 io_criteria_rtn, int_io_criteria_rtn, dvt, ios_mem_virt;
    u32 enqueue_iop, dequeue_iop, res1, res2;
    u16 flags;
    u8 driver_numb, res3;
};
_Static_assert(sizeof(struct ilb) == 0x34, "ILB");

/* IOS data area: ILB_ios_mem_virt points at it */
struct PK ida {
    u32 first_ice, current_ice, ios_mem_phys, current_ice_len;
    u32 ios_timer, ios_counter, start_eci, start_cct;
    u8 esdi_p_in_use, esdi_s_in_use, num_floppies, pad0;
    u16 platform, pad1;
    u32 flags, platform_config_data;
    u32 first_dcb, logical_dev_map, physical_dev_map, rmm_phys_dcb;
    u32 first_vrp, drive_letter_map, cdrom_letter_map, rmd_ptr;
    u32 aspi_cam_rmds, big_mem_buf_virt, big_mem_buf_phys, big_mem_buf_size;
    u32 ios_mem_pool_size, dbl_vol_map, ontrack_data;
    u16 rm_irq;
};
_Static_assert(sizeof(struct ida) == 0x6E, "IDA");
#define IDAF_BOOT_COMPLETE 0x0001
#define IDA_IS_ISA 0x0001

/* driver vector table: one per registered driver */
struct PK dvt {
    u16 res1;
    u32 next;
    u16 device_cnt;
    u32 aer, ddb, ddb_init;
    char name[16] __attribute__((nonstring)), date[8] __attribute__((nonstring)), time[8] __attribute__((nonstring)), rev[4] __attribute__((nonstring));
    u32 feature;
    u16 if_req;
    u8 bus_type;
    u32 ref_data;
    u8 first_drive, current_lgn;
    u32 load_handle;
    u8 max_target, max_lun;
    u32 entry_point;
    u8 init_count;
    u32 res[2];
};

/* device data block: one per controller, made by ISP_CREATE_DDB */
struct PK iddb {
    u32 phys, next, next_init, dcb;
    u8 nbuses, ios_flags;
    u16 sig;
    u32 dvt, devnode, res;
};
_Static_assert(sizeof(struct iddb) == 0x20, "DDB");

/* asynchronous event packets */
struct PK aep {
    u16 func, result;
    u32 ddb;
    u8 lgn, align[3];
};
struct PK aep_init {                /* AEP_INITIALIZE */
    struct aep h;
    u32 ref_data;
    u8 flags, max_target, max_lun;
    u32 dcb, devnode, regkey;
    u8 align;
};
_Static_assert(sizeof(struct aep_init) == 0x20, "AEP_bi_init");
struct PK aep_dcb {                 /* AEP_CONFIG_DCB, UNCONFIG, INQUIRY, timeout */
    struct aep h;
    u32 dcb;
};
struct PK aep_vrp { struct aep h; u32 vrp, drive; };    /* AEP_CREATE_VRP, AEP_DESTROY_VRP */
struct PK aep_mount { struct aep h; u32 vrp, drivemap, drive, effective, actual; };    /* AEP_MOUNT_NOTIFY */
#define AEP_INITIALIZE 0
#define AEP_SYSTEM_CRIT_SHUTDOWN 1
#define AEP_BOOT_COMPLETE 2
#define AEP_CONFIG_DCB 3
#define AEP_UNCONFIG_DCB 4
#define AEP_IOP_TIMEOUT 5
#define AEP_DEVICE_INQUIRY 6
#define AEP_HALF_SEC 7
#define AEP_1_SEC 8
#define AEP_2_SECS 9
#define AEP_4_SECS 10
#define AEP_ASSOCIATE_DCB 12
#define AEP_REAL_MODE_HANDOFF 13
#define AEP_SYSTEM_SHUTDOWN 14
#define AEP_UNINITIALIZE 15
#define AEP_MOUNT_NOTIFY 17
#define AEP_CREATE_VRP 18
#define AEP_DESTROY_VRP 19
#define AEP_SUCCESS 0
#define AEP_DEREGISTER 1
#define AEP_FAILURE 0xFFFF
#define AEP_NO_INQ_DATA 1
#define AEP_NO_MORE_DEVICES 2
#define AEP_BI_FL_SEND_CONFIG_AGAIN 0x02

/* calldown entry */
struct PK cd_entry {
    u32 io_address, flags, ddb, next;
    u16 expan_off;
    u8 layer_flags, lgn;
};
_Static_assert(sizeof(struct cd_entry) == 0x14, "DCB_cd_entry");
#define CD_DEPTH 10                 /* DCB_cd_table_depth */

/* device control block: the common part, then the physical one */
struct PK dcb_common {
    u32 physical_dcb, expansion_length, ptr_cd, next_dcb, next_logical_dcb;
    u8 drive_lttr_equiv, unit_number;
    u16 tsd_flags;
    u32 vrp_ptr, dmd_flags, device_flags, device_flags2, partition_start;
    u32 track_table_ptr, bds_ptr, res1, eid;
    u8 apparent_blk_shift, partition_type;
    u16 sig;
    u8 device_type;
    u32 exclusive_vm;
    u8 disk_bpb_flags, cassoc, sstor_host;
    u16 user_drvlet, res3;
    u8 acpi, spun_down, power_state, eid_len;
};
_Static_assert(sizeof(struct dcb_common) == 0x50, "DCB_COMMON");

struct PK dcb_bdd {                 /* DCB_BLOCKDEV */
    u32 next;
    u8 major, minor, subtype, int13;
    u32 flags, name_ptr;
    u32 apparent_sectors[2], apparent_blk_size, apparent_heads, apparent_cyls, apparent_spt;
    u32 sync_cmd_proc, command_proc, hw_int_proc;
    u32 queue_asc, queue_desc, cur_flags, int13_param, cur_command, cur_pos[2], res[5];
    u32 fastdisk_bdd;
};
_Static_assert(sizeof(struct dcb_bdd) == 0x68, "DCB_BLOCKDEV");

struct PK dcb {
    struct dcb_common c;
    u32 max_xfer_len;
    u32 actual_sectors[2], actual_blk_size, actual_heads, actual_cyls, actual_spt;
    u32 next_ddb_dcb, dev_node;
    u8 bus_type, bus_number, queue_freeze, max_sg_elements;
    u8 io_pend_count, lock_count;
    u16 scsi_vsd_flags;
    u8 scsi_target_id, scsi_lun, scsi_hba, max_sense_data_len;
    u16 srb_ext_size;
    u8 inquiry_flags[8], vendor_id[8], product_id[16], rev_level[4], port_name[8];
    u8 current_unit;
    u32 blocked_iop, vol_unlock_timer;
    u8 access_timer, vol_flags, q_algo, unit_on_ctl;
    u32 port_specific, spindown_timer;
    struct dcb_bdd bdd;
};
_Static_assert(__builtin_offsetof(struct dcb, bdd) == 0xC3, "DCB_bdd");
_Static_assert(sizeof(struct dcb) == 0x12B, "DCB");
#define DCB_CDROM_SIZE 0x4A3        /* the largest DCB a driver asks for: the CD-ROM one (our margin) */

#define DCB_type_disk 0x00
#define DCB_type_cdrom 0x05
#define DCB_type_floppy 0x0A
#define DCB_BUS_ESDI 0
#define DCB_BUS_SCSI 1
#define DCB_DEV2_ATAPI 2                    /* device_flags2: as ESDI_506.PDR marks an ATAPI drive */
#define DCB_DEV_PHYSICAL 0x00008000u
#define DCB_DEV_LOGICAL 0x00004000u
#define DCB_DEV_MUST_CONFIGURE 0x00000400u
#define DCB_DEV_TSD_PROCESSED 0x01000000u
#define DCB_DEV_INT13_CONFIGURED 0x10000000u
#define DCB_DEV_REMOVAL_PENDING 0x04000000u
#define BDF_Int13_Drive 0x01
#define BDF_Writeable 0x02
#define BDF_Removable 0x04
#define BDF_VERSION_002 0x400
#define DCB_dmd_phys_sgd 0x00000800u
#define DCB_dmd_phys_sgd_ptr 0x00001000u
#define DCB_q_fi_fo 0
#define DCB_q_sort 1
#define DCB_DEV_QUE_DESCEND 0x00200000u

/* I/O request: the client's part of the packet */
struct PK ior {
    u32 next;
    u16 func, status;
    u32 flags, callback;
    u32 start_addr[2];
    u32 xfer_count, buffer_ptr;
    u32 private_client, private_ios, private_port;
    u32 ureq[5];
    u32 req_req_handle, req_vol_handle, sgd_lin_phys;
    u8 num_sgds, vol_designtr;
    u16 ios_private_1;
    u32 res2[2];
};
_Static_assert(sizeof(struct ior) == 0x58, "IOR");

#define IOR_READ 0x00
#define IOR_WRITE 0x01
#define IOR_VERIFY 0x02
#define IOR_WRITEV 0x04
#define IOR_MEDIA_CHECK 0x05
#define IOR_MEDIA_CHECK_RESET 0x06
#define IOR_LOAD_MEDIA 0x07
#define IOR_EJECT_MEDIA 0x08
#define IOR_LOCK_MEDIA 0x09
#define IOR_UNLOCK_MEDIA 0x0A
#define IOR_COMPUTE_GEOM 0x0C
#define IOR_GEN_IOCTL 0x0D
#define IOR_CLEAR_QUEUE 0x10
#define IOR_DOS_RESET 0x11
#define IOR_SET_WRITE_STATUS 0x22
#define IOR_RESTART_QUEUE 0x23
#define IOR_ABORT_QUEUE 0x24
#define IOR_IDE_PASS_THROUGH 0x2B
#define IOR_SPIN_DOWN 0x25
#define IOR_SPIN_UP 0x26
#define IOR_FLUSH_DRIVE 0x27
#define IOR_FLUSH_DRIVE_AND_DISCARD 0x28

#define IORS_SUCCESS 0x00
#define IORS_INVALID_SECTOR 0x10
#define IORS_MEDIA_ERROR 0x14
#define IORS_DEVICE_ERROR 0x15
#define IORS_INVALID_COMMAND 0x16
#define IORS_NO_DEVICE 0x17
#define IORS_NOT_READY 0x20
#define IORS_MEMORY_ERROR 0x1D
#define IORS_WRITE_PROTECT 0x1F
#define IORS_NO_MEDIA 0x18
#define IORS_UNCERTAIN_MEDIA 0x19
#define IORS_WRONG_MEDIA 0x2A

#define IORF_SCATTER_GATHER 0x00000002u
#define IORF_BYPASS_VOLTRK 0x00000008u
#define IORF_BYPASS_QUEUE 0x00000800u
#define IORF_SYNC_CMD_DONE 0x00000080u
#define IORF_SYNC_COMMAND 0x00000100u
#define IORF_CHAR_COMMAND 0x00000200u
#define IORF_VERSION_002 0x00000400u
#define IORF_LOGICAL_START_SECTOR 0x00080000u
#define IORF_PARTITION_BIAS_ADDED 0x00100000u
#define IORF_DATA_IN 0x00200000u
#define IORF_DATA_OUT 0x00400000u
#define IORF_PHYS_SGDS 0x04000000u
#define IORF_PHYS_CMD 0x40000000u

/* scatter/gather descriptor */
struct sgd { u32 buf, size; };
/* a client's list at IOR_buffer_ptr with IORF_SCATTER_GATHER: the
 * BlockDev_Scatter_Gather layout, the count (in blocks) first, then the
 * buffer (observed with VFAT's reads) */
struct bdsg { u32 count, buf; };

/* I/O packet: IOS's header, then the IOR */
#define IOP_CB_DEPTH 6
struct PK iop {
    u32 physical, physical_dcb, original_dcb;
    u16 timer, timer_orig;
    u32 calldown_ptr, callback_ptr, voltrk_private, thread, srb, res[2];
    struct { u32 address, ref_data; } cb[IOP_CB_DEPTH];
    u8 format_head, format_xfer_rate;
    u16 format_track;
    u32 format_num_sectors;
    struct ior ior;
};
_Static_assert(__builtin_offsetof(struct iop, ior) == 0x64, "IOP_ior");
#define IOP_TIMEOUT 15              /* seconds, the IOS default */
#define IOP_SIZE ((u32)sizeof(struct iop))

/* volume request parameters */
struct PK vrp {
    u32 demand_flags, event_flags;
    u16 max_sgd, max_req_size;
    u32 delta_to_ior, block_size, fsd_hvol, fsd_entry, device_handle;
    u32 partition_offset, next_vrp, logical_handle, res;
};
_Static_assert(sizeof(struct vrp) == 0x30, "VRP");

/* IOS service packets (ILB_service_rtn) */
struct PK isp { u16 func, result; };
struct PK isp_ddb_create { struct isp h; u16 size; u32 ptr; u8 flags, pad; };
struct PK isp_dcb_create { struct isp h; u16 size; u32 ptr; u8 pad[2]; };
struct PK isp_iop_create { struct isp h; u16 size; u32 delta_to_ior, ptr; u8 flags, pad; };
struct PK isp_mem_alloc { struct isp h; u16 size; u32 ptr; u16 type; u8 flags, pad[3]; };
struct PK isp_mem_dealloc { struct isp h; u32 ptr; };
struct PK isp_calldown { struct isp h; u32 dcb, req, ddb; u16 expan_len; u32 flags; u8 lgn, pad; };
_Static_assert(sizeof(struct isp_calldown) == 0x18, "ISP_calldown_insert");
struct PK isp_associate { struct isp h; u32 dcb; u8 drive, flags, pad[2]; };
struct PK isp_dcb_get { struct isp h; u32 dcb, drive; };
struct PK isp_first_next { struct isp h; u32 cur, found; u8 type, pad[3]; };
struct PK isp_ddb_dealloc { struct isp h; u32 ddb, dvt; };
struct PK isp_dcb_destroy { struct isp h; u32 dcb; };
struct PK isp_query_match { struct isp h; u32 pdcb, drives; };
struct PK isp_dev_change { struct isp h; u32 pdcb, flags; };
struct PK isp_disassociate { struct isp h; u32 drive; };
struct PK isp_pick_letter { struct isp h; u32 pdcb; u8 letter[2], flags, pad; };
struct PK isp_registry_read { struct isp h; u32 dcb, name, type, size, buf; };
struct PK isp_find_ldm { struct isp h; u32 drive, pldm; };
struct PK isp_broadcast { struct isp h; u32 aep; };

#define ISP_CREATE_DDB 0
#define ISP_CREATE_DCB 1
#define ISP_CREATE_IOP 2
#define ISP_ALLOC_MEM 3
#define ISP_DEALLOC_MEM 4
#define ISP_INSERT_CALLDOWN 5
#define ISP_ASSOCIATE_DCB 6
#define ISP_GET_DCB 7
#define ISP_GET_FIRST_NEXT_DCB 8
#define ISP_DEALLOC_DDB 9
#define ISP_DESTROY_DCB 10
#define ISP_QUERY_MATCHING_DCBS 11
#define ISP_QUERY_REMOVE_DCB 12
#define ISP_DEVICE_REMOVED 13
#define ISP_DEVICE_ARRIVED 14
#define ISP_DISASSOCIATE_DCB 15
#define ISP_DRIVE_LETTER_PICK 16
#define ISP_REGISTRY_READ 17
#define ISP_FIND_LDM_ENTRY 18
#define ISP_DELETE_LDM_ENTRY 19
#define ISP_BROADCAST_AEP 20
#define ISP_PDL_FL_RELEASE 0x10

/* requestor service packets (IOS_Requestor_Service) */
struct PK irs { u8 func, result; };
struct PK irs_vrp_get { struct irs h; u8 dev_type; u32 designtr, handle, vrp; };
struct PK irs_vrp_replace { struct irs h; u8 designtr, flags; u32 old_vrp, new_vrp; };
struct PK irs_drv_get { struct irs h; u8 letter; u32 flags; };
struct PK irs_media_check { struct irs h; u8 designtr; u32 vrp; };
struct PK irs_mount { struct irs h; u16 drive; u32 vrp, drivemap, effective, actual; };
struct PK irs_drivemap { struct irs h; u8 designtr; u32 drivemap; };
#define IRS_GET_VRP 0
#define IRS_REPLACE_VRP 1
#define IRS_GET_DRVINFO 2
#define IRS_MEDIA_CHECK_RESET 3
#define IRS_SET_CUR_FLP_UNIT 4
#define IRS_REAL_MODE_HANDOFF 5
#define IRS_QUERY_VOLUME_LOCK 6
#define IRS_GET_LOGICAL_DRVS 7
#define IRS_MOUNT_NOTIFY 8
#define IRS_FIRSTNXT_CHAR_DEV 9
#define IRS_IS_DRVCOMPRESSED 10
#define IRS_V_G_NO_DEVICE 0xA0
#define IRS_SUCCESS 0
#define IRS_V_G_CHAR 0x01
#define IRS_V_R_DEF 0x02
#define IRS_M_C_R_UNCERTAIN_MEDIA 0xA2
#define IRS_DRV_INT13_DRIVE 0x01
#define IRS_DRV_REMOVABLE 0x04

#define VRP_dmd_small_memory 0x0010
#define VRP_dmd_word_align 0x0200
#define VRP_dmd_dword_align 0x0400
#define VRP_dmd_phys_sgd 0x0800
#define VRP_dmd_phys_sgd_ptr 0x1000
#define VRP_dmd_removable_supp 0x4000
#define VRP_dmd_lock_unlock_media 0x00010000
#define VRP_dmd_load_eject_media 0x00020000

#define VRP_ef_media_changed 0x0001
#define VRP_ef_media_uncertain 0x0002
#define VRP_ef_media (VRP_ef_media_changed | VRP_ef_media_uncertain)
#define VRP_ef_user_canceled 0x0020
#define VRP_ef_write_protected 0x0040

#undef PK

/* ios.c, for the rest of the kernel */
void ios_services(void);            /* the built-in IOS device and the kernel's disks as DCBs */
void ios_boot(void);                /* after the static VxDs: port and value-added drivers */
int ios_next_timeout(u32 *due);
void ios_timer(void);               /* every timer tick: the AEP timer events */
int ios_drive(u32 drive);             /* IOS has a device for the drive: 1, 2 one with removable media */
struct vrp *ios_get_vrp(u32 drive);   /* a new volume's parameters (IRS_GET_VRP), NULL if no device */
/* IRS_REPLACE_VRP, IRS_MOUNT_NOTIFY and IRS_MEDIA_CHECK_RESET (its IORS
 * status; v: the volume thought to be in the drive, or NULL) */
void ios_replace_vrp(u32 drive, u32 flags, struct vrp *old, struct vrp *new);
void ios_mount_notify(u32 drive, struct vrp *v);
u32 ios_media_check(u32 drive, struct vrp *v);
int ios_vrp_current(struct vrp *v);  /* the volume is the one in its drive */
int ios_vrp_io(struct vrp *v, u32 lba, u32 n, void *buf, int write);  /* blocks of a volume, synchronously */
int ios_vrp_ata(const struct vrp *v);
int ios_later(void);                /* the oldest request that waits for fsdcall.c: 1, 0: none */
int ios_vrp_ata(const struct vrp *v);
int ios_later(void);                /* the oldest request that waits for fsdcall.c: 1, 0: none */
int ios_has_later(void);
int ios_vrp_flush(struct vrp *v);
int ios_drive_atapi(u32 d);          /* drive d's atapi[] index, if the kernel's driver serves it, else -1 */
int ios_drive_cd(u32 d);             /* drive d (0 = A:) is a CD-ROM drive */
void ios_poll(void);                /* time-outs and timer events of the drivers, now */
void ios_poll_async(void);          /* the time-outs only, inside a VxD */
#endif
