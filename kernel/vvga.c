/* SPDX-License-Identifier: GPL-2.0-or-later
 * Graphics in a DOS window: a virtual VGA for the VMs the GUI runs in
 * windows, as the 9x VDD lets a windowed DOS box keep running in the
 * standard VGA graphics modes. docs/DOSGFX.md describes the design.
 *
 * A windowed VM never touches the real display. When it sets one of the
 * modes below with INT 10h AH=00h, the kernel sets the mode itself, in the
 * VM's own copy of the VGA (struct vvga): registers, DAC and 256 KiB of
 * video memory. Other graphics modes (VESA, mode 0Fh, chip modes) still
 * make the VM wait until the GUI puts it full screen (vm_int10).
 *
 *   04h, 05h  320x200, 4 colours (CGA)  B8000h, the VM's text shadow pages
 *   06h       640x200, 2 colours (CGA)  B8000h
 *   0Dh, 0Eh  320x200, 640x200, 16 colours (planar)
 *   10h       640x350, 16 colours (planar)
 *   11h, 12h  640x480, 2 and 16 colours (planar)
 *   13h       320x200, 256 colours (chain-4); unchained ("mode X") too
 *
 * Video memory. Chain-4 (mode 13h) is linear: the 16 pages at A0000h are
 * mapped straight to the VM's frames and run at full speed; the window
 * learns about changes from the pages' dirty bits. The planar modes go
 * through the VGA's write and read logic (map mask, set/reset, logical
 * function, bit mask, latches, read map, colour compare), so their pages
 * are not present: each access faults and vvga_fault decodes and runs the
 * instruction against the planes (MOV, MOVS/STOS/LODS with REP, the ALU
 * group, XCHG, TEST, INC/DEC, NOT/NEG, MOVZX/MOVSX). An instruction it does
 * not know makes the VM wait for full screen, as a mode it does not know.
 * Turning chain-4 off or on (sequencer register 4) moves the memory
 * between the two layouts the way the VGA addresses it.
 *
 * Ports 3C0h-3CFh and 3DAh of a windowed VM come here (vm.c traps them);
 * the CRTC stays in struct vm, as for the text modes.
 *
 * The BIOS. A windowed VM's video BIOS would program the real card, so
 * while the virtual VGA is in a graphics mode the kernel answers the INT
 * 10h functions programs use in graphics modes (vvga_int10): cursor, page,
 * scroll, characters (with the fonts the VM's INT 43h and 1Fh point to),
 * pixels, teletype, palette and DAC, mode query, write string. The rest
 * (font information, display combination, VBE information) only reads
 * and still goes to the BIOS.
 *
 * The window (DOSPRMPT) reads the picture with INT 2Fh AX=D90Eh: the DAC
 * and one byte per pixel (a DAC index, after the attribute controller),
 * in the size the CRTC shows (vvga_frame).
 *
 * Full screen and back. When the VM gets the screen (set_focus), the GUI
 * has set the same mode with the BIOS (USER32, display_poll); the kernel
 * then loads the video memory, the DAC and every register the program
 * changed from the BIOS defaults (vvga_to_hw). When it leaves the screen
 * in one of the modes above, the kernel reads it all back from the card
 * (vvga_capture), so Alt+Enter works both ways. */
#include "kernel.h"
#include "bootinfo.h"


enum { K_LIN = 1, K_X, K_P16, K_CGA2, K_CGA1 };    /* how the memory is laid out */
enum { D_CGA, D_EGA, D_VGA };

struct vmode {
    u8 mode, kind, cols, rows, ch, misc, dac;
    u16 w, h, page;
    const u8 *seq, *crtc, *att, *gc;    /* seq 1-4, crtc 0-18h, att 0-13h, gc 0-8 */
};

/* the IBM VGA's register values for these modes */
static const u8 seq_04[4] = { 0x09, 0x03, 0x00, 0x02 };
static const u8 seq_06[4] = { 0x01, 0x01, 0x00, 0x06 };
static const u8 seq_0d[4] = { 0x09, 0x0F, 0x00, 0x06 };
static const u8 seq_0e[4] = { 0x01, 0x0F, 0x00, 0x06 };
static const u8 seq_13[4] = { 0x01, 0x0F, 0x00, 0x0E };
static const u8 crtc_04[25] = {
    0x2D, 0x27, 0x28, 0x90, 0x2B, 0x80, 0xBF, 0x1F, 0x00, 0xC1, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x9C, 0x8E, 0x8F, 0x14, 0x00, 0x96, 0xB9, 0xA2, 0xFF };
static const u8 crtc_06[25] = {
    0x5F, 0x4F, 0x50, 0x82, 0x54, 0x80, 0xBF, 0x1F, 0x00, 0xC1, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x9C, 0x8E, 0x8F, 0x28, 0x00, 0x96, 0xB9, 0xC2, 0xFF };
static const u8 crtc_0d[25] = {
    0x2D, 0x27, 0x28, 0x90, 0x2B, 0x80, 0xBF, 0x1F, 0x00, 0xC0, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x9C, 0x8E, 0x8F, 0x14, 0x00, 0x96, 0xB9, 0xE3, 0xFF };
static const u8 crtc_0e[25] = {
    0x5F, 0x4F, 0x50, 0x82, 0x54, 0x80, 0xBF, 0x1F, 0x00, 0xC0, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x9C, 0x8E, 0x8F, 0x28, 0x00, 0x96, 0xB9, 0xE3, 0xFF };
static const u8 crtc_10[25] = {
    0x5F, 0x4F, 0x50, 0x82, 0x54, 0x80, 0xBF, 0x1F, 0x00, 0x40, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x83, 0x85, 0x5D, 0x28, 0x0F, 0x63, 0xBA, 0xE3, 0xFF };
static const u8 crtc_12[25] = {
    0x5F, 0x4F, 0x50, 0x82, 0x54, 0x80, 0x0B, 0x3E, 0x00, 0x40, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0xEA, 0x8C, 0xDF, 0x28, 0x00, 0xE7, 0x04, 0xE3, 0xFF };
static const u8 crtc_13[25] = {
    0x5F, 0x4F, 0x50, 0x82, 0x54, 0x80, 0xBF, 0x1F, 0x00, 0x41, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x9C, 0x8E, 0x8F, 0x28, 0x40, 0x96, 0xB9, 0xA3, 0xFF };
static const u8 att_04[20] = { 0x00, 0x13, 0x15, 0x17, 0x02, 0x04, 0x06, 0x07, 0x10, 0x11,
                               0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x01, 0x00, 0x03, 0x00 };
static const u8 att_06[20] = { 0x00, 0x17, 0x17, 0x17, 0x17, 0x17, 0x17, 0x17, 0x17, 0x17,
                               0x17, 0x17, 0x17, 0x17, 0x17, 0x17, 0x01, 0x00, 0x01, 0x00 };
static const u8 att_0d[20] = { 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x10, 0x11,
                               0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x01, 0x00, 0x0F, 0x00 };
static const u8 att_10[20] = { 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x14, 0x07, 0x38, 0x39,
                               0x3A, 0x3B, 0x3C, 0x3D, 0x3E, 0x3F, 0x01, 0x00, 0x0F, 0x00 };
static const u8 att_11[20] = { 0x00, 0x3F, 0x00, 0x3F, 0x00, 0x3F, 0x00, 0x3F, 0x00, 0x3F,
                               0x00, 0x3F, 0x00, 0x3F, 0x00, 0x3F, 0x01, 0x00, 0x0F, 0x00 };
static const u8 att_13[20] = { 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09,
                               0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x41, 0x00, 0x0F, 0x00 };
static const u8 gc_04[9] = { 0x00, 0x00, 0x00, 0x00, 0x00, 0x30, 0x0F, 0x0F, 0xFF };
static const u8 gc_06[9] = { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0D, 0x0F, 0xFF };
static const u8 gc_0d[9] = { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x05, 0x0F, 0xFF };
static const u8 gc_13[9] = { 0x00, 0x00, 0x00, 0x00, 0x00, 0x40, 0x05, 0x0F, 0xFF };

static const struct vmode modes[] = {
    { 0x04, K_CGA2, 40, 25, 8, 0x63, D_CGA, 320, 200, 0x4000, seq_04, crtc_04, att_04, gc_04 },
    { 0x05, K_CGA2, 40, 25, 8, 0x63, D_CGA, 320, 200, 0x4000, seq_04, crtc_04, att_04, gc_04 },
    { 0x06, K_CGA1, 80, 25, 8, 0x63, D_CGA, 640, 200, 0x4000, seq_06, crtc_06, att_06, gc_06 },
    { 0x0D, K_P16, 40, 25, 8, 0x63, D_CGA, 320, 200, 0x2000, seq_0d, crtc_0d, att_0d, gc_0d },
    { 0x0E, K_P16, 80, 25, 8, 0x63, D_CGA, 640, 200, 0x4000, seq_0e, crtc_0e, att_0d, gc_0d },
    { 0x10, K_P16, 80, 25, 14, 0xA3, D_EGA, 640, 350, 0x8000, seq_0e, crtc_10, att_10, gc_0d },
    { 0x11, K_P16, 80, 30, 16, 0xE3, D_EGA, 640, 480, 0xA000, seq_0e, crtc_12, att_11, gc_0d },
    { 0x12, K_P16, 80, 30, 16, 0xE3, D_EGA, 640, 480, 0xA000, seq_0e, crtc_12, att_10, gc_0d },
    { 0x13, K_LIN, 40, 25, 8, 0x63, D_VGA, 320, 200, 0x0000, seq_13, crtc_13, att_13, gc_13 },
};

