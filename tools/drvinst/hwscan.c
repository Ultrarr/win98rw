/* SPDX-License-Identifier: GPL-2.0-or-later
 * The devices of this computer, for the driver pack match (match.h):
 *
 *   PCI       every function on bus 0 and the buses behind PCI-to-PCI
 *             bridges, read through configuration mechanism 1 (ports
 *             CF8h/CFCh; a win98rw program may use ports, as drivers in
 *             WINMM do)
 *   PnP BIOS  the system board's device nodes (Plug and Play BIOS 1.0a:
 *             "$PnP" in F0000h-FFFFFh, functions 0 and 1 through the
 *             real-mode entry point, called with DPMI function 0301h on a
 *             stack in DOS memory); the notebooks' built-in sound chips
 *             (ESS1879, Yamaha OPL3-SA) are found this way
 *
 *   nodes     what else the kernel's device tree has (HKEY_DYN_DATA\Config
 *             Manager\Enum): ISA Plug and Play devices (kernel/isapnp.c)
 *             and the functions a card's driver made nodes for
 *             (VIRTUAL\..., MF\...)
 *
 * Only on win98rw itself; on the host there are none (hw_from_text gives
 * devices for tests). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "match.h"
#include "../../common/vendor/devices.h"
#include "../../w32/lib/vendor.h"

#if defined(_WIN32) && defined(__i386__)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static unsigned long pci_rd(int bus, int dev, int fn, int reg)
{
    unsigned long a = 0x80000000ul | (unsigned long)bus << 16 | (unsigned long)dev << 11 |
                      (unsigned long)fn << 8 | (unsigned long)(reg & 0xFC), v;
    __asm__ volatile("outl %0, %w1" :: "a"(a), "Nd"(0xCF8));
    __asm__ volatile("inl %w1, %0" : "=a"(v) : "Nd"(0xCFC));
    return v;
}

static int scan_pci(struct hw_dev *d, int max)
{
    unsigned long save, probe;
    /* mechanism 1 is there when CF8h keeps what was written (a machine
     * without PCI, such as a VL-bus 486, has nothing there) */
    __asm__ volatile("inl %w1, %0" : "=a"(save) : "Nd"(0xCF8));
    __asm__ volatile("outl %0, %w1" :: "a"(0x80000000ul), "Nd"(0xCF8));
    __asm__ volatile("inl %w1, %0" : "=a"(probe) : "Nd"(0xCF8));
    if (probe != 0x80000000ul || (pci_rd(0, 0, 0, 0) & 0xFFFF) == 0xFFFF) {
        __asm__ volatile("outl %0, %w1" :: "a"(save), "Nd"(0xCF8));
        return 0;                           /* no PCI */
    }
    /* each bus: the bridge in front of it (bus, dev << 3 | fn), -1 for bus 0 */
    int buses[16] = { 0 }, up_bus[16] = { -1 }, up_devfn[16] = { 0 }, nb = 1, n = 0;
    for (int bi = 0; bi < nb; bi++)
        for (int dev = 0; dev < 32; dev++) {
            int nf = (pci_rd(buses[bi], dev, 0, 0) & 0xFFFF) == 0xFFFF ? 0
                   : (pci_rd(buses[bi], dev, 0, 0x0C) >> 16 & 0x80) ? 8 : 1;
            for (int fn = 0; fn < nf; fn++) {
                unsigned long id = pci_rd(buses[bi], dev, fn, 0);
                if ((id & 0xFFFF) == 0xFFFF)
                    continue;
                unsigned long cr = pci_rd(buses[bi], dev, fn, 8), hdr = pci_rd(buses[bi], dev, fn, 0x0C) >> 16 & 0x7F;
                unsigned long sub = hdr == 0 ? pci_rd(buses[bi], dev, fn, 0x2C) : 0;
                if (hdr == 1 && nb < 16) {          /* PCI-to-PCI bridge: its secondary bus */
                    int sec = (int)(pci_rd(buses[bi], dev, fn, 0x18) >> 8 & 0xFF);
                    if (sec) {
                        up_bus[nb] = bi;
                        up_devfn[nb] = dev << 3 | fn;
                        buses[nb++] = sec;
                    }
                }
                /* behind a bridge, Windows 98 names the function by the
                 * device/function bytes from it up to the root bus, then
                 * the root bus number: 000800 for 01:00.0 behind 00:01.0 */
                char path[40] = "";
                if (buses[bi]) {
                    int k = sprintf(path, "%02X", dev << 3 | fn), b = bi;
                    for (int hops = 0; up_bus[b] >= 0 && hops < 16 && k < 34; hops++) {
                        k += sprintf(path + k, "%02X", up_devfn[b]);
                        b = up_bus[b];
                    }
                    sprintf(path + k, "%02X", buses[b] & 0xFF);
                }
                if (n < max)
                    hw_pci_ids(&d[n++], (unsigned)(id & 0xFFFF), (unsigned)(id >> 16),
                               sub, (unsigned)(cr & 0xFF),
                               cr >> 8, buses[bi], dev, fn, path);
            }
        }
    __asm__ volatile("outl %0, %w1" :: "a"(save), "Nd"(0xCF8));
    return n;
}

