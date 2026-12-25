/* SPDX-License-Identifier: GPL-2.0-or-later
 * VDD, the virtual display device (VxD id 0Ah), built into the kernel:
 * the services a chip's mini-VDD links to, the mini-VDD dispatch table,
 * and the protected mode API the 16-bit display minidriver calls.
 * Specification: docs/cleanroom/vdd.md. */
#include "vmmint.h"
#include "vflat.h"

/* a display driver's bank switch: EAX = bank; all other registers may change */
static void vbank_call(const u8 *code, u32 bank)
{
    u32 a = bank, d;
    __asm__ volatile("pushl %%ebx\n pushl %%esi\n pushl %%edi\n pushl %%ebp\n cld\n call *%%ecx\n"
                     "popl %%ebp\n popl %%edi\n popl %%esi\n popl %%ebx\n cld"
                     : "+a"(a), "=d"(d), "+c"(code) :: "memory", "cc");
}
#include "vflatbank.h"
#include "../common/vidmode.h"
#include "../common/monitor.h"

#define NMINI 62                    /* dispatch entries of a Windows 98 mini-VDD */
enum {
    MV_REGISTER_DISPLAY_DRIVER = 0, MV_GET_VDD_BANK = 1, MV_SAVE_REGISTERS = 8,
    MV_DISPLAY_DRIVER_DISABLING = 26, MV_PRE_CRTC_MODE_CHANGE = 28,
    MV_POST_CRTC_MODE_CHANGE = 29, MV_GET_TOTAL_VRAM_SIZE = 36, MV_GET_CHIP_ID = 42,
    MV_GET_MONITOR_INFO = 56,
};

static u32 mini[NMINI];             /* the mini-VDD's routines, 0 = none */
static int mini_seen;               /* the table was handed out */
static u32 chip_id, video_bytes;
static int registering;
int vdd_registering(void) { return registering; }
static struct {
    u32 cb_sel, cb_off, screen_bytes, busy_addr;
    u32 plane_off, plane_bytes;     /* the VGA 4-plane area after the screen, 0 = none */
    int registered;
} drv;

static const char *const mini_names[NMINI] = {
    "REGISTER_DISPLAY_DRIVER", "GET_VDD_BANK", "SET_VDD_BANK", "RESET_BANK",
    "PRE_HIRES_TO_VGA", "POST_HIRES_TO_VGA", "PRE_VGA_TO_HIRES", "POST_VGA_TO_HIRES",
    "SAVE_REGISTERS", "RESTORE_REGISTERS", "MODIFY_REGISTER_STATE",
    "ACCESS_VGA_MEMORY_MODE", "ACCESS_LINEAR_MEMORY_MODE", "ENABLE_TRAPS",
    "DISABLE_TRAPS", "MAKE_HARDWARE_NOT_BUSY", "VIRTUALIZE_CRTC_IN",
    "VIRTUALIZE_CRTC_OUT", "VIRTUALIZE_SEQUENCER_IN", "VIRTUALIZE_SEQUENCER_OUT",
    "VIRTUALIZE_GCR_IN", "VIRTUALIZE_GCR_OUT", "SET_LATCH_BANK", "RESET_LATCH_BANK",
    "SAVE_LATCHES", "RESTORE_LATCHES", "DISPLAY_DRIVER_DISABLING", "SELECT_PLANE",
    "PRE_CRTC_MODE_CHANGE", "POST_CRTC_MODE_CHANGE", "VIRTUALIZE_DAC_OUT",
    "VIRTUALIZE_DAC_IN", "GET_CURRENT_BANK_WRITE", "GET_CURRENT_BANK_READ", "SET_BANK",
    "CHECK_HIRES_MODE", "GET_TOTAL_VRAM_SIZE", "GET_BANK_SIZE", "SET_HIRES_MODE",
    "PRE_HIRES_SAVE_RESTORE", "POST_HIRES_SAVE_RESTORE", "VESA_SUPPORT", "GET_CHIP_ID",
    "CHECK_SCREEN_SWITCH_OK", "VIRTUALIZE_BLTER_IO", "SAVE_MESSAGE_MODE_STATE",
    "SAVE_FORCED_PLANAR_STATE", "VESA_CALL_POST_PROCESSING", "PRE_INT_10_MODE_SET",
    "GET_NUM_UNITS", "TURN_VGA_OFF", "TURN_VGA_ON", "SET_ADAPTER_POWER_STATE",
    "GET_ADAPTER_POWER_STATE_CAPS", "SET_MONITOR_POWER_STATE",
    "GET_MONITOR_POWER_STATE_CAPS", "GET_MONITOR_INFO", "I2C_OPEN", "I2C_ACCESS",
    "GPIO_OPEN", "GPIO_ACCESS", "COPYPROTECTION_ACCESS",
};