static const struct vmode *find_mode(u8 m)
{
    m &= 0x7F;
    for (u32 i = 0; i < sizeof modes / sizeof modes[0]; i++)
        if (modes[i].mode == m)
            return &modes[i];
    return NULL;
}

int vvga_mode_ok(u8 m) { return find_mode(m) != NULL; }

/* ---------------------------------------------------------- the DAC */

static void dac_default(struct vvga *g, int which)
{
    memset(g->dac, 0, sizeof g->dac);
    if (which == D_VGA) {
        static const u8 grey[16] = { 0, 5, 8, 11, 14, 17, 20, 24, 28, 32, 36, 40, 45, 50, 56, 63 };
        static const u8 lv[9][5] = {     /* the 24 hues at 3 intensities and 3 saturations */
            { 0, 16, 31, 47, 63 }, { 31, 39, 47, 55, 63 }, { 45, 49, 54, 58, 63 },
            { 0, 7, 14, 21, 28 }, { 14, 17, 21, 24, 28 }, { 20, 22, 24, 26, 28 },
            { 0, 4, 8, 12, 16 }, { 8, 10, 12, 14, 16 }, { 11, 12, 13, 15, 16 },
        };
        /* the hue circle in steps of a quarter: blue, magenta, red, yellow, green, cyan */
        static const u8 hue[24][3] = {
            { 0, 0, 4 }, { 1, 0, 4 }, { 2, 0, 4 }, { 3, 0, 4 }, { 4, 0, 4 }, { 4, 0, 3 },
            { 4, 0, 2 }, { 4, 0, 1 }, { 4, 0, 0 }, { 4, 1, 0 }, { 4, 2, 0 }, { 4, 3, 0 },
            { 4, 4, 0 }, { 3, 4, 0 }, { 2, 4, 0 }, { 1, 4, 0 }, { 0, 4, 0 }, { 0, 4, 1 },
            { 0, 4, 2 }, { 0, 4, 3 }, { 0, 4, 4 }, { 0, 3, 4 }, { 0, 2, 4 }, { 0, 1, 4 },
        };
        for (u32 i = 0; i < 16; i++) {
            u8 hi = (i & 8) ? 21 : 0;
            g->dac[i * 3] = (u8)(((i & 4) ? 42 : 0) + hi);
            g->dac[i * 3 + 1] = (u8)(i == 6 ? 21 : ((i & 2) ? 42 : 0) + hi);
            g->dac[i * 3 + 2] = (u8)(((i & 1) ? 42 : 0) + hi);
            g->dac[(16 + i) * 3] = g->dac[(16 + i) * 3 + 1] = g->dac[(16 + i) * 3 + 2] = grey[i];
        }
        for (u32 b = 0; b < 9; b++)
            for (u32 k = 0; k < 24; k++)
                for (u32 c = 0; c < 3; c++)
                    g->dac[(32 + b * 24 + k) * 3 + c] = lv[b][hue[k][c]];
        return;
    }
    for (u32 i = 0; i < 64; i++) {
        u8 r, gr, b;
        if (which == D_EGA) {       /* rgbRGB: 2/3 and 1/3 of each */
            r = (u8)(((i & 4) ? 42 : 0) + ((i & 0x20) ? 21 : 0));
            gr = (u8)(((i & 2) ? 42 : 0) + ((i & 0x10) ? 21 : 0));
            b = (u8)(((i & 1) ? 42 : 0) + ((i & 8) ? 21 : 0));
        } else {                    /* the 16 CGA colours, bit 4 the intensity */
            u8 hi = (i & 0x10) ? 21 : 0;
            r = (u8)(((i & 4) ? 42 : 0) + hi);
            gr = (u8)((i & 7) == 6 ? 21 + hi : ((i & 2) ? 42 : 0) + hi);
            b = (u8)(((i & 1) ? 42 : 0) + hi);
        }
        g->dac[i * 3] = r;
        g->dac[i * 3 + 1] = gr;
        g->dac[i * 3 + 2] = b;
    }
}

/* ---------------------------------------------------------- memory */

static u8 *plane(struct vvga *g, u32 p, u32 off)
{
    off &= 0xFFFF;
    return (u8 *)P2V(g->frame[p * 16 + (off >> 12)]) + (off & 0xFFF);
}

static u8 *lin8(struct vvga *g, u32 off) { return plane(g, 0, off); }

/* Byte i of the DAC a VGA BIOS loads for the text modes (the 64 EGA
 * colours, the rest black): what a windowed VM in a text mode reads from
 * port 3C9h. A program that saves the palette at its start and puts it
 * back when it ends (System Shock) must not save white. */
u8 vvga_text_dac(u32 i)
{
    u32 n = i / 3, c = i % 3;
    if (n >= 64)
        return 0;
    u32 lo = c == 0 ? 4 : c == 1 ? 2 : 1, hi = lo << 3;
    return (u8)(((n & lo) ? 42 : 0) + ((n & hi) ? 21 : 0));
}

static struct vvga *get(struct vm *v)
{
    if (v->vga)
        return v->vga;
    struct vvga *g = heap_alloc(sizeof *g, 1);
    if (!g)
        return NULL;
    u32 n = 0;
    while (n < 64 && (g->frame[n] = frame_alloc()))
        n++;
    if (n < 64) {
        while (n)
            frame_free(g->frame[--n]);
        heap_free(g);
        return NULL;
    }
    v->vga = g;
    return g;
}

void vvga_free(struct vm *v)
{
    struct vvga *g = v->vga;
    if (!g)
        return;
    for (u32 i = 0; i < 64; i++)
        frame_free(g->frame[i]);
    for (u32 i = 0; i < 16; i++)
        if (g->kframe[i])
            frame_free(g->kframe[i]);
    heap_free(g);
    v->vga = NULL;
}

int vvga_on(struct vm *v) { return v->vga && v->vga->on; }

static void kflush(struct vm *v, struct vvga *g);

/* A0000h-AFFFFh of a windowed VM: its frames (chain-4), not present
 * (planar: every access is emulated) or the scratch page (CGA, text) */
void vvga_map(struct vm *v, u32 scratch)
{
    struct vvga *g = v->vga;
    if (g)
        kflush(v, g);
    u32 *pt = P2V(v->pt);
    for (u32 i = 0; i < 16; i++) {
        u32 e = scratch | 7;
        if (g && g->on && g->kind == K_LIN)
            e = g->frame[i] | 7;
        else if (g && g->on && (g->kind == K_X || g->kind == K_P16))
            e = 0;
        pt[(0xA0000 >> 12) + i] = e;
    }
    if (v == vm_cur)
        mm_set_vm_pt(v->pt);
}

/* chain-4 on or off: plane p, offset k <-> linear 4k + p */
static void relayout(struct vm *v, struct vvga *g, int chain4)
{
    if (chain4 && g->kind == K_X) {
        for (s32 k = 0x3FFF; k >= 0; k--) {
            u8 b[4];
            for (u32 p = 0; p < 4; p++)
                b[p] = *plane(g, p, (u32)k);
            for (u32 p = 0; p < 4; p++)
                *lin8(g, (u32)k * 4 + p) = b[p];
        }
        g->kind = K_LIN;
    } else if (!chain4 && g->kind == K_LIN) {
        for (u32 p = 1; p < 4; p++)
            for (u32 k = 0; k < 0x4000; k++)
                *plane(g, p, k) = *lin8(g, k * 4 + p);
        for (u32 k = 0; k < 0x4000; k++)
            *plane(g, 0, k) = *lin8(g, k * 4);
        for (u32 p = 0; p < 4; p++)      /* the rest of each plane: what was above 64 KiB / 4 */
            for (u32 k = 0x4000; k < 0x10000; k++)
                *plane(g, p, k) = 0;
        g->kind = K_X;
    } else {
        return;
    }
    g->dirty = 1;
    vvga_map(v, vm_scratch());
}

/* ---------------------------------------------------------- the VGA's logic */

static u8 ror8(u8 x, u32 n) { n &= 7; return n ? (u8)((x >> n) | (x << (8 - n))) : x; }

static u8 logic(struct vvga *g, u8 d, u8 latch)
{
    switch ((g->gc[3] >> 3) & 3) {
    case 1: return d & latch;
    case 2: return d | latch;
    case 3: return d ^ latch;
    }
    return d;
}

static u8 vga_rd(struct vvga *g, u32 off)
{
    for (u32 p = 0; p < 4; p++)
        g->latch[p] = *plane(g, p, off);
    if (!(g->gc[5] & 8))
        return g->latch[g->gc[4] & 3];
    u8 r = 0xFF;                    /* colour compare */
    for (u32 p = 0; p < 4; p++)
        if (g->gc[7] >> p & 1)
            r &= (u8)~(g->latch[p] ^ ((g->gc[2] >> p & 1) ? 0xFF : 0));
    return r;
}