/* ------------------------------------------------------------ PnP BIOS */

struct rmregs {
    unsigned long edi, esi, ebp, res, ebx, edx, ecx, eax;
    unsigned short flags, es, ds, fs, gs, ip, cs, sp, ss;
} __attribute__((packed));

static int dpmi(unsigned ax, unsigned long *bx, unsigned long *cx, unsigned long *dx, void *di)
{
    unsigned long a = ax, b = bx ? *bx : 0, c = cx ? *cx : 0, d = dx ? *dx : 0;
    unsigned char cf;
    __asm__ volatile("push %%es\n push %%ds\n pop %%es\n int $0x31\n pop %%es\n setc %b0"
                     : "=m"(cf), "+a"(a), "+b"(b), "+c"(c), "+d"(d)
                     : "D"(di) : "memory", "cc", "esi");
    if (bx) *bx = b;
    if (cx) *cx = c;
    if (dx) *dx = d;
    return cf ? -1 : (int)(a & 0xFFFF);
}

/* reads n bytes at segment:offset of the first megabyte */
static int rm_read(unsigned seg, unsigned off, void *dst, unsigned n)
{
    unsigned long bx = seg;
    int sel = dpmi(0x0002, &bx, 0, 0, 0);
    if (sel < 0)
        return -1;
    unsigned char *o = dst;
    for (unsigned i = 0; i < n; i++) {
        unsigned char b;
        __asm__ volatile("push %%fs\n mov %w1, %%fs\n movb %%fs:(%2), %0\n pop %%fs"
                         : "=q"(b) : "r"(sel), "r"((off + i) & 0xFFFF));
        o[i] = b;
    }
    return 0;
}

struct pnphdr {
    unsigned rm_seg, rm_off, data_seg;
};

static int find_pnp(struct pnphdr *h)
{
    static unsigned char rom[0x10000];
    if (rm_read(0xF000, 0, rom, 0x8000) || rm_read(0xF000, 0x8000, rom + 0x8000, 0x8000))
        return -1;
    for (unsigned o = 0; o + 0x21 <= sizeof rom; o += 16) {
        if (memcmp(rom + o, "$PnP", 4))
            continue;
        unsigned len = rom[o + 5];
        unsigned char sum = 0;
        if (len < 0x21 || o + len > sizeof rom)
            continue;
        for (unsigned i = 0; i < len; i++)
            sum = (unsigned char)(sum + rom[o + i]);
        if (sum)
            continue;
        h->rm_off = rom[o + 0x0D] | rom[o + 0x0E] << 8;
        h->rm_seg = rom[o + 0x0F] | rom[o + 0x10] << 8;
        h->data_seg = rom[o + 0x1B] | rom[o + 0x1C] << 8;
        return 0;
    }
    return -1;
}

/* DOS memory: the stack with the call's arguments, the node count and
 * size, the node buffer */
#define PB_STACK 0x400          /* arguments at SS:SP, the stack grows down from here */
#define PB_NUM   0x400
#define PB_SIZE  0x402
#define PB_NODE  0x404
#define PB_BUF   0x410
#define PB_PARAS ((PB_BUF + 0x1000) / 16)

static int pnp_call(const struct pnphdr *h, unsigned seg, unsigned char *mem,
                    const unsigned short *args, int nargs)
{
    struct rmregs r;
    memcpy(mem + PB_STACK - 16, args, (size_t)nargs * 2);
    memset(&r, 0, sizeof r);
    r.cs = (unsigned short)h->rm_seg;
    r.ip = (unsigned short)h->rm_off;
    r.ss = (unsigned short)seg;
    r.sp = PB_STACK - 16;
    r.ds = r.es = (unsigned short)seg;
    unsigned long bx = 0, cx = 0;
    if (dpmi(0x0301, &bx, &cx, 0, &r) < 0)
        return -1;
    return (int)(r.eax & 0xFFFF);
}

