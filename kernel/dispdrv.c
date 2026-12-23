/* SPDX-License-Identifier: GPL-2.0-or-later
 * The installed display driver, started from its driver key, as Windows
 * 98's VDD and GDI do (docs/cleanroom/vdd.md, "Loading the installed
 * driver"). The display node's software key names the mini-VDD
 * (DEFAULT\minivdd) and the display driver (DEFAULT\drv). The kernel
 * loads the mini-VDD with the static VxDs and tells GDI32 which .DRV to
 * enable in HKEY_DYN_DATA\win98rw\Display.
 *
 * A driver that hangs or crashes must not leave the machine without a
 * picture at every start. DISPDRV.STS in the Windows directory marks a
 * start that is under way: the kernel writes it before the mini-VDD runs
 * and removes it afterwards, GDI32 (w32/gdi32/drv.c) does the same around
 * the .DRV. A file still there at the next start, for the same device and
 * driver, means that start did not end: the driver is left alone and the
 * desktop uses VBE until DRVINST installs a driver again (it removes the
 * file). Holding Shift while the kernel starts skips the driver once. */
#include "kernel.h"
#include "vmmint.h"
#include "kfs.h"
#include "../common/reg.h"
#include "../common/dispdrv.h"

static char drv[64], mini[64], mark[256], sts[160];
static int live;                    /* the driver of the key is to be used */

static int same(const char *a, const char *b) { return !cfg_stricmp(a, b); }

const char *file_base(const char *p)
{
    const char *b = p;
    for (; *p; p++)
        if (*p == '\\' || *p == '/' || *p == ':')
            b = p + 1;
    return b;
}

static u32 slen(const char *s) { u32 n = 0; while (s[n]) n++; return n; }

static u32 add(char *o, u32 n, u32 cap, const char *s)
{
    while (*s && n + 1 < cap)
        o[n++] = *s++;
    o[n] = 0;
    return n;
}

/* a file name from an INF, without spaces around it; 0 if it does not fit */
static int name_of(char *o, u32 cap, const char *s)
{
    u32 n = 0;
    while (s && *s == ' ')
        s++;
    for (; s && *s; s++) {
        if (n + 1 >= cap)
            return 0;
        o[n++] = *s;
    }
    while (n && o[n - 1] == ' ')
        n--;
    o[n] = 0;
    return n != 0;
}

/* the marker names this device and driver */
static int marked(void)
{
    u32 len, phys = vmm_read_file(sts, &len);
    if (!phys)
        return 0;
    const char *t = P2V(phys);
    u32 n = slen(mark);
    int ours = len == n;
    for (u32 i = 0; ours && i < n; i++)
        ours = t[i] == mark[i];
    frame_free_contig(phys, (len + 4095) / 4096);
    return ours;
}

static void done(void)
{
    vmm_delete_file(sts);
    bc_flush(-1);
}

/* After the registry and the PCI devices: the mini-VDD to load with the
 * static VxDs, or NULL. */
const char *dispdrv_begin(void)
{
    char id[128];
    struct rkey *k = configmg_display_key(id, sizeof id);
    if (!k || !name_of(drv, sizeof drv, reg_str(k, "drv")) || same(file_base(drv), "vga.drv"))
        return NULL;                /* VGA.DRV's 4 bpp desktop is our VBE one */
    int vxd = name_of(mini, sizeof mini, reg_str(k, "minivdd"));
    const char *set = vmm_getenv("W98RW_DISPLAY");
    if (set && *set && !same(set, "AUTO")) {
        /* set by hand: the mini-VDD belongs to it if it is this driver */
        kprintf("display: W98RW_DISPLAY=%s instead of the installed %s\n", set, drv);
        return vxd && same(file_base(set), file_base(drv)) ? mini : NULL;
    }
    if (peek8(0x417) & 3) {
        kprintf("display: Shift is down: %s not started\n", drv);
        return NULL;
    }
    u32 n = add(sts, 0, sizeof sts, vmm_windir());
    add(sts, n, sizeof sts, DISPDRV_STS);
    n = add(mark, 0, sizeof mark, id);
    n = add(mark, n, sizeof mark, "\r\n");
    n = add(mark, n, sizeof mark, drv);
    add(mark, n, sizeof mark, "\r\n");
    if (marked()) {
        kprintf("display: the last start with %s did not finish (%s): VBE instead\n", drv, sts);
        configmg_display_failed();
        return NULL;
    }
    live = 1;
    if (!vxd)
        return NULL;
    if (!vmm_write_file(sts, mark, slen(mark)) || bc_flush(-1)) {
        /* without the marker a crash would repeat at every start */
        kprintf("display: cannot write %s: %s not started\n", sts, drv);
        live = 0;
        done();
        return NULL;
    }
    return mini;
}

/* The VxDs have started, and the mini-VDD had its display node. loaded:
 * the mini-VDD is among them. */
void dispdrv_end(const char *const *files, u32 n)
{
    if (!live)
        return;
    if (mini[0] && vmm_mini_failed()) { /* the marker stays: not tried again until it is installed anew */
        kprintf("display: mini-VDD %s failed: %s not started, VBE instead\n", mini, drv);
        configmg_display_failed();
        return;
    }
    int have = !mini[0];
    for (u32 i = 0; i < n && !have; i++)
        have = files[i] && same(files[i], file_base(mini));
    if (mini[0])
        done();
    if (!have) {
        kprintf("display: mini-VDD %s not loaded: %s not started, VBE instead\n", mini, drv);
        configmg_display_failed();
        return;
    }
    struct rkey *k = reg_open(reg_predef(HKEY_DYN_DATA), DISPDRV_KEY, 1);
    if (!k)
        return;
    reg_set_str(k, DISPDRV_DRIVER, drv);
    reg_set_str(k, DISPDRV_MARK, mark);
    reg_set_str(k, DISPDRV_DIR, vmm_windir());
    vmm_open_to_ring3();            /* the driver's DLLs get addresses of the VxDs' memory (MGAXDD32.DLL) */
    kprintf("display: installed driver %s, mini-VDD %s\n", drv, mini[0] ? mini : "none");
}