static u32 win_vm(void) { return vmm_handle(&vms[0]); }

/* Call mini-VDD function fn; 1 if it has one. c->ebx and c->ebp are set
 * here (the Windows VM and its client registers when not given). */
static int mini_call(u32 fn, struct cregs *c, u32 *eflags)
{
    if (fn >= NMINI || !mini[fn])
        return 0;
    if (!c->ebx)
        c->ebx = win_vm();
    if (!c->ebp)
        c->ebp = (u32)&vms[0].regs.edi;
    u32 fl = vmm_call(mini[fn], c);
    if (eflags)
        *eflags = fl;
    if (vmm_trace)
        kprintf("vdd: mini-VDD %s -> eax=%x ecx=%x edx=%x cf=%u\n", mini_names[fn],
                c->eax, c->ecx, c->edx, fl & EFL_CF);
    return 1;
}

/* The monitor's EDID: Windows 98 asks the mini-VDD first (a C call: the
 * display devnode, 1 = the EDID, the buffer; 0 = done), then the video
 * BIOS. W98RW_DDC=0 asks nobody. */
INIT int vdd_read_edid(u32 display_node, u8 *edid)
{
    const char *s = vmm_getenv("W98RW_DDC");
    if (s && s[0] == '0' && !s[1])
        return 0;
    memset(edid, 0, EDID_SIZE);
    if (mini[MV_GET_MONITOR_INFO] &&
        vmm_ccall5(mini[MV_GET_MONITOR_INFO], display_node, 1, (u32)edid, 0, 0) == 0 && monitor_edid_ok(edid)) {
        kprintf("vdd: EDID from the mini-VDD\n");
        return 1;
    }
    memset(edid, 0, EDID_SIZE);
    return vmm_bios_edid(edid) && monitor_edid_ok(edid);
}

/* ------------------------------------------------------------- services */

static void s_mini_table(struct sregs *f)
{
    f->edi = (u32)mini;
    f->ecx = NMINI;
    mini_seen = 1;
    f->eflags &= ~EFL_CF;
}

static void s_virtual_port(struct sregs *f)
{
    if (vmm_trace)
        kprintf("vdd: Register_Virtual_Port edx=%x eax=%x\n", f->edx, f->eax);
    f->eflags &= ~EFL_CF;
}

/* VDD_Takeover_VGA_Port: a VxD's own handler for a port from 3C0h to 3DFh.
 * vdd.md, "Taking over a VGA port". */
static u32 taken[32], ntaken_mask, vdd_handler;

/* the VDD's handler as VxDs call it: EAX value, EBX = VM, ECX = type,
 * EDX = port */
static void vdd_handler_run(struct sregs *f)
{
    struct vm *v = vmm_vm_of(f->ebx);
    u32 n = f->ecx & 0x10 ? 4 : f->ecx & 8 ? 2 : 1;
    if (!v)
        v = vm_cur;
    for (u32 i = 0; i < n; i++) {
        u32 sh = 8 * i;
        u8 b = vm_vga_byte(v, (u16)(f->edx + i), (f->ecx & 4) != 0, (u8)(f->eax >> sh));
        if (!(f->ecx & 4))
            f->eax = (f->eax & ~(0xFFu << sh)) | (u32)b << sh;
    }
    f->eflags &= ~EFL_CF;
}

int vdd_ports_taken(void) { return ntaken_mask != 0; }