static void vga_wr(struct vvga *g, u32 off, u8 val)
{
    u8 mm = g->seq[2] & 0xF, bm = g->gc[8];
    u8 rot = ror8(val, g->gc[3]);
    for (u32 p = 0; p < 4; p++) {
        if (!(mm >> p & 1))
            continue;
        u8 l = g->latch[p], d, sr = (g->gc[0] >> p & 1) ? 0xFF : 0;
        switch (g->gc[5] & 3) {
        case 0:
            d = logic(g, (g->gc[1] >> p & 1) ? sr : rot, l);
            d = (u8)((d & bm) | (l & ~bm));
            break;
        case 1:
            d = l;
            break;
        case 2:
            d = logic(g, (val >> p & 1) ? 0xFF : 0, l);
            d = (u8)((d & bm) | (l & ~bm));
            break;
        default: {
            u8 m = rot & bm;
            d = logic(g, sr, l);
            d = (u8)((d & m) | (l & ~m));
            break;
        }
        }
        *plane(g, p, off) = d;
    }
    g->dirty = 1;
}

/* a byte of the current VM's memory, through the VGA where it is planar */
static int is_vga(struct vvga *g, uptr a)
{
    return a >= 0xA0000 && a < 0xB0000 && (g->kind == K_P16 || g->kind == K_X);
}

static u8 rd8(struct vvga *g, uptr a)
{
    return is_vga(g, a) ? vga_rd(g, a & 0xFFFF) : peek8(a);
}

static void wr8(struct vvga *g, uptr a, u8 x)
{
    if (is_vga(g, a))
        vga_wr(g, a & 0xFFFF, x);
    else
        poke8(a, x);
}

static u32 rdn(struct vvga *g, uptr a, int n)
{
    u32 x = 0;
    for (int i = 0; i < n; i++)
        x |= (u32)rd8(g, a + (u32)i) << (8 * i);
    return x;
}

static void wrn(struct vvga *g, uptr a, u32 x, int n)
{
    for (int i = 0; i < n; i++)
        wr8(g, a + (u32)i, (u8)(x >> (8 * i)));
}

/* ---------------------------------------------------------- the kernel's own accesses */

/* Planar video memory is not present, and the emulator below runs only
 * the VM's instructions. Kernel code that serves the VM reaches the same
 * memory through the VM's pointers: a file read with its buffer at
 * A000:0 is a plain copy in kfs.c. Such a page fault gets a page of
 * ordinary memory for a while, filled with what a read would see (for a
 * write: the first plane the map mask selects). It is mapped for the
 * kernel only, so the VM's next access faults; then, or when anything
 * else looks at the virtual VGA, the bytes the kernel changed go through
 * the VGA's write logic and the page is gone again (kflush). */
int vvga_kfault(uptr cr2, u32 err)
{
    struct vm *v = vm_cur;
    struct vvga *g = v ? v->vga : NULL;
    if (!g || !g->on || v == vm_focus || cr2 < 0xA0000 || cr2 >= 0xB0000 || (err & 1) ||
        (g->kind != K_P16 && g->kind != K_X))
        return 0;
    u32 i = (cr2 - 0xA0000) >> 12, p = g->gc[4] & 3, mm = g->seq[2] & 0xF;
    if (g->kmask >> i & 1)
        return 0;
    if (!g->kframe[i] && !(g->kframe[i] = frame_alloc()))
        return 0;
    if ((err & 2) && mm)
        for (p = 0; !(mm >> p & 1); p++)
            ;
    memcpy(P2V(g->kframe[i]), plane(g, p, i << 12), 4096);
    g->kplane[i] = (u8)p;
    g->kmask |= (u16)(1u << i);
    ((u32 *)P2V(v->pt))[(0xA0000 >> 12) + i] = g->kframe[i] | 3;
    mm_set_vm_pt(v->pt);
    return 1;
}

/* Does lin..lin+n of the current VM reach its planar video memory? Then a
 * copy into it by the kernel (a file read) must go through vvga_kwrite:
 * the page vvga_kfault lends has one plane's bytes only, and a byte the
 * file gives that equals that plane would never reach the other planes. */
int vvga_planar(uptr lin, u32 n)
{
    struct vm *v = vm_cur;
    struct vvga *g = v ? v->vga : NULL;
    return g && g->on && v != vm_focus && (g->kind == K_P16 || g->kind == K_X) &&
           lin < 0xB0000 && lin + n > 0xA0000;
}

/* the kernel's copy of n bytes to lin, a byte at a time through the VGA's
 * write logic where it lands in A0000h-AFFFFh, as the CPU's REP MOVSB */
void vvga_kwrite(uptr lin, const u8 *src, u32 n)
{
    struct vm *v = vm_cur;
    struct vvga *g = v->vga;
    kflush(v, g);
    for (u32 i = 0; i < n; i++, lin++) {
        if (lin >= 0xA0000 && lin < 0xB0000)
            vga_wr(g, (u32)(lin - 0xA0000), src[i]);
        else
            *(u8 *)lin = src[i];
    }
    g->dirty = 1;
}

static void kflush(struct vm *v, struct vvga *g)
{
    if (!g->kmask)
        return;
    u32 *pt = P2V(v->pt);
    for (u32 i = 0; i < 16; i++) {
        if (!(g->kmask >> i & 1))
            continue;
        const u8 *b = P2V(g->kframe[i]), *was = plane(g, g->kplane[i], i << 12);
        if (g->kind == K_P16 || g->kind == K_X)
            for (u32 k = 0; k < 4096; k++)
                if (b[k] != was[k])
                    vga_wr(g, (i << 12) + k, b[k]);
        pt[(0xA0000 >> 12) + i] = 0;
    }
    g->kmask = 0;
    if (v == vm_cur)
        mm_set_vm_pt(v->pt);
}

/* ---------------------------------------------------------- the instruction emulator */

#define FL_ARITH 0x8D5u             /* CF PF AF ZF SF OF */

static u32 host_flags(void)
{
    u32 f;
    __asm__ volatile("pushf\n\tpop %0" : "=r"(f));
    return f;
}

/* op: 0 add 1 or 2 adc 3 sbb 4 and 5 sub 6 xor 7 cmp 8 test 9 inc 10 dec 11 not 12 neg */
#define BIN(insn) __asm__ volatile("push %1\n\tpopf\n\t" insn " %2, %0\n\tpushf\n\tpop %1" : "+q"(a), "+r"(f) : "q"(b) : "cc")
#define UN(insn) __asm__ volatile("push %1\n\tpopf\n\t" insn " %0\n\tpushf\n\tpop %1" : "+q"(a), "+r"(f) : : "cc")
#define ALU_FN(name, T) \
static T name(int op, T a, T b, u32 *fl) \
{ \
    u32 f = (host_flags() & ~FL_ARITH) | (*fl & FL_ARITH); \
    switch (op) { \
    case 0: BIN("add"); break; case 1: BIN("or"); break; case 2: BIN("adc"); break; \
    case 3: BIN("sbb"); break; case 4: BIN("and"); break; case 5: BIN("sub"); break; \
    case 6: BIN("xor"); break; case 7: BIN("cmp"); break; case 8: BIN("test"); break; \
    case 9: UN("inc"); break; case 10: UN("dec"); break; case 11: UN("not"); break; \
    default: UN("neg"); break; \
    } \
    *fl = (*fl & ~FL_ARITH) | (f & FL_ARITH); \
    return a; \
}
ALU_FN(alu8, u8)
ALU_FN(alu16, u16)
ALU_FN(alu32, u32)

static u32 alu(int op, u32 a, u32 b, int n, u32 *fl)
{
    if (n == 1) return alu8(op, (u8)a, (u8)b, fl);
    if (n == 2) return alu16(op, (u16)a, (u16)b, fl);
    return alu32(op, a, b, fl);
}

static u32 *reg32(struct regs *r, u32 n)
{
    switch (n & 7) {
    case 0: return &r->eax;
    case 1: return &r->ecx;
    case 2: return &r->edx;
    case 3: return &r->ebx;
    case 4: return &r->esp;
    case 5: return &r->ebp;
    case 6: return &r->esi;
    }
    return &r->edi;
}

static u32 get_reg(struct regs *r, u32 n, int size)
{
    if (size == 1)
        return n < 4 ? *reg32(r, n) & 0xFF : (*reg32(r, n - 4) >> 8) & 0xFF;
    return size == 2 ? *reg32(r, n) & 0xFFFF : *reg32(r, n);
}

static void set_reg(struct regs *r, u32 n, u32 x, int size)
{
    if (size == 1) {
        u32 *p = reg32(r, n & 3);
        *p = n < 4 ? (*p & ~0xFFu) | (x & 0xFF) : (*p & ~0xFF00u) | ((x & 0xFF) << 8);
    } else if (size == 2) {
        SET16(*reg32(r, n), x);
    } else {
        *reg32(r, n) = x;
    }
}

struct dec {
    struct regs *r;
    uptr ip;                        /* linear CS:IP */
    u32 len;
    int seg;                        /* -1 or a segment override: 0 ES 1 CS 2 SS 3 DS 4 FS 5 GS */
    int o32, a32, rep;
};

