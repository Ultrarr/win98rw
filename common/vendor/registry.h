/* SPDX-License-Identifier: GPL-2.0-or-later
 * W98RW vendor API function numbers in EAX. */
#ifndef W98RW_VENDOR_REGISTRY_H
#define W98RW_VENDOR_REGISTRY_H

/* Hive management (kernel/regapi.c). */
#define W98RW_REG_HIVE_INFO            0x100
#define W98RW_REG_HIVE_IMAGE           0x101
#define W98RW_REG_HIVE_SAVED           0x102
#define W98RW_REG_CLOSE_ALL            0x103
#define W98RW_REG_HIVE_SNAPSHOT        0x104
#define W98RW_REG_HIVE_COMMIT          0x105

/* The vendor entry uses the original VMM registry service numbers. */
#define VMM_REG_OPEN_KEY               0x148
#define VMM_REG_CLOSE_KEY              0x149
#define VMM_REG_CREATE_KEY             0x14A
#define VMM_REG_DELETE_KEY             0x14B
#define VMM_REG_ENUM_KEY               0x14C
#define VMM_REG_QUERY_VALUE            0x14D
#define VMM_REG_SET_VALUE              0x14E
#define VMM_REG_DELETE_VALUE           0x14F
#define VMM_REG_ENUM_VALUE             0x150
#define VMM_REG_QUERY_VALUE_EX         0x151
#define VMM_REG_SET_VALUE_EX           0x152
#define VMM_REG_FLUSH_KEY              0x155
#define VMM_REG_QUERY_INFO_KEY         0x15E

#endif