u8 vdd_port(struct vm *v, u16 port, int out, u8 val)
{
    u32 i = port - 0x3C0u;
    if (i >= 32 || !taken[i])
        return vm_vga_byte(v, port, out, val);
    if (vmm_in_failed(taken[i])) {  /* a mini-VDD that crashed: ours again */
        taken[i] = 0;
        ntaken_mask &= ~(1u << i);
        vm_vga_taken(ntaken_mask);
        return vm_vga_byte(v, port, out, val);
    }
    struct cregs c = { val, vmm_handle(v), out ? 4 : 0, port, i, 0, vmm_client(v) };
    vmm_call(taken[i], &c);
    return (u8)c.eax;
}

static void s_takeover_port(struct sregs *f)
{
    u32 i = f->edx - 0x3C0u;
    if (i >= 32 || !f->ecx) {
        f->eflags |= EFL_CF;
        return;
    }
    u32 old = taken[i] ? taken[i] : vdd_handler, new = f->ecx;
    if (vmm_trace)
        kprintf("vdd: Takeover_VGA_Port %x: %p, was %p\n", f->edx, new, old);
    taken[i] = new == vdd_handler ? 0 : new;    /* our own handler given back */
    ntaken_mask = taken[i] ? ntaken_mask | 1u << i : ntaken_mask & ~(1u << i);
    vm_vga_taken(ntaken_mask);
    f->ecx = old;
    f->edx = i;
    f->eflags &= ~EFL_CF;
}

static void s_vm_info(struct sregs *f)
{
    /* the owners of the CRTC and of the video memory: here always the VM
     * that has the screen */
    f->edi = f->esi = vmm_handle(vm_focus);
    f->eflags &= ~EFL_CF;
}

static void s_special_ids(struct sregs *f)
{
    f->esi = 0xFFFF0001u;           /* pseudo handles: never a real VM */
    f->edi = 0xFFFF0002u;
    f->eflags &= ~EFL_CF;
}

struct displayinfo {
    u16 hdr_size, info_flags;
    u32 devnode;
    char driver[16];
    u16 xres, yres, dpi;
    u8 planes, bpp;
    u16 refresh_max, refresh_min, low_horz, high_horz, low_vert, high_vert;
    u32 monitor_devnode;
    u8 hsync_pol, vsync_pol;
    u32 reserved[4], desktop_x, desktop_y;
} __attribute__((packed));

enum {
    DI_MODE = __builtin_offsetof(struct displayinfo, refresh_max),
    DI_MONITOR = __builtin_offsetof(struct displayinfo, reserved),
    DI_DESKTOP = sizeof(struct displayinfo)
};

/* Both VDD interfaces echo the requested length and write only complete
 * groups of fields. Even the 32-byte mode group needs a 34-byte request. */
static u32 displayinfo_bytes(u32 size)
{
    if (size < 34)
        return 0;
    if (size < DI_MONITOR)
        return DI_MODE;
    return size < DI_DESKTOP ? DI_MONITOR : DI_DESKTOP;
}

/* any_rate: the monitor's data even when the user's settings are not to
 * use them (8085h) */
static COLD void fill_displayinfo(void *buf, u32 size, u16 hdr_size, int any_rate)
{
    struct displayinfo d;
    memset(&d, 0, sizeof d);
    d.hdr_size = hdr_size;
    d.devnode = configmg_display_node(d.driver, sizeof d.driver);
    int width = 640, height = 480, depth = 8;
    const char *mode = vmm_getenv("W98RW_VIDEO");
    if (mode)
        parse_mode(mode, &width, &height, &depth);
    int requested = vm_display_depth();
    if (requested)
        depth = requested;
    u32 res = vm_display_res();
    if (res) {
        width = (int)(res & 0xFFFF);
        height = (int)(res >> 16);
    }
    d.xres = (u16)width;
    d.yres = (u16)height;
    d.dpi = 96;
    d.planes = 1;
    d.bpp = (u8)depth;
    d.desktop_x = d.xres;
    d.desktop_y = d.yres;
    /* Without a monitor devnode Windows 98 SE sets both monitor flags and
     * leaves the refresh bounds zero (vdd.md, "Monitor data"). */
    struct monitor_info m = { .flags = MON_NOT_ACTIVE | MON_NOT_VALID };
    d.monitor_devnode = configmg_monitor(&m, d.xres, d.yres, any_rate);
    d.info_flags = m.flags;
    d.refresh_max = m.refresh_max;
    d.refresh_min = m.refresh_min;
    d.low_horz = m.low_horz;
    d.high_horz = m.high_horz;
    d.low_vert = m.low_vert;
    d.high_vert = m.high_vert;
    d.hsync_pol = m.hsync_pol;
    d.vsync_pol = m.vsync_pol;
    memcpy(buf, &d, size);
}