static u8 fetch8(struct dec *d) { return peek8(d->ip + d->len++); }
static u32 fetchn(struct dec *d, int n)
{
    u32 x = 0;
    for (int i = 0; i < n; i++)
        x |= (u32)fetch8(d) << (8 * i);
    return x;
}

static u32 seg_base(struct dec *d, int def)
{
    int s = d->seg >= 0 ? d->seg : def;
    struct regs *r = d->r;
    switch (s) {
    case 0: return r->v86_es << 4;
    case 1: return r->cs << 4;
    case 2: return r->ss << 4;
    case 4: return r->v86_fs << 4;
    case 5: return r->v86_gs << 4;
    }
    return r->v86_ds << 4;
}

/* ModR/M: the register field and the memory operand's linear address;
 * 0 if the operand is a register (*rm set), or lies past 64 KiB of its
 * segment (32-bit addressing): the CPU faults on that in V86 mode, and
 * the emulator must not reach memory the VM's own code cannot */
static int modrm(struct dec *d, u32 *regf, uptr *addr, u32 *rm)
{
    u8 m = fetch8(d);
    u32 mod = m >> 6, r_m = m & 7;
    struct regs *r = d->r;
    *regf = (m >> 3) & 7;
    *rm = r_m;
    if (mod == 3)
        return 0;
    u32 ea = 0;
    int def = 3;
    if (!d->a32) {
        static const u8 base[8] = { 3, 3, 5, 5, 6, 7, 5, 3 }, index[8] = { 6, 7, 6, 7, 8, 8, 8, 8 };
        if (mod == 0 && r_m == 6) {
            ea = fetchn(d, 2);
        } else {
            ea = *reg32(r, base[r_m]) & 0xFFFF;
            if (r_m >= 4 && r_m <= 5)
                ea = *reg32(r, r_m == 4 ? 6 : 7) & 0xFFFF;
            else if (index[r_m] < 8)
                ea += *reg32(r, index[r_m]) & 0xFFFF;
            if (r_m == 2 || r_m == 3 || r_m == 6)
                def = 2;
            if (mod == 1)
                ea += (u32)(s32)(s8)fetch8(d);
            else if (mod == 2)
                ea += fetchn(d, 2);
        }
        ea &= 0xFFFF;
    } else {
        if (r_m == 4) {
            u8 sib = fetch8(d);
            u32 b = sib & 7, i = (sib >> 3) & 7;
            if (b == 5 && mod == 0)
                ea = fetchn(d, 4);
            else {
                ea = *reg32(r, b);
                if (b == 4 || b == 5)
                    def = 2;
            }
            if (i != 4)
                ea += *reg32(r, i) << (sib >> 6);
        } else if (r_m == 5 && mod == 0) {
            ea = fetchn(d, 4);
        } else {
            ea = *reg32(r, r_m);
            if (r_m == 5)
                def = 2;
        }
        if (mod == 1)
            ea += (u32)(s32)(s8)fetch8(d);
        else if (mod == 2)
            ea += fetchn(d, 4);
        if (ea > 0xFFFF)
            return 0;
    }
    *addr = seg_base(d, def) + ea;
    return 1;
}

static u32 *idx_reg(struct regs *r, int si) { return si ? &r->esi : &r->edi; }

static void idx_step(struct dec *d, int si, int n)
{
    u32 *p = idx_reg(d->r, si);
    s32 s = (d->r->eflags & 0x400) ? -n : n;
    if (d->a32)
        *p += (u32)s;
    else
        SET16(*p, *p + (u32)s);
}

static uptr idx_addr(struct dec *d, int si)
{
    u32 off = *idx_reg(d->r, si);
    if (!d->a32)
        off &= 0xFFFF;
    return si ? seg_base(d, 3) + off : (d->r->v86_es << 4) + off;
}

/* string instructions: 1 handled */
static int string_op(struct dec *d, struct vvga *g, u8 op)
{
    struct regs *r = d->r;
    int n = (op & 1) ? (d->o32 ? 4 : 2) : 1;
    u32 count = d->rep ? (d->a32 ? r->ecx : r->ecx & 0xFFFF) : 1;
    int uses_si = (op & 0xFE) != 0xAA, uses_di = (op & 0xFE) != 0xAC;
    for (; count; count--) {
        /* 32-bit addressing stays inside the segment's 64 KiB, as on the CPU */
        if (d->a32 && ((uses_si && r->esi > 0xFFFF) || (uses_di && r->edi > 0xFFFF))) {
            if (d->rep)
                r->ecx = count;
            return 0;
        }
        switch (op & 0xFE) {
        case 0xA4:                  /* MOVS */
            wrn(g, idx_addr(d, 0), rdn(g, idx_addr(d, 1), n), n);
            idx_step(d, 1, n);
            idx_step(d, 0, n);
            break;
        case 0xAA:                  /* STOS */
            wrn(g, idx_addr(d, 0), get_reg(r, 0, n), n);
            idx_step(d, 0, n);
            break;
        case 0xAC:                  /* LODS */
            set_reg(r, 0, rdn(g, idx_addr(d, 1), n), n);
            idx_step(d, 1, n);
            break;
        default:
            return 0;
        }
    }
    if (d->rep) {
        if (d->a32) r->ecx = 0;
        else SET16(r->ecx, 0);
    }
    return 1;
}

static u32 unknown_logged;

/* The same fault of a DPMI client of a windowed VM. Planar memory drawn
 * from protected mode is not emulated: the VM waits for the full screen,
 * where the instruction runs again on the real VGA (DOS/4GW games that
 * set mode 13h and unchain it, as Doom does). 1 if it was such a fault. */
int vvga_pm_fault(struct regs *r, uptr cr2)
{
    struct vm *v = vm_cur;
    struct vvga *g = v->vga;
    if (!g || !g->on || v == vm_focus || cr2 < 0xA0000 || cr2 >= 0xB0000 ||
        (g->kind != K_P16 && g->kind != K_X))
        return 0;
    if (!v->wants_full)
        kprintf("vvga: VM %u draws planar video memory from protected mode, waits for full screen\n", v->id);
    v->wants_full = 1;
    wake_input_waiters();
    vm_yield(r);
    return 1;
}

/* A page fault of a windowed VM in planar video memory: run the
 * instruction against the virtual VGA. 1 handled (or the VM now waits for
 * the full screen), 0 not ours. */
