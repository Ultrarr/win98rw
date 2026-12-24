/* Loader environment and W98RW_ registry settings.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef KERNEL_SETTINGS_H
#define KERNEL_SETTINGS_H

/* vmm.c returns a shared buffer. Consume it before the next lookup. */
const char *vmm_getenv(const char *name);

static inline int vmm_flag(const char *name)
{
    const char *v = vmm_getenv(name);
    return v && v[0] == '1' && !v[1];
}

/* Legacy device switches inspect only the first two characters of OFF.
 * Zero has a separate meaning for some of these settings. */
static inline int setting_is_off(const char *v)
{
    return v && (v[0] | 0x20) == 'o' && (v[1] | 0x20) == 'f';
}

static inline int setting_is_on(const char *v)
{
    return v && (v[0] | 0x20) == 'o' && (v[1] | 0x20) == 'n';
}

/* Swap and logging require an exact OFF or 0. */
static inline int setting_off_or_zero(const char *v)
{
    return (v && v[0] == '0' && !v[1]) ||
           (setting_is_off(v) && (v[2] | 0x20) == 'f' && !v[3]);
}

/* VMXMS and VMDPMIMEM read a decimal prefix. Stop once it covers the
 * 32-bit address space, before another digit could overflow. Zero is auto. */
static inline unsigned vmm_memory_kb(const char *name)
{
    const char *v = vmm_getenv(name);
    unsigned kb = 0;
    while (v && *v >= '0' && *v <= '9' && kb < 0x400000u)
        kb = kb * 10 + (unsigned)(*v++ - '0');
    return kb;
}

#endif