static void s_get_displayinfo(struct sregs *f)
{
    /* VDD_Get_DISPLAYINFO takes a linear buffer in EAX. Unlike the PM
     * entry, the VxD service also reports failure in carry. */
    u32 bytes = displayinfo_bytes(f->ecx);
    if (!f->eax || !bytes) {
        f->eax = 0xFFFFFFFFu;
        f->eflags |= EFL_CF;
        return;
    }
    fill_displayinfo((void *)f->eax, bytes, (u16)f->ecx, 0);
    f->eax = 0;
    f->eflags &= ~EFL_CF;
}

/* VDD_Do_Physical_IO: ECX = I/O type as for I/O handlers (bit 2 out,
 * bits 0-1 / 3-4 size), EDX = port, EAX = value */
static void s_physical_io(struct sregs *f)
{
    u16 port = (u16)f->edx;
    int size = f->ecx & 0x10 ? 4 : f->ecx & 8 ? 2 : 1;
    if (f->ecx & 4)
        out_size(port, f->eax, size);
    else
        set_acc(&f->eax, size, in_size(port, size));
    f->eflags &= ~EFL_CF;
}


/* ---------------------------------------------------------------- PM API */

/* VDD_DRIVER_REGISTER: ask the mini-VDD where the VGA 4-plane area of
 * windowed DOS boxes goes (GET_VDD_BANK with ECX = Client_ECX = the
 * visible screen's bytes). It answers the area's start in ECX (on its
 * bank boundary) and its size in EDX, or EDX = the entry ECX to refuse.
 * The VDD keeps that memory, so the answer is the area's end. Without a
 * mini-VDD function, or for a driver that passes EDX = -1 (4-plane
 * programs full screen only), nothing is kept. win98rw saves DOS screens
 * in system memory and leaves the area unused, but the driver's
 * off-screen layout (DirectDraw heap, staging areas) is then the one it
 * has on Windows 98. Specification: docs/cleanroom/vdd.md, 80h. */
static u32 plane_area(struct regs *r)
{
    u32 screen = r->ecx;
    drv.plane_off = drv.plane_bytes = 0;
    if (r->edx == 0xFFFFFFFFu || !mini[MV_GET_VDD_BANK])
        return screen;
    struct cregs c = { 0 };
    c.ecx = screen;
    c.edx = screen;
    c.ebp = (u32)&r->edi;
    mini_call(MV_GET_VDD_BANK, &c, 0);
    u32 start = c.ecx, size = c.edx, end = start + size;
    if (size == screen || size == 0 || size > 0x10000 || start < screen || end < start ||
        (video_bytes && end > video_bytes)) {
        kprintf("vdd: no VGA 4-plane area (ecx=%x edx=%x)\n", c.ecx, c.edx);
        return screen;
    }
    drv.plane_off = start;
    drv.plane_bytes = size;
    kprintf("vdd: VGA 4-plane area %x-%x (eax=%x), driver memory from %x\n",
            start, end - 1, c.eax, end);
    return end;
}