int vvga_fault(struct regs *r, uptr cr2)
{
    struct vm *v = vm_cur;
    struct vvga *g = v->vga;
    if (!g || !g->on || v == vm_focus || cr2 < 0xA0000 || cr2 >= 0xB0000 ||
        (g->kind != K_P16 && g->kind != K_X))
        return 0;
    kflush(v, g);
    struct dec d = { r, ((uptr)r->cs << 4) + (r->eip & 0xFFFF), 0, -1, 0, 0, 0 };
    u8 op;
    for (;;) {
        op = fetch8(&d);
        if (op == 0x26) d.seg = 0;
        else if (op == 0x2E) d.seg = 1;
        else if (op == 0x36) d.seg = 2;
        else if (op == 0x3E) d.seg = 3;
        else if (op == 0x64) d.seg = 4;
        else if (op == 0x65) d.seg = 5;
        else if (op == 0x66) d.o32 = 1;
        else if (op == 0x67) d.a32 = 1;
        else if (op == 0xF3 || op == 0xF2) d.rep = op;
        else if (op == 0xF0) ;
        else break;
        if (d.len > 14)
            goto unknown;
    }
    int wide = d.o32 ? 4 : 2, n = (op & 1) ? wide : 1;
    u32 reg, rm, x;
    uptr a;
    if (op < 0x40 && (op & 7) < 4) {            /* ADD .. CMP, r/m and reg */
        if (!modrm(&d, &reg, &a, &rm))
            goto unknown;
        int o = op >> 3;
        if (op & 2) {
            x = alu(o, get_reg(r, reg, n), rdn(g, a, n), n, &r->eflags);
            if (o != 7)
                set_reg(r, reg, x, n);
        } else {
            x = alu(o, rdn(g, a, n), get_reg(r, reg, n), n, &r->eflags);
            if (o != 7)
                wrn(g, a, x, n);
        }
    } else switch (op) {
    case 0x80: case 0x81: case 0x82: case 0x83: {
        if (!modrm(&d, &reg, &a, &rm))
            goto unknown;
        u32 imm = op == 0x81 ? fetchn(&d, n) : (u32)(s32)(s8)fetch8(&d);
        x = alu((int)reg, rdn(g, a, n), imm, n, &r->eflags);
        if (reg != 7)
            wrn(g, a, x, n);
        break;
    }
    case 0x84: case 0x85:
        if (!modrm(&d, &reg, &a, &rm))
            goto unknown;
        alu(8, rdn(g, a, n), get_reg(r, reg, n), n, &r->eflags);
        break;
    case 0x86: case 0x87:
        if (!modrm(&d, &reg, &a, &rm))
            goto unknown;
        x = rdn(g, a, n);
        wrn(g, a, get_reg(r, reg, n), n);
        set_reg(r, reg, x, n);
        break;
    case 0x88: case 0x89:
        if (!modrm(&d, &reg, &a, &rm))
            goto unknown;
        wrn(g, a, get_reg(r, reg, n), n);
        break;
    case 0x8A: case 0x8B:
        if (!modrm(&d, &reg, &a, &rm))
            goto unknown;
        set_reg(r, reg, rdn(g, a, n), n);
        break;
    case 0xA0: case 0xA1: case 0xA2: case 0xA3:
        x = fetchn(&d, d.a32 ? 4 : 2);
        if (x > 0xFFFF)
            goto unknown;
        a = seg_base(&d, 3) + x;
        if (op & 2)
            wrn(g, a, get_reg(r, 0, n), n);
        else
            set_reg(r, 0, rdn(g, a, n), n);
        break;
    case 0xA4: case 0xA5: case 0xAA: case 0xAB: case 0xAC: case 0xAD:
        if (!string_op(&d, g, op))
            goto unknown;
        break;
    case 0xC6: case 0xC7:
        if (!modrm(&d, &reg, &a, &rm) || reg)
            goto unknown;
        wrn(g, a, fetchn(&d, n), n);
        break;
    case 0xF6: case 0xF7:
        if (!modrm(&d, &reg, &a, &rm))
            goto unknown;
        if (reg == 0 || reg == 1)
            alu(8, rdn(g, a, n), fetchn(&d, n), n, &r->eflags);
        else if (reg == 2 || reg == 3)
            wrn(g, a, alu(reg == 2 ? 11 : 12, rdn(g, a, n), 0, n, &r->eflags), n);
        else
            goto unknown;
        break;
    case 0xFE: case 0xFF:
        if (!modrm(&d, &reg, &a, &rm) || reg > 1)
            goto unknown;
        wrn(g, a, alu(reg ? 10 : 9, rdn(g, a, n), 0, n, &r->eflags), n);
        break;
    case 0x0F: {
        u8 op2 = fetch8(&d);
        if (op2 != 0xB6 && op2 != 0xB7 && op2 != 0xBE && op2 != 0xBF)
            goto unknown;
        if (!modrm(&d, &reg, &a, &rm))
            goto unknown;
        int sn = (op2 & 1) ? 2 : 1;
        x = rdn(g, a, sn);
        if (op2 & 8)
            x = sn == 1 ? (u32)(s32)(s8)x : (u32)(s32)(s16)x;
        set_reg(r, reg, x, wide);
        break;
    }
    default:
        goto unknown;
    }
    r->eip = (r->eip & 0xFFFF0000u) | ((r->eip + d.len) & 0xFFFF);
    return 1;
unknown:
    if (unknown_logged < 16) {
        unknown_logged++;
        kprintf("vvga: VM %u: instruction %x %x %x at %x:%x on planar video memory, waits for full screen\n",
                v->id, peek8(d.ip), peek8(d.ip + 1), peek8(d.ip + 2), r->cs, r->eip);
    }
    v->wants_full = 1;
    wake_input_waiters();
    vm_yield(r);
    return 1;
}

/* ---------------------------------------------------------- ports */

u32 vvga_in(struct vm *v, u16 port)
{
    struct vvga *g = v->vga;
    if (!g)
        return 0xFF;
    switch (port) {
    case 0x3C0: return (u32)(g->att_idx | g->att_pas);
    case 0x3C1: return g->att_idx < 21 ? g->att[g->att_idx] : 0;
    case 0x3C2: return 0x10;
    case 0x3C4: return g->seq_idx;
    case 0x3C5: return g->seq_idx < 5 ? g->seq[g->seq_idx] : 0;
    case 0x3C6: return g->dac_mask;
    case 0x3C7: return g->dac_state;
    case 0x3C8: return g->dac_widx;
    case 0x3C9: {
        u8 x = g->dac[g->dac_ridx * 3u + g->dac_rsub];
        if (++g->dac_rsub == 3) {
            g->dac_rsub = 0;
            g->dac_ridx++;
        }
        return x;
    }
    case 0x3CA: return 0;
    case 0x3CC: return g->misc;
    case 0x3CE: return g->gc_idx;
    case 0x3CF: return g->gc_idx < 9 ? g->gc[g->gc_idx] : 0;
    }
    return 0xFF;
}

void vvga_out(struct vm *v, u16 port, u32 val, int size)
{
    struct vvga *g = v->vga;
    if (!g)
        return;
    kflush(v, g);
    if (size >= 2 && (port == 0x3C4 || port == 0x3CE)) {
        vvga_out(v, port, val & 0xFF, 1);
        vvga_out(v, (u16)(port + 1), (val >> 8) & 0xFF, 1);
        return;
    }
    u8 b = (u8)val;
    switch (port) {
    case 0x3C0:
        if (!g->att_ff) {
            g->att_idx = b & 0x1F;
            g->att_pas = b & 0x20;
        } else if (g->att_idx < 21) {
            g->att[g->att_idx] = b;
            g->dirty = 1;
        }
        g->att_ff ^= 1;
        break;
    case 0x3C2: g->misc = b; break;
    case 0x3C4: g->seq_idx = b & 7; break;
    case 0x3C5:
        if (g->seq_idx < 5) {
            g->seq[g->seq_idx] = b;
            if (g->seq_idx == 4 && g->on && (g->kind == K_LIN || g->kind == K_X))
                relayout(v, g, b & 8);
        }
        break;
    case 0x3C6: g->dac_mask = b; g->dirty = 1; break;
    case 0x3C7: g->dac_ridx = b; g->dac_rsub = 0; g->dac_state = 3; break;
    case 0x3C8: g->dac_widx = b; g->dac_wsub = 0; g->dac_state = 0; break;
    case 0x3C9:
        g->dac[g->dac_widx * 3u + g->dac_wsub] = b & 0x3F;
        if (++g->dac_wsub == 3) {
            g->dac_wsub = 0;
            g->dac_widx++;
        }
        g->dirty = 1;
        break;
    case 0x3CE: g->gc_idx = b & 0xF; break;
    case 0x3CF:
        if (g->gc_idx < 9)
            g->gc[g->gc_idx] = b;
        break;
    }
}

void vvga_regs(struct vm *v, u8 *seq, u8 *gc, u8 *att, u8 *dac, u8 *misc)
{
    struct vvga *g = v->vga;
    memcpy(seq, g->seq, sizeof g->seq);
    memcpy(gc, g->gc, sizeof g->gc);
    memcpy(att, g->att, sizeof g->att);
    memcpy(dac, g->dac, sizeof g->dac);
    *misc = g->misc;
}

void vvga_status_read(struct vm *v)
{
    if (v->vga)
        v->vga->att_ff = 0;
}

/* ---------------------------------------------------------- pixels (the BIOS's view) */

static u32 rowbytes(struct vvga *g) { return g->kind == K_P16 ? g->mw / 8u : g->mw / 4u; }

static u8 *cga_byte(struct vm *v, u32 off) { return vm_text(v, off); }

static u8 px_get(struct vm *v, struct vvga *g, u32 x, u32 y)
{
    if (x >= g->mw || y >= g->mh)
        return 0;
    switch (g->kind) {
    case K_LIN:
        return *lin8(g, y * g->mw + x);
    case K_X:
        return *plane(g, x & 3, y * rowbytes(g) + x / 4);
    case K_P16: {
        u32 o = y * rowbytes(g) + x / 8;
        u8 c = 0, bit = (u8)(0x80 >> (x & 7));
        for (u32 p = 0; p < 4; p++)
            if (*plane(g, p, o) & bit)
                c |= (u8)(1 << p);
        return c;
    }
    case K_CGA2:
        return (*cga_byte(v, (y & 1) * 0x2000 + (y >> 1) * 80 + x / 4) >> (6 - 2 * (x & 3))) & 3;
    case K_CGA1:
        return (*cga_byte(v, (y & 1) * 0x2000 + (y >> 1) * 80 + x / 8) >> (7 - (x & 7))) & 1;
    }
    return 0;
}

static void px_set(struct vm *v, struct vvga *g, u32 x, u32 y, u8 c, int xr)
{
    if (x >= g->mw || y >= g->mh)
        return;
    g->dirty = 1;
    switch (g->kind) {
    case K_LIN: {
        u8 *p = lin8(g, y * g->mw + x);
        *p = xr ? *p ^ c : c;
        return;
    }
    case K_X: {
        u8 *p = plane(g, x & 3, y * rowbytes(g) + x / 4);
        *p = xr ? *p ^ c : c;
        return;
    }
    case K_P16: {
        u32 o = y * rowbytes(g) + x / 8;
        u8 bit = (u8)(0x80 >> (x & 7));
        for (u32 p = 0; p < 4; p++) {
            u8 *q = plane(g, p, o);
            if (xr)
                *q ^= (c >> p & 1) ? bit : 0;
            else
                *q = (u8)((c >> p & 1) ? *q | bit : *q & ~bit);
        }
        return;
    }
    case K_CGA2: case K_CGA1: {
        int two = g->kind == K_CGA2;
        u32 per = two ? 4 : 8, sh = two ? 6 - 2 * (x & 3) : 7 - (x & 7);
        u8 mask = (u8)((two ? 3 : 1) << sh), val = (u8)((c & (two ? 3 : 1)) << sh);
        u8 *p = cga_byte(v, (y & 1) * 0x2000 + (y >> 1) * 80 + x / per);
        *p = xr ? *p ^ val : (u8)((*p & ~mask) | val);
        return;
    }
    }
}

