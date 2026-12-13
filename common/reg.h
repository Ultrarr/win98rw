/* SPDX-License-Identifier: GPL-2.0-or-later
 * The registry: an in-memory tree of keys and values, read from and written
 * to a text file in the REGEDIT4 format (SYSTEM.REG in the Windows
 * directory). Shared by the kernel (VxD registry services, CONFIGMG), the
 * driver installer and the control panel, and built for the host in the
 * unit tests. Freestanding: the user supplies cfg_alloc and cfg_free. */
#ifndef COMMON_REG_H
#define COMMON_REG_H
#include <stdint.h>

#define REG_NONE 0
#define REG_SZ 1
#define REG_EXPAND_SZ 2
#define REG_BINARY 3
#define REG_DWORD 4
#define REG_MULTI_SZ 7

/* Predefined keys, as the Win32 and VxD registry APIs number them */
#define HKEY_CLASSES_ROOT 0x80000000u
#define HKEY_CURRENT_USER 0x80000001u
#define HKEY_LOCAL_MACHINE 0x80000002u
#define HKEY_USERS 0x80000003u
#define HKEY_CURRENT_CONFIG 0x80000005u
#define HKEY_DYN_DATA 0x80000006u

struct rval {
    struct rval *next;
    char *name;                 /* "" for the default value */
    uint32_t type, len;
    uint8_t *data;              /* strings include their terminating NUL */
};

struct rkey {
    struct rkey *next, *child, *parent;
    struct rval *vals;
    char *name;
};

void *cfg_alloc(uint32_t n);    /* supplied by the user of the library */
void cfg_free(void *p);

/* The root holds HKEY_LOCAL_MACHINE, HKEY_USERS and HKEY_DYN_DATA. */
struct rkey *reg_root(void);
/* A predefined key (HKEY_*), created when missing; 0 if unknown. */
struct rkey *reg_predef(uint32_t hkey);
/* Subkey path (backslashes, case-insensitive) under k; "" or 0 is k
 * itself. With create, missing keys are added. 0 if not found. */
struct rkey *reg_open(struct rkey *k, const char *path, int create);
/* Full path starting with a root name (HKEY_LOCAL_MACHINE or HKLM, ...). */
struct rkey *reg_open_path(const char *path, int create);
struct rkey *reg_subkey(struct rkey *k, uint32_t index);
/* A value and its name and data are borrowed until it is replaced or deleted. */
struct rval *reg_value(struct rkey *k, const char *name);
struct rval *reg_value_at(struct rkey *k, uint32_t index);
/* What a hive file (common/creg.c) can hold, as in Windows 98: key and
 * value names of up to 255 characters, value data of up to 65535 bytes
 * (a string's terminating NUL is not stored). Longer ones are refused
 * when they are set, so the tree can always be saved. */
#define REG_MAX_NAME 255u
#define REG_MAX_DATA 0xFFFFu
/* 1 if every key name in path is short enough to be created */
int reg_path_ok(const char *path);
/* Sets a value; for REG_SZ/REG_EXPAND_SZ a missing NUL is added. 0 on
 * success, -1 when out of memory, -2 when the name or the data is too
 * long. */
int reg_set(struct rkey *k, const char *name, uint32_t type, const void *data, uint32_t len);
int reg_set_str(struct rkey *k, const char *name, const char *s);
int reg_set_dword(struct rkey *k, const char *name, uint32_t v);
/* A string value (REG_SZ/REG_EXPAND_SZ) or 0. */
const char *reg_str(struct rkey *k, const char *name);
int reg_delete_value(struct rkey *k, const char *name);
/* Removes k and everything under it (not a root). */
int reg_delete_key(struct rkey *k);
/* Full path of k with its root name, e.g. HKEY_LOCAL_MACHINE\Enum. */
uint32_t reg_key_path(struct rkey *k, char *buf, uint32_t cap);

/* Merges a REGEDIT4 text into the tree. Returns the number of lines that
 * could not be understood. */
uint32_t reg_load(const char *text, uint32_t len);
/* Writes the tree (without HKEY_DYN_DATA) as REGEDIT4 text into buf when
 * it fits; returns the size the text needs (without a NUL). */
uint32_t reg_save(char *buf, uint32_t cap);
/* Frees the whole tree. */
void reg_clear(void);

int cfg_stricmp(const char *a, const char *b);
int cfg_strnicmp(const char *a, const char *b, uint32_t n);
uint32_t cfg_strlen(const char *s);
void cfg_memcpy(void *d, const void *s, uint32_t n);
char *cfg_strdup(const char *s);
char *cfg_strndup(const char *s, uint32_t n);

#endif