/* the display minidriver's call: r = its client registers */
COLD void vdd_pm_api(struct regs *r)
{
    u32 fn = r->eax;
    struct cregs c = { 0 };
    if (vmm_trace)
        kprintf("vdd: PM API %x ebx=%x ecx=%x edx=%x\n", fn, r->ebx, r->ecx, r->edx);
    if (!(r->eflags & EFL_VM))      /* Client_ES..GS hold the selectors */
        pm_sels_to_v86(r);
    switch (fn) {
    case 0x80:                      /* VDD_DRIVER_REGISTER */
        drv.screen_bytes = r->ecx;
        drv.cb_sel = r->es & 0xFFFF;
        drv.cb_off = r->edi & 0xFFFF;
        drv.registered = 1;
        /* the visible screen plus the VGA 4-plane area the mini-VDD sets
         * up after it: the driver puts its off-screen areas after this */
        r->eax = plane_area(r);
        break;
    case 0x81:                      /* VDD_DRIVER_UNREGISTER */
        c.eax = r->eax;
        mini_call(MV_DISPLAY_DRIVER_DISABLING, &c, 0);
        drv.registered = 0;
        break;
    case 0x82:                      /* VDD_SAVE_DRIVER_STATE */
        mini_call(MV_SAVE_REGISTERS, &c, 0);
        break;
    case 0x83: {                    /* VDD_REGISTER_DISPLAY_DRIVER_INFO */
        c.eax = r->eax;
        c.ecx = r->ecx;
        c.edx = r->edx;
        c.esi = r->esi;
        c.edi = r->edi;
        c.ebp = (u32)&r->edi;
        u32 fl;
        u32 arg = r->edi;
        int old = registering;
        registering = !(r->eflags & EFL_VM) && dpmi_video_client();
        int called = mini_call(MV_REGISTER_DISPLAY_DRIVER, &c, &fl);
        registering = old;
        if (called) {
            r->eflags = (r->eflags & ~EFL_CF) | (fl & EFL_CF);
            dpmi_video_reply(r, arg);
            if (!(r->eflags & EFL_CF) && r->edi) {
                r->edi = dpmi_video_ldt(r->edi, r->edx);
                if (!r->edi)
                    r->eflags |= EFL_CF;
            }
        }
        if (vmm_trace)
            kprintf("vdd: client after 83: eax=%x ebx=%x ecx=%x edx=%x esi=%x edi=%x\n", r->eax, r->ebx, r->ecx, r->edx, r->esi, r->edi);
        break;
    }
    case 0x85: case 0x8085: {       /* VDD_GET_DISPLAY_CONFIG, _CONFIG2: ES:DI, ECX */
        /* Our only display is in the system VM. */
        u32 n = displayinfo_bytes(r->ecx);
        r->eax = 0xFFFFFFFFu;
        r->eflags &= ~EFL_CF;
        if (r->ebx != vms[0].id || !n)
            break;
        void *buf = dpmi_pm_output(r, n);
        if (!buf)
            break;
        fill_displayinfo(buf, n, (u16)r->ecx, fn == 0x8085);
        r->eax = 0;
        break;
    }
    case 0x86:                      /* VDD_PRE_MODE_CHANGE */
        vflat_invalidate();
        vbank_stand_in(vbank.away);
        mini_call(MV_PRE_CRTC_MODE_CHANGE, &c, 0);
        break;
    case 0x87:                      /* VDD_POST_MODE_CHANGE */
        mini_call(MV_POST_CRTC_MODE_CHANGE, &c, 0);
        break;
    case 0x89:                      /* VDD_SET_BUSY_FLAG_ADDR */
        drv.busy_addr = r->edx;
        break;
    case 0x84: case 0x88:
        break;
    case 0x8D:                      /* Windows 98: a count, see vdd.md */
        r->eax = 1;
        break;
    default:
        kprintf("vdd: PM API function %x not supported\n", fn);
        break;
    }
}

/* ----------------------------------------------------------------- setup */

/* VDD_EnableDevice (17h), a C call: (devnode, mask) -> the mask for the
 * display devnode. Windows 98 SE returned FFh for (display node, FFh) on
 * every call the ATI mini-VDD made (vdd.md, "VDD_EnableDevice"). Another
 * devnode gets 0 (our choice). */
static u32 c_enable_device(u32 devnode, u32 mask)
{
    char name[16];
    return devnode && devnode == configmg_display_node(name, sizeof name) ? mask : 0;
}

struct ddb vdd_ddb = { .req_device = 0x0A, .name = "VDD     " };
static u32 vdd_tab[0x18];

INIT void vdd_services(void)
{
    static const struct builtin_svc s[] = {
        { 0x00, svc_version_4 },
        { 0x01, svc_ok }, { 0x03, svc_ok }, { 0x04, svc_ok }, { 0x06, svc_ok },
        { 0x0E, s_mini_table },
        { 0x0F, s_virtual_port },
        { 0x10, s_vm_info },
        { 0x11, s_special_ids },
        { 0x12, svc_ok },           /* a selector of the driver's: EAX */
        { 0x13, s_takeover_port },
        { 0x14, s_get_displayinfo },
        { 0x15, s_physical_io },
        { 0x16, svc_ok },
    };
    VMM_BUILTIN(&vdd_ddb, vdd_tab, s);
    vdd_handler = vmm_thunk(0x0AFFFE, vdd_handler_run);
    vdd_ddb.pm_api = 1;             /* served by vdd_pm_api, not VxD code */
    vdd_tab[0x17] = (u32)c_enable_device;
}