/* ---------------------------------------------------------- the mode */

static void set_ivt(struct vm *v, u8 vec, u32 farptr)
{
    if (!farptr)
        return;
    u8 *p = vm_inst(v, vec * 4u);
    p[0] = (u8)farptr; p[1] = (u8)(farptr >> 8); p[2] = (u8)(farptr >> 16); p[3] = (u8)(farptr >> 24);
}

static void bda16(struct vm *v, uptr a, u16 x)
{
    *vm_inst(v, a) = (u8)x;
    *vm_inst(v, a + 1) = (u8)(x >> 8);
}

/* the registers of mode m into g (no memory) */
static void load_regs(struct vm *v, struct vvga *g, const struct vmode *m)
{
    g->mode = m->mode;
    g->misc = m->misc;
    g->seq[0] = 3;
    memcpy(g->seq + 1, m->seq, 4);
    memcpy(g->att, m->att, 20);
    g->att[20] = 0;
    memcpy(g->gc, m->gc, 9);
    memcpy(v->crtc, m->crtc, 25);
    g->att_ff = 0;
    g->att_pas = 0x20;
    g->dac_mask = 0xFF;
    g->dac_state = 0;
    g->mw = m->w;
    g->mh = m->h;
    g->ch = m->ch;
}

/* INT 10h AH=00h in a window for a mode of the table: 0 if no memory */
int vvga_set_mode(struct vm *v, u8 mode)
{
    const struct vmode *m = find_mode(mode);
    struct vvga *g = m ? get(v) : NULL;
    if (!g)
        return 0;
    int clear = !(mode & 0x80);
    load_regs(v, g, m);
    g->kind = m->kind;
    dac_default(g, m->dac);
    if (clear) {
        for (u32 i = 0; i < 64; i++)
            memset(P2V(g->frame[i]), 0, 4096);
        if (m->kind == K_CGA2 || m->kind == K_CGA1)
            for (u32 o = 0; o < 0x4000; o++)
                *vm_text(v, o) = 0;
    }
    g->on = 1;
    g->dirty = 1;
    /* the BIOS data area, as the BIOS leaves it after the mode set */
    *vm_inst(v, 0x449) = m->mode;
    bda16(v, 0x44A, m->cols);
    bda16(v, 0x44C, m->page);
    bda16(v, 0x44E, 0);
    for (u32 i = 0; i < 16; i++)
        *vm_inst(v, 0x450 + i) = 0;
    bda16(v, 0x460, 0x0607);
    *vm_inst(v, 0x462) = 0;
    bda16(v, 0x463, 0x3D4);
    *vm_inst(v, 0x465) = m->kind == K_CGA1 ? 0x1E : m->kind == K_CGA2 ? 0x0E : 0x29;
    *vm_inst(v, 0x466) = m->kind == K_CGA2 ? 0x30 : 0x3F;
    *vm_inst(v, 0x484) = (u8)(m->rows - 1);
    bda16(v, 0x485, m->ch);
    *vm_inst(v, 0x487) = (u8)((*vm_inst(v, 0x487) & 0x7F) | (clear ? 0 : 0x80));
    /* the graphics character fonts */
    set_ivt(v, 0x43, m->ch == 8 ? boot.font8 : m->ch == 14 ? boot.font14 : boot.font16);
    set_ivt(v, 0x1F, boot.font8hi);
    vvga_map(v, vm_scratch());
    kprintf("vvga: VM %u in mode %x in its window\n", v->id, m->mode);
    return 1;
}

/* back to a text mode (vm.c resets the text screen) */
void vvga_off(struct vm *v)
{
    if (!v->vga || !v->vga->on)
        return;
    v->vga->on = 0;
    vvga_map(v, vm_scratch());
}

/* ---------------------------------------------------------- the BIOS in graphics modes */

static u8 cur_page(struct vm *v) { return *vm_inst(v, 0x462) & 7; }

static void cursor_get(struct vm *v, u8 page, u32 *col, u32 *row)
{
    *col = *vm_inst(v, 0x450 + page * 2u);
    *row = *vm_inst(v, 0x451 + page * 2u);
}

static void cursor_set(struct vm *v, u8 page, u32 col, u32 row)
{
    *vm_inst(v, 0x450 + page * 2u) = (u8)col;
    *vm_inst(v, 0x451 + page * 2u) = (u8)row;
}

static u32 cols_of(struct vm *v) { u32 c = *vm_inst(v, 0x44A); return c ? c : 40; }
static u32 rows_of(struct vm *v) { return *vm_inst(v, 0x484) + 1u; }

/* one character cell: the glyph from the fonts the VM's INT 43h/1Fh point to */
static void draw_char(struct vm *v, struct vvga *g, u32 col, u32 row, u8 c, u8 color)
{
    u32 h = g->ch;
    u32 vec = (h == 8 && c >= 0x80) ? 0x1F : 0x43;
    u8 *iv = vm_inst(v, vec * 4);
    uptr font = ((uptr)(iv[2] | iv[3] << 8) << 4) + (u32)(iv[0] | iv[1] << 8);
    u32 idx = (h == 8 && c >= 0x80) ? c - 0x80u : c;
    int xr = g->kind != K_LIN && g->kind != K_X && (color & 0x80);
    if (!xr && g->kind != K_LIN && g->kind != K_X)
        color &= 0x7F;
    for (u32 y = 0; y < h; y++) {
        u8 bits = font ? peek8(font + idx * h + y) : 0;
        for (u32 x = 0; x < 8; x++) {
            int on = bits & (0x80 >> x);
            if (xr) {
                if (on)
                    px_set(v, g, col * 8 + x, row * h + y, color & 0x7F, 1);
            } else {
                px_set(v, g, col * 8 + x, row * h + y, on ? color : 0, 0);
            }
        }
    }
}

/* scroll the character rectangle up (n > 0) or down (n < 0); 0 clears */
static void scroll(struct vm *v, struct vvga *g, u32 c0, u32 r0, u32 c1, u32 r1, s32 n, u8 fill)
{
    u32 cols = cols_of(v), rows = rows_of(v), h = g->ch;
    if (c1 >= cols) c1 = cols - 1;
    if (r1 >= rows) r1 = rows - 1;
    if (c0 > c1 || r0 > r1)
        return;
    u32 lines = r1 - r0 + 1;
    if (n == 0 || (u32)(n < 0 ? -n : n) >= lines)
        n = (s32)lines;
    u32 x0 = c0 * 8, x1 = c1 * 8 + 7, y0 = r0 * h, y1 = (r1 + 1) * h - 1, dy = (u32)(n < 0 ? -n : n) * h;
    if (g->kind == K_LIN || g->kind == K_X || g->kind == K_P16)
        fill &= g->kind == K_P16 ? 0x0F : 0xFF;
    if (n > 0) {
        for (u32 y = y0; y <= y1; y++)
            for (u32 x = x0; x <= x1; x++)
                px_set(v, g, x, y, y + dy <= y1 ? px_get(v, g, x, y + dy) : fill, 0);
    } else {
        for (u32 y = y1 + 1; y-- > y0;)
            for (u32 x = x0; x <= x1; x++)
                px_set(v, g, x, y, y >= y0 + dy ? px_get(v, g, x, y - dy) : fill, 0);
    }
}

static void teletype(struct vm *v, struct vvga *g, u8 c, u8 color)
{
    u8 page = cur_page(v);
    u32 col, row, cols = cols_of(v), rows = rows_of(v);
    cursor_get(v, page, &col, &row);
    switch (c) {
    case 7: return;
    case 8: if (col) col--; break;
    case 10: row++; break;
    case 13: col = 0; break;
    default:
        draw_char(v, g, col, row, c, color);
        if (++col >= cols) {
            col = 0;
            row++;
        }
    }
    if (row >= rows) {
        scroll(v, g, 0, 0, cols - 1, rows - 1, 1, 0);
        row = rows - 1;
    }
    cursor_set(v, page, col, row);
}

static uptr es_dx(struct regs *r) { return ((uptr)r->v86_es << 4) + (r->edx & 0xFFFF); }

/* INT 10h from a windowed VM in a virtual graphics mode (not AH=00h): 1 if
 * answered here, with the VM past the INT */