static int scan_pnpbios(struct hw_dev *d, int max)
{
    struct pnphdr h;
    if (max <= 0 || find_pnp(&h))
        return 0;
    unsigned long bx = PB_PARAS, dx = 0;
    int seg = dpmi(0x0100, &bx, 0, &dx, 0);
    if (seg < 0)
        return 0;
    unsigned char *mem = (unsigned char *)((unsigned long)seg << 4);  /* the first megabyte is flat */
    memset(mem, 0, PB_BUF);
    unsigned short s = (unsigned short)seg;
    /* function 0: number of nodes and the largest node */
    unsigned short a0[] = { 0, PB_NUM, s, PB_SIZE, s, (unsigned short)h.data_seg };
    int n = 0;
    if (pnp_call(&h, s, mem, a0, 6) == 0) {
        unsigned size = mem[PB_SIZE] | mem[PB_SIZE + 1] << 8;
        mem[PB_NODE] = 0;
        for (int guard = 0; guard < 256 && mem[PB_NODE] != 0xFF && n < max && size && size <= 0x1000; guard++) {
            /* function 1: the node, its current configuration (control 1) */
            unsigned short a1[] = { 1, PB_NODE, s, PB_BUF, s, 1, (unsigned short)h.data_seg };
            if (pnp_call(&h, s, mem, a1, 7))
                break;
            unsigned char *nd = mem + PB_BUF;
            unsigned nlen = nd[0] | nd[1] << 8;
            if (nlen < 12 || nlen > size)
                break;
            unsigned long ids[HW_MAXIDS];
            int ni = 0;
            ids[ni++] = nd[3] | nd[4] << 8 | (unsigned long)nd[5] << 16 | (unsigned long)nd[6] << 24;
            unsigned long type = (unsigned long)nd[7] << 16 | nd[8] << 8 | nd[9];
            /* three resource lists: allocated, possible, compatible ids */
            unsigned p = 12, list = 0;
            while (p < nlen && list < 3) {
                unsigned t = nd[p], name, len, hl;
                if (t & 0x80) {
                    if (p + 3 > nlen)
                        break;
                    name = t & 0x7F;
                    len = nd[p + 1] | nd[p + 2] << 8;
                    hl = 3;
                } else {
                    name = t >> 3 & 0x0F;
                    len = t & 7;
                    hl = 1;
                }
                if (!(t & 0x80) && name == 0x0F) {     /* end tag */
                    list++;
                    p += hl + len;
                    continue;
                }
                if (list == 2 && !(t & 0x80) && name == 0x03 && len == 4 && ni < HW_MAXIDS && p + 5 <= nlen)
                    ids[ni++] = nd[p + 1] | nd[p + 2] << 8 | (unsigned long)nd[p + 3] << 16 |
                                (unsigned long)nd[p + 4] << 24;
                p += hl + len;
            }
            hw_pnp_ids(&d[n], ids, ni, nd[2], type);
            n++;
        }
    }
    dx &= 0xFFFF;
    dpmi(0x0101, 0, 0, &dx, 0);
    return n;
}

/* ------------------------------------------------------ the device tree */

static void value(HKEY k, const char *name, char *o, DWORD cap)
{
    DWORD type = 0, n = cap - 1;
    if (RegQueryValueExA(k, name, 0, &type, (BYTE *)o, &n) || type != REG_SZ)
        n = 0;
    o[n] = 0;
}

static int scan_nodes(struct hw_dev *d, int max, int children)
{
    /* found above, or not a device a pack has drivers for */
    static const char *const not[] = { "PCI\\", "ROOT\\", "HTREE\\", "BIOS\\", "ESDI\\", "ISAPNP\\READDATAPORT\\" };
    HKEY tree;
    int n = 0;
    if (RegOpenKeyExA(HKEY_DYN_DATA, "Config Manager\\Enum", 0, KEY_READ, &tree))
        return 0;
    char name[40], key[200], path[210], hw[400], compat[200], desc[64];
    for (DWORD i = 0; n < max; i++) {
        DWORD len = sizeof name;
        HKEY k;
        if (RegEnumKeyExA(tree, i, name, &len, 0, 0, 0, 0))
            break;
        if (RegOpenKeyExA(tree, name, 0, KEY_READ, &k))
            continue;
        value(k, "HardWareKey", key, sizeof key);
        RegCloseKey(k);
        int skip = !key[0];
        for (unsigned j = 0; j < sizeof not / sizeof not[0]; j++)
            skip |= !_strnicmp(key, not[j], strlen(not[j]));
        skip |= children && !_strnicmp(key, "ISAPNP\\", 7);
        snprintf(path, sizeof path, "Enum\\%s", key);
        if (skip || RegOpenKeyExA(HKEY_LOCAL_MACHINE, path, 0, KEY_READ, &k))
            continue;
        value(k, "HardwareID", hw, sizeof hw);
        value(k, "CompatibleIDs", compat, sizeof compat);
        value(k, "DeviceDesc", desc, sizeof desc);
        RegCloseKey(k);
        hw_node_ids(&d[n++], key, hw, compat, desc);
    }
    RegCloseKey(tree);
    return n;
}

void hw_start_node(const char *key)
{
    unsigned node = 0;
    if (!vendor(W98RW_CM_LOCATE_DEVNODE, &node, 0, 0, (unsigned)key) && node)
        vendor(W98RW_CM_SETUP_NODE, &node, 0, 0, 0);
}

int hw_scan_children(struct hw_dev *d, int max) { return scan_nodes(d, max, 1); }

int hw_scan(struct hw_dev *d, int max)
{
    int n = scan_pci(d, max);
    n += scan_nodes(d + n, max - n, 0);
    char v[8];                  /* SET or the registry's settings (docs/SETTINGS.md) */
    if (GetEnvironmentVariableA("W98RW_NOPNPBIOS", v, sizeof v) != 1 || v[0] != '1')
        n += scan_pnpbios(d + n, max - n);
    return n;
}

#else

void hw_start_node(const char *key) { (void)key; }

int hw_scan_children(struct hw_dev *d, int max) { return hw_scan(d, max); }

int hw_scan(struct hw_dev *d, int max)
{
    (void)d;
    (void)max;
    return 0;
}

#endif