/* after the VxDs' Device_Init: what the mini-VDD gave us */
INIT void vdd_report(void)
{
    if (!mini_seen)
        return;
    u32 n = 0;
    for (u32 i = 0; i < NMINI; i++)
        if (mini[i])
            n++;
    kprintf("vdd: mini-VDD registered %u of %u functions\n", n, NMINI);
    struct cregs c = { 0 };
    if (mini_call(MV_GET_CHIP_ID, &c, 0)) {
        chip_id = c.eax;
        kprintf("vdd: chip id %x\n", c.eax);
    }
    memset(&c, 0, sizeof c);
    u32 fl;
    if (mini_call(MV_GET_TOTAL_VRAM_SIZE, &c, &fl) && (fl & EFL_CF)) {
        /* ATIR3.VXD answers with ECX = 0 this early; only VFlatD on a
         * Cirrus chip uses the size (docs/cleanroom/vdd.md) */
        video_bytes = c.ecx;
        if (c.ecx)
            kprintf("vdd: video memory %u KiB\n", c.ecx >> 10);
        else
            kprintf("vdd: the mini-VDD does not know its video memory yet\n");
    }
}

/* a GD5429, whose banks we switch ourselves */
static int vflat_gd5429(void)
{
    if (chip_id != 0x40 || !video_bytes)
        return 0;
    u8 idx = inb(0x3d4);
    outb(0x3d4, 0x27);
    u8 id = inb(0x3d5);
    outb(0x3d4, idx);
    return (id & 0xfc) == 0x9c;
}

/* the device is there for every display driver, as on Windows 98 */
int vflat_available(void)
{
    return dpmi_video_client();
}

#define VFLAT_MAX 512u                  /* pages: a GD5429 has 2 MiB at most */

/* a range of pages of the desktop's, and a selector for it */
static u32 vflat_range(u32 pages, u16 *sel)
{
    u32 base = dpmi_video_reserve(pages);
    if (base && !(*sel = dpmi_vxd_ldt_alloc(seg_desc(base, pages - 1, 0xf2, 0xc), 1, 0))) {
        dpmi_unmap_shared(base);
        base = 0;
    }
    return base;
}

static void vbank_reset(void)
{
    if (vbank.base) {
        vbank_stand_in(0);
        dpmi_unmap_shared(vbank.base);
        dpmi_ldt_free(vbank.sel);
        vbank.base = vbank.size = vbank.steps = 0;
    }
}

/* A range of bytes behind a window of win bytes at phys, which CX bytes of
 * 32-bit code at ES:DI switch to bank EAX */
static int vflat_banked(struct regs *r, u32 bytes, u32 win, u32 phys)
{
    u32 pages = PAGES(bytes), len = (u16)r->ecx;
    u32 src = dpmi_sel_base((u16)r->es) + (dpmi_ss_big((u16)r->es) ? r->edi : (u16)r->edi);
    if (!pages || bytes > 0x1000000 || !win || (win & 4095) || win > 0x10000 || (win & (win - 1)) || (phys & 4095) ||
        !len || len > VBANK_CODE || mm_lin2phys(src) == 0xFFFFFFFFu || mm_lin2phys(src + len - 1) == 0xFFFFFFFFu)
        return 0;
    pages = (pages + (win >> 12) - 1) & ~((win >> 12) - 1);
    if (vbank.base && vbank.size != pages << 12)
        vbank_reset();
    if (!vbank.ram) {
        u32 ram = mm_reserve(VBANK_COPIES);
        for (u32 i = 0; i < VBANK_COPIES; i++)
            if (!ram || !mm_page_in(ram + i * 4096)) {
                while (ram && i--)
                    mm_page_out(ram + i * 4096);
                return 0;
            }
        vbank.ram = ram;
    }
    if (!vbank.base) {
        u32 base = vflat_range(pages, &vbank.sel);
        if (!base)
            return 0;
        for (u32 i = 0; i < pages; i++)
            if (!mm_ptes(base + i * 4096)) {
                dpmi_unmap_shared(base);
                dpmi_ldt_free(vbank.sel);
                return 0;
            }
        vbank.base = base;
        vbank.size = pages << 12;
        kprintf("vdd: VFlatD %u KiB at %x, a window of %u KiB at %x\n", pages * 4, base, win >> 10, phys);
    }
    vbank_stand_in(vbank.away);
    memcpy(vbank.code, (const void *)src, len);
    vbank.code[len] = 0xC3;
    vbank.bytes = win;
    vbank.phys = phys;
    return 1;
}