int vvga_int10(struct regs *r)
{
    struct vm *v = vm_cur;
    struct vvga *g = v->vga;
    u8 ah = (u8)(r->eax >> 8), al = (u8)r->eax, bl = (u8)r->ebx, bh = (u8)(r->ebx >> 8);
    u16 cx = (u16)r->ecx, dx = (u16)r->edx, bx = (u16)r->ebx;
    kflush(v, g);
    switch (ah) {
    case 0x01:
        bda16(v, 0x460, cx);
        break;
    case 0x02:
        cursor_set(v, bh & 7, dx & 0xFF, dx >> 8);
        break;
    case 0x03: {
        u32 col, row;
        cursor_get(v, bh & 7, &col, &row);
        SET16(r->edx, col | row << 8);
        SET16(r->ecx, *vm_inst(v, 0x460) | *vm_inst(v, 0x461) << 8);
        break;
    }
    case 0x05:
        *vm_inst(v, 0x462) = al & 7;
        break;
    case 0x06: case 0x07:
        scroll(v, g, cx & 0xFF, cx >> 8, dx & 0xFF, dx >> 8, ah == 6 ? al : -(s32)al, bh);
        break;
    case 0x08:
        SET16(r->eax, 0);
        break;
    case 0x09: case 0x0A: {
        u32 col, row, cols = cols_of(v);
        cursor_get(v, bh & 7, &col, &row);
        for (u32 i = 0; i < cx && col + i < cols; i++)
            draw_char(v, g, col + i, row, al, bl);
        break;
    }
    case 0x0B:
        if (bh == 0) {
            u8 c = (u8)((bl & 7) | ((bl & 8) << 1));
            if (g->kind == K_CGA2 || g->kind == K_CGA1)
                g->att[0] = c;
            g->att[0x11] = c;
        } else if (g->kind == K_CGA2) {
            g->att[1] = (bl & 1) ? 0x13 : 0x12;
            g->att[2] = (bl & 1) ? 0x15 : 0x14;
            g->att[3] = (bl & 1) ? 0x17 : 0x16;
        }
        g->dirty = 1;
        break;
    case 0x0C:
        px_set(v, g, cx, dx, al & ((g->kind == K_LIN || g->kind == K_X) ? 0xFF : 0x7F),
               g->kind != K_LIN && g->kind != K_X && (al & 0x80));
        break;
    case 0x0D:
        r->eax = (r->eax & ~0xFFu) | px_get(v, g, cx, dx);
        break;
    case 0x0E:
        teletype(v, g, al, bl);
        break;
    case 0x0F:
        SET16(r->eax, (*vm_inst(v, 0x449) | (*vm_inst(v, 0x487) & 0x80)) | cols_of(v) << 8);
        r->ebx = (r->ebx & ~0xFF00u) | (u32)cur_page(v) << 8;
        break;
    case 0x10:
        switch (al) {
        case 0x00: if (bl < 16) g->att[bl] = bh; break;
        case 0x01: g->att[0x11] = bh; break;
        case 0x02:
            for (u32 i = 0; i < 16; i++)
                g->att[i] = peek8(es_dx(r) + i);
            g->att[0x11] = peek8(es_dx(r) + 16);
            break;
        case 0x03: g->att[0x10] = (u8)((g->att[0x10] & ~8) | (bl & 1 ? 8 : 0)); break;
        case 0x07: if (bl < 21) r->ebx = (r->ebx & ~0xFF00u) | (u32)g->att[bl] << 8; break;
        case 0x08: r->ebx = (r->ebx & ~0xFF00u) | (u32)g->att[0x11] << 8; break;
        case 0x09:
            for (u32 i = 0; i < 16; i++)
                poke8(es_dx(r) + i, g->att[i]);
            poke8(es_dx(r) + 16, g->att[0x11]);
            break;
        case 0x10:
            g->dac[(bx & 0xFF) * 3] = (dx >> 8) & 0x3F;
            g->dac[(bx & 0xFF) * 3 + 1] = (cx >> 8) & 0x3F;
            g->dac[(bx & 0xFF) * 3 + 2] = cx & 0x3F;
            break;
        case 0x12:
            for (u32 i = 0; i < cx && (bx & 0xFF) + i < 256; i++)
                for (u32 c = 0; c < 3; c++)
                    g->dac[((bx & 0xFF) + i) * 3 + c] = peek8(es_dx(r) + i * 3 + c) & 0x3F;
            break;
        case 0x13:
            if (bl == 0)
                g->att[0x10] = (u8)((g->att[0x10] & 0x7F) | (bh & 1) << 7);
            else
                g->att[0x14] = (g->att[0x10] & 0x80) ? (bh & 0xF) : (u8)((bh & 3) << 2);
            break;
        case 0x15:
            SET16(r->edx, (u32)g->dac[(bx & 0xFF) * 3] << 8 | (r->edx & 0xFF));
            SET16(r->ecx, (u32)g->dac[(bx & 0xFF) * 3 + 1] << 8 | g->dac[(bx & 0xFF) * 3 + 2]);
            break;
        case 0x17:
            for (u32 i = 0; i < cx && (bx & 0xFF) + i < 256; i++)
                for (u32 c = 0; c < 3; c++)
                    poke8(es_dx(r) + i * 3 + c, g->dac[((bx & 0xFF) + i) * 3 + c]);
            break;
        case 0x18: g->dac_mask = bl; break;
        case 0x19: r->ebx = (r->ebx & ~0xFFu) | g->dac_mask; break;
        case 0x1A: SET16(r->ebx, (g->att[0x10] >> 7) | (u32)g->att[0x14] << 8); break;
        case 0x1B:
            for (u32 i = 0; i < cx && (bx & 0xFF) + i < 256; i++) {
                u8 *p = &g->dac[((bx & 0xFF) + i) * 3];
                u8 y = (u8)((p[0] * 30u + p[1] * 59u + p[2] * 11u + 50) / 100);
                p[0] = p[1] = p[2] = y;
            }
            break;
        default:
            return 0;
        }
        g->dirty = 1;
        break;
    case 0x13: {                    /* write string at DH, DL */
        uptr s = ((uptr)r->v86_es << 4) + (r->ebp & 0xFFFF);
        u8 page = bh & 7, color = bl;
        u32 col0, row0;
        cursor_get(v, page, &col0, &row0);
        u8 cp = *vm_inst(v, 0x462);
        *vm_inst(v, 0x462) = page;
        cursor_set(v, page, dx & 0xFF, dx >> 8);
        for (u32 i = 0; i < cx; i++) {
            u8 c = peek8(s++);
            if (al & 2)
                color = peek8(s++);
            teletype(v, g, c, color);
        }
        if (!(al & 1))
            cursor_set(v, page, col0, row0);
        *vm_inst(v, 0x462) = cp;
        break;
    }
    case 0x1C:                      /* save/restore video state: not here */
        r->eax &= ~0xFFu;
        break;
    case 0x4F:
        if (al == 0x03) {
            SET16(r->eax, 0x004F);
            SET16(r->ebx, *vm_inst(v, 0x449));
            break;
        }
        return 0;
    default:
        return 0;
    }
    r->eip = (r->eip & 0xFFFF0000u) | ((r->eip + 2) & 0xFFFF);
    return 1;
}

/* ---------------------------------------------------------- the picture */

/* what the CRTC shows: width, height, start, bytes per line */
static void geometry(struct vm *v, struct vvga *g, u32 *w, u32 *h)
{
    const u8 *c = v->crtc;
    u32 vde = c[0x12] | (c[7] & 2u) << 7 | (c[7] & 0x40u) << 3;
    u32 ms = (c[9] & 0x1Fu) + 1u, ds = (c[9] & 0x80) ? 2 : 1;
    if (g->kind == K_CGA2 || g->kind == K_CGA1) {
        *w = g->kind == K_CGA2 ? 320 : 640;
        *h = 200;
        return;
    }
    *w = (c[1] + 1u) * (g->kind == K_P16 ? 8u : 4u);
    *h = (vde + 1) / ms / ds;
    if (*w < 8) *w = 8;
    if (*w > 800) *w = 800;
    if (*h < 8) *h = 8;
    if (*h > 600) *h = 600;
}

/* changes since the window's last picture: the dirty bits of the pages
 * the program writes itself (linear A0000h, CGA B8000h) */
int vvga_changed(struct vm *v)
{
    struct vvga *g = v->vga;
    if (!g || !g->on)
        return 0;
    kflush(v, g);
    u32 *pt = P2V(v->pt), first = 0, n = 0;
    if (g->kind == K_LIN)
        first = 0xA0000 >> 12, n = 16;
    else if (g->kind == K_CGA2 || g->kind == K_CGA1)
        first = 0xB8000 >> 12, n = 4;
    int seen = 0;
    for (u32 i = 0; i < n; i++)
        if (pt[first + i] & 0x40) {
            pt[first + i] &= ~0x40u;
            seen = 1;
        }
    if (seen) {
        mm_set_vm_pt(vm_cur->pt);   /* the TLB keeps no stale dirty bit */
        g->dirty = 1;
    }
    return g->dirty;
}

/* AL=0Eh: the picture of a windowed VM in a graphics mode. A 16-byte
 * header (mode, layout, width, height, changed, character height), the
 * DAC (256 x R, G, B, 6 bits each) and one byte per pixel, a DAC index.
 * With only_changed and nothing new, the header alone. Bytes stored. */
u32 vvga_frame(struct vm *v, u8 *dst, u32 size, int only_changed)
{
    struct vvga *g = v->vga;
    u8 h[16];
    if (!g || !g->on || size < 16)
        return 0;
    int ch = vvga_changed(v);
    u32 w, ht;
    geometry(v, g, &w, &ht);
    memset(h, 0, sizeof h);
    h[0] = g->mode;
    h[1] = g->kind;
    h[2] = (u8)w; h[3] = (u8)(w >> 8);
    h[4] = (u8)ht; h[5] = (u8)(ht >> 8);
    h[6] = (u8)ch;
    h[7] = g->ch;
    g->fw = (u16)w;
    g->fh = (u16)ht;
    memcpy(dst, h, 16);
    if ((only_changed && !ch) || size < 16 + 768 + w * ht)
        return 16;
    g->dirty = 0;
    memcpy(dst + 16, g->dac, 768);
    u8 *o = dst + 16 + 768;
    const u8 *c = v->crtc;
    u32 start = (u32)c[0x0C] << 8 | c[0x0D];
    u8 map[16], mask = g->dac_mask;
    for (u32 i = 0; i < 16; i++) {
        u8 a = g->att[i & g->att[0x12] & 0xF] & 0x3F;
        if (g->att[0x10] & 0x80)
            a = (u8)((a & 0x0F) | (g->att[0x14] & 3) << 4);
        map[i] = (u8)((a | (g->att[0x14] & 0xC) << 4) & mask);
    }
    switch (g->kind) {
    case K_LIN: {
        u32 row = c[0x13] * 8u;
        for (u32 y = 0; y < ht; y++)
            for (u32 x = 0; x < w; x++)
                *o++ = *lin8(g, start * 4 + y * row + x) & mask;
        break;
    }
    case K_X: {
        u32 row = c[0x13] * 2u;
        for (u32 y = 0; y < ht; y++)
            for (u32 x = 0; x < w; x++)
                *o++ = *plane(g, x & 3, start + y * row + x / 4) & mask;
        break;
    }
    case K_P16: {
        u32 row = c[0x13] * 2u;
        for (u32 y = 0; y < ht; y++)
            for (u32 xb = 0; xb < w / 8; xb++) {
                u32 off = start + y * row + xb;
                u8 p0 = *plane(g, 0, off), p1 = *plane(g, 1, off), p2 = *plane(g, 2, off), p3 = *plane(g, 3, off);
                for (int b = 7; b >= 0; b--)
                    *o++ = map[(p0 >> b & 1) | (p1 >> b & 1) << 1 | (p2 >> b & 1) << 2 | (p3 >> b & 1) << 3];
            }
        break;
    }
    default:
        for (u32 y = 0; y < ht; y++)
            for (u32 x = 0; x < w; x++)
                *o++ = map[px_get(v, g, x, y)];
        break;
    }
    return 16 + 768 + w * ht;
}

void vvga_frame_size(struct vm *v, u32 *w, u32 *h)
{
    struct vvga *g = v->vga;
    *w = g && g->fw ? g->fw : g ? g->mw : 640;
    *h = g && g->fh ? g->fh : g ? g->mh : 480;
}

/* ---------------------------------------------------------- full screen */

static void seq_w(u8 i, u8 x) { outb(0x3C4, i); outb(0x3C5, x); }
static void gc_w(u8 i, u8 x) { outb(0x3CE, i); outb(0x3CF, x); }
static void crtc_w(u8 i, u8 x) { outb(0x3D4, i); outb(0x3D5, x); }
static u8 seq_r(u8 i) { outb(0x3C4, i); return inb(0x3C5); }
static u8 gc_r(u8 i) { outb(0x3CE, i); return inb(0x3CF); }
static u8 crtc_r(u8 i) { outb(0x3D4, i); return inb(0x3D5); }

/* The VM gets the screen: the GUI has set its mode with the BIOS. Load
 * the memory and the DAC, the registers that hold state, and the timing
 * registers the program changed from the mode's defaults. */
void vvga_to_hw(struct vm *v)
{
    struct vvga *g = v->vga;
    const struct vmode *m = g ? find_mode(g->mode) : NULL;
    if (!g || !g->on || !m)
        return;
    kflush(v, g);
    if (g->kind == K_LIN || g->kind == K_X || g->kind == K_P16) {
        /* plain writes into the planes: write mode 0, no set/reset, no
         * function, all bits */
        seq_w(4, g->kind == K_LIN ? 0x0E : 0x06);
        gc_w(1, 0); gc_w(3, 0); gc_w(8, 0xFF);
        gc_w(5, g->kind == K_LIN ? 0x40 : 0x00);
        gc_w(6, 0x05);
        u8 *fb = P2V(0xA0000);         /* the card, whatever the VM maps there */
        if (g->kind == K_LIN) {
            seq_w(2, 0x0F);
            for (u32 i = 0; i < 16; i++)
                memcpy(fb + i * 4096, P2V(g->frame[i]), 4096);
        } else {
            for (u32 p = 0; p < 4; p++) {
                seq_w(2, (u8)(1 << p));
                for (u32 i = 0; i < 16; i++)
                    memcpy(fb + i * 4096, P2V(g->frame[p * 16 + i]), 4096);
            }
        }
    }
    if (g->misc != m->misc)
        outb(0x3C2, g->misc);
    for (u8 i = 1; i <= 4; i++)
        if (i == 2 || i == 4 || g->seq[i] != m->seq[i - 1])
            seq_w(i, g->seq[i]);
    int timing = 0;
    for (u8 i = 0; i <= 0x18; i++)
        if (v->crtc[i] != m->crtc[i] && (i < 0x0A || i > 0x0F))
            timing = 1;
    if (timing) {
        crtc_w(0x11, crtc_r(0x11) & 0x7F);
        for (u8 i = 0; i <= 0x18; i++)
            if (i != 0x11 && v->crtc[i] != m->crtc[i])
                crtc_w(i, v->crtc[i]);
        crtc_w(0x11, v->crtc[0x11]);
    }
    for (u8 i = 0x0C; i <= 0x0D; i++)
        crtc_w(i, v->crtc[i]);
    for (u8 i = 0; i < 9; i++)
        gc_w(i, g->gc[i]);
    (void)inb(0x3DA);
    for (u8 i = 0; i < 21; i++) {
        outb(0x3C0, i);
        outb(0x3C0, g->att[i]);
    }
    outb(0x3C0, 0x20);
    outb(0x3C6, g->dac_mask);
    outb(0x3C8, 0);
    for (u32 i = 0; i < 768; i++)
        outb(0x3C9, g->dac[i]);
    outb(0x3C4, g->seq_idx);
    outb(0x3CE, g->gc_idx);
}

/* A full-screen VM leaves the screen: if it is in one of our modes, read
 * the card's state into its virtual VGA, so it goes on in its window. 1 if
 * it can. */
int vvga_capture(struct vm *v)
{
    u8 mode = *vm_inst(v, 0x449) & 0x7F;
    const struct vmode *m = find_mode(mode);
    struct vvga *g = m ? get(v) : NULL;
    if (!g)
        return 0;
    load_regs(v, g, m);
    g->misc = inb(0x3CC);
    for (u8 i = 0; i < 5; i++)
        g->seq[i] = seq_r(i);
    for (u8 i = 0; i < 9; i++)
        g->gc[i] = gc_r(i);
    for (u8 i = 0; i <= 0x18; i++)
        v->crtc[i] = crtc_r(i);
    (void)inb(0x3DA);
    for (u8 i = 0; i < 21; i++) {
        /* the palette answers only while the screen does not use it (bit 5
         * clear): the VGA of a MediaGX gives EFh otherwise */
        outb(0x3C0, (u8)(i < 16 ? i : i | 0x20));
        g->att[i] = inb(0x3C1);
        (void)inb(0x3DA);
    }
    outb(0x3C0, 0x20);
    g->dac_mask = inb(0x3C6);
    if (!g->dac_mask)
        g->dac_mask = 0xFF;         /* QEMU's VGA reads 0; nobody shows a black screen */
    outb(0x3C7, 0);
    for (u32 i = 0; i < 768; i++)
        g->dac[i] = inb(0x3C9) & 0x3F;
    g->kind = m->kind;
    if (m->kind == K_LIN && !(g->seq[4] & 8))
        g->kind = K_X;
    const u8 *fb = P2V(0xA0000);
    if (g->kind == K_LIN) {
        for (u32 i = 0; i < 16; i++)
            memcpy(P2V(g->frame[i]), fb + i * 4096, 4096);
    } else if (g->kind == K_X || g->kind == K_P16) {
        u8 s4 = g->seq[4];
        seq_w(4, (u8)((s4 & ~8u) | 4));
        gc_w(5, g->gc[5] & ~0x18u);
        gc_w(6, 0x05);
        for (u32 p = 0; p < 4; p++) {
            gc_w(4, (u8)p);
            for (u32 i = 0; i < 16; i++)
                memcpy(P2V(g->frame[p * 16 + i]), fb + i * 4096, 4096);
        }
        seq_w(4, s4);
        for (u8 i = 4; i <= 6; i++)
            gc_w(i, g->gc[i]);
    }
    outb(0x3C4, g->seq_idx);
    outb(0x3CE, g->gc_idx);
    g->on = 1;
    g->dirty = 1;
    kprintf("vvga: VM %u back into its window in mode %x\n", v->id, mode);
    return 1;
}

int vvga_can_capture(struct vm *v)
{
    return find_mode(*vm_inst(v, 0x449)) != NULL;
}