void vflat_reset(void)
{
    if (vflat.base) {
        dpmi_unmap_shared(vflat.base);
        dpmi_ldt_free(vflat.sel);
        memset(&vflat, 0, sizeof vflat);
        sched_hint.bank.base = 0;
    }
    vbank_reset();
}

void vflat_api(struct regs *r)
{
    if (!dpmi_video_client()) {
        r->eflags |= EFL_CF;
        r->eax = 0;
        return;
    }
    u32 pages = (u16)r->eax;
    if (vmm_trace)
        kprintf("vdd: VFlatD fn=%x eax=%x ebx=%x cx=%x esi=%x\n", (u16)r->edx, r->eax, r->ebx, (u16)r->ecx, r->esi);
    r->eflags &= ~EFL_CF;
    switch ((u16)r->edx) {
    case 0:                         /* Query: CIRRUSMM.DLL uses EDX for fpPrimary */
        r->eax = vflat_gd5429() ? 0x200 : 0x400;
        r->ebx = vbank.base ? vbank.sel : vflat.sel;
        r->ecx = vbank.base ? vbank.size : vflat.size;
        r->edx = vbank.base ? vbank.base : vflat.base;
        return;
    case 1:                         /* Get_Video_Base: AX is a page count */
        if (!pages || pages > VFLAT_MAX || pages > video_bytes / 4096 || !vflat_gd5429())
            break;
        if (!vflat.base) {
            u32 base = vflat_range(pages, &vflat.sel);
            if (!base)
                break;
            if (!vflat_begin(base, pages)) {
                dpmi_unmap_shared(base);
                dpmi_ldt_free(vflat.sel);
                vflat.sel = 0;
                break;
            }
            kprintf("vdd: GD5429 VFlatD %u KiB at %x\n", pages * 4, base);
        }
        if (vflat.size != pages << 12)
            break;
        r->eax = vflat.sel;
        r->edx = vflat.base;
        return;
    case 3:                         /* Create_Virtual_Frame_Buffer */
        if (!vflat_banked(r, r->eax, r->ebx, r->esi))
            break;
        r->eax = vbank.sel;
        r->edx = vbank.base;
        return;
    case 2:
        vflat_reset();
        return;
    case 5:                         /* Begin/End_Linear_Access: always available */
    case 6:
        if (vflat.base || vbank.base)
            return;
        break;
    }
    r->eax = 0;
    r->eflags |= EFL_CF;
}

/* the range is in VFlatD's */
int vflat_has(u32 lin, u32 bytes)
{
    u32 base = vbank.base ? vbank.base : vflat.base, size = vbank.base ? vbank.size : vflat.size;
    return base && lin >= base && bytes <= size && lin - base <= size - bytes;
}

void vflat_fence(u32 page)
{
    vflat_stand_in(page);
    vbank_stand_in(page);
}

int vflat_fault(uptr lin)
{
    return vflat.base && dpmi_video_client() && vflat_map(lin);
}

int vbank_fault(uptr lin, struct regs *r)
{
    return vbank.base && dpmi_video_client() && vbank_map(lin, r);
}

/* The end of an instruction that needed copies. 1: nobody else waits for it */
int vbank_trap(struct regs *r)
{
    u32 d6;
    if (!vbank.steps && !vbank.ncopies)
        return 0;
    __asm__ volatile("mov %%dr6, %0" : "=r"(d6));
    if (!(d6 & 0x4000) || !vbank_step(r))
        return 0;
    __asm__ volatile("mov %0, %%dr6" :: "r"(d6 & ~0x4000u));
    return !(d6 & 0xF);             /* a watchpoint too: it goes on */
}
