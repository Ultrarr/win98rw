/* SPDX-License-Identifier: GPL-2.0-or-later
 * The mouse of a DOS window: INT 33h for the programs in the VMs the GUI
 * runs in windows, as the 9x VMM's virtual mouse gives one to every DOS
 * box. The interface is the Microsoft mouse driver's, as documented for
 * programmers (functions 00h-2Ah, with the DOS box's capability replies);
 * docs/MOUSE.md describes what we do.
 *
 * Each such VM's INT 33h vector points to a kernel stub, so a program
 * that checks the vector finds a driver, and one that chains to it gets
 * here too. The state is the VM's own (struct vmouse): a program in one
 * window does not move the mouse of another, nor the GUI's.
 *
 * Where the movement comes from:
 *   - In a window, the GUI (DOSPRMPT) hands over the pointer's position in
 *     the window and the buttons (INT 2Fh AX=D90Bh): absolute positions,
 *     turned into the virtual screen's coordinates (8 per text column and
 *     row in 80-column text modes, 16 per column with 40) and mickeys.
 *   - Full screen, the kernel's PS/2 driver (input.c) hands over each
 *     packet: relative counts, one mickey each.
 *
 * A window uses the desktop pointer and leaves text memory alone.
 * Full screen, the text cursor works like a DOS software cursor:
 * the character cell under the pointer becomes (cell AND screen mask) XOR
 * cursor mask, and gets its old value back when the pointer leaves it,
 * unless the program wrote there meanwhile. Full-screen mode 13h
 * uses the same rule per pixel. Leave planar graphics to the program.
 *
 * The event handler (function 0Ch) is called as a far procedure on the
 * VM's own stack, when the VM next runs with interrupts enabled: AX the
 * events, BX the buttons (BH the wheel), CX and DX the position, SI and DI
 * the motion in mickeys. It returns (RETF) to a second stub, which puts
 * the VM back where it was. One call at a time; events that come during
 * a call are kept for the next. */
#include "kernel.h"

static u16 stub_seg, int33_off, done_off;
static int ready;


static struct vmouse *M(struct vm *v) { return &v->ms; }

static int text(struct vm *v)
{
    u8 m = *vm_inst(v, 0x449) & 0x7F;
    return m <= 3 || m == 7;
}

static u32 cols(struct vm *v)
{
    u32 c = *vm_inst(v, 0x44A);
    return c >= 40 && c <= 132 ? c : 80;
}

static u32 rows(struct vm *v)
{
    u32 r = *vm_inst(v, 0x484) + 1u;
    return r >= 12 && r <= 60 ? r : 25;
}

/* virtual coordinates per text column */
static u32 cellw(struct vm *v)
{
    u32 c = cols(v);
    return c <= 80 ? 640 / c : 8;
}

/* the virtual screen of the current mode */
static void vsize(struct vm *v, s32 *w, s32 *h)
{
    u8 m = *vm_inst(v, 0x449) & 0x7F;
    if (text(v)) {
        *w = (s32)(cols(v) * cellw(v));
        *h = (s32)(rows(v) * 8);
        return;
    }
    *w = 640;
    *h = m == 0x0F || m == 0x10 ? 350 : m == 0x11 || m == 0x12 ? 480 : m <= 0x0E || m == 0x13 ? 200 : 480;
}

static void limits(struct vm *v, s32 *x0, s32 *x1, s32 *y0, s32 *y1)
{
    struct vmouse *m = M(v);
    s32 w, h;
    vsize(v, &w, &h);
    *x0 = 0; *x1 = w - 1; *y0 = 0; *y1 = h - 1;
    if (m->ranges_set & 1) { *x0 = m->minx; *x1 = m->maxx; }
    if (m->ranges_set & 2) { *y0 = m->miny; *y1 = m->maxy; }
}

/* positions as the program sees them: whole cells in text modes */
static u16 px(struct vm *v)
{
    s32 x = M(v)->x;
    if (text(v))
        x -= x % (s32)cellw(v);
    else if ((*vm_inst(v, 0x449) & 0x7F) == 0x13)
        x &= 0xFFFE;                    /* 640 units for 320 pixels */
    return (u16)x;
}

static u16 py(struct vm *v)
{
    s32 y = M(v)->y;
    if (text(v))
        y -= y % 8;
    return (u16)y;
}

/* ------------------------------------------------------------ cursor */

/* Only the VM with the physical screen can own a drawn pointer. Keep
 * its background outside the INT 33h save area. The hotspot is (0,0). */
static u8 under[16][11];

static void pointer13(struct vm *v, int show)
{
    static const char shape[16][12] = {
        "##", "#o#", "#oo#", "#ooo#", "#oooo#", "#ooooo#", "#oooooo#", "#ooooooo#",
        "#oooooooo#", "#ooooo#####", "#oo#oo#", "#o# #oo#", "##  #oo#",
        "     #oo#", "     #oo#", "      ###"
    };
    struct vmouse *m = M(v);
    if (v != vm_focus || (*vm_inst(v, 0x449) & 0x7F) != 0x13 ||
        m->x < 0 || m->x >= 640 || m->y < 0 || m->y >= 200 || !vvga_linear_13h())
        return;
    u32 x = (u32)m->x / 2, y = (u32)m->y;
    volatile u8 *fb = P2V(0xA0000);
    for (u32 j = 0; j < NELEM(shape) && y + j < 200; j++) {
        for (u32 i = 0; x + i < 320 && shape[j][i]; i++) {
            if (shape[j][i] == ' ')
                continue;
            u8 colour = shape[j][i] == '#' ? 0 : 15;
            volatile u8 *p = fb + (y + j) * 320 + x + i;
            if (show) {
                under[j][i] = *p;
                *p = colour;
            } else if (*p == colour)
                *p = under[j][i];
        }
    }
    m->drawn = show ? 2 : 0;
}

static void undraw(struct vm *v)
{
    struct vmouse *m = M(v);
    if (!m->drawn)
        return;
    int graphics = m->drawn == 2;
    m->drawn = 0;
    if (graphics) {
        pointer13(v, 0);
        return;
    }
    u16 *p = (u16 *)vm_text(v, m->cell);
    if (*p == (u16)m->cell_drawn) {
        *p = (u16)m->cell_saved;
        vm_text_dirty(v, m->cell);
    }
}

static void draw(struct vm *v)
{
    struct vmouse *m = M(v);
    if (v != vm_focus || m->drawn || m->shown < 0)
        return;
    if (!text(v)) {
        pointer13(v, 1);
        return;
    }
    u32 c = cols(v), cx = (u32)m->x / cellw(v), cy = (u32)m->y / 8;
    if (m->x < 0 || m->y < 0 || cx >= c || cy >= rows(v))
        return;
    u32 off = *(u16 *)vm_inst(v, 0x44E) + (cy * c + cx) * 2;
    if (off + 2 > 0x8000)
        return;
    u16 *p = (u16 *)vm_text(v, off);
    m->cell = off;
    m->cell_saved = *p;
    m->cell_drawn = (u16)((*p & m->smask) ^ m->cmask);
    *p = (u16)m->cell_drawn;
    m->drawn = 1;
    vm_text_dirty(v, off);
}

/* ------------------------------------------------------------ state */

static void defaults(struct vm *v)
{
    struct vmouse *m = M(v);
    undraw(v);
    u8 b = m->buttons;
    memset(m, 0, VMOUSE_STATE);
    m->buttons = b;
    m->shown = -1;
    s32 w, h;
    vsize(v, &w, &h);
    m->x = (s16)(w / 2);
    m->y = (s16)(h / 2);
    m->ratio_x = 8;
    m->ratio_y = 16;
    m->smask = 0x77FF;
    m->cmask = 0x7700;
    m->sens[0] = m->sens[1] = m->sens[2] = 50;
    m->thresh = 64;
    m->nq = 0;
    m->owner_psp = 0;
}

static void ensure(struct vm *v)
{
    if (!M(v)->ratio_x)
        defaults(v);
}

static void clamp(struct vm *v)
{
    struct vmouse *m = M(v);
    s32 x0, x1, y0, y1;
    limits(v, &x0, &x1, &y0, &y1);
    if (m->x < x0) m->x = (s16)x0;
    if (m->x > x1) m->x = (s16)x1;
    if (m->y < y0) m->y = (s16)y0;
    if (m->y > y1) m->y = (s16)y1;
}

/* An event for the handler. Motion merges with motion that waits, but a
 * button that went down or up gets a call of its own, with the buttons and
 * the position as they were then: a program whose handler only keeps BX
 * (Dungeon Keeper's DOS setup) would otherwise see a quick click, whose
 * press and release both came before the handler could run, as no click.
 * A real driver calls the handler from the mouse interrupt, once each. */
static void event(struct vm *v, u16 what)
{
    struct vmouse *m = M(v);
    if (!(m->h_off || m->h_seg) || !(what & m->h_mask))
        return;
    what &= m->h_mask;
    u32 last = m->nq - 1u;
    if (!m->nq || (((m->q[last].ev | what) & ~1u) && m->nq < NELEM(m->q))) {
        last = m->nq++;
        m->q[last].ev = 0;
    }                                   /* else motion after motion, or no room */
    m->q[last].ev |= what;
    m->q[last].buttons = m->buttons;
    m->q[last].x = px(v);
    m->q[last].y = py(v);
}

/* a new position (virtual coordinates) with its motion in mickeys */
static void move_to(struct vm *v, s32 x, s32 y, s32 mx, s32 my)
{
    struct vmouse *m = M(v);
    s16 ox = m->x, oy = m->y;
    undraw(v);
    m->x = (s16)(x < -32768 ? -32768 : x > 32767 ? 32767 : x);
    m->y = (s16)(y < -32768 ? -32768 : y > 32767 ? 32767 : y);
    clamp(v);
    m->mick_x = (s16)(m->mick_x + mx);
    m->mick_y = (s16)(m->mick_y + my);
    m->raw_x = (s16)(m->raw_x + mx);
    m->raw_y = (s16)(m->raw_y + my);
    if (m->x != ox || m->y != oy || mx || my)
        event(v, 1);
    draw(v);
}

static void set_buttons(struct vm *v, u8 b, s8 wheel)
{
    struct vmouse *m = M(v);
    for (u32 i = 0; i < 3; i++) {
        u8 bit = (u8)(1u << i);
        if ((b ^ m->buttons) & bit) {
            m->buttons ^= bit;          /* the handler gets the buttons after this change */
            if (b & bit) {
                m->press_n[i]++;
                m->press_x[i] = px(v);
                m->press_y[i] = py(v);
                event(v, (u16)(2u << (i * 2)));
            } else {
                m->rel_n[i]++;
                m->rel_x[i] = px(v);
                m->rel_y[i] = py(v);
                event(v, (u16)(4u << (i * 2)));
            }
        }
    }
    m->buttons = b & 7;
    if (wheel) {
        m->wheel = (s8)(m->wheel + wheel);
        m->ev_wheel = (s8)(m->ev_wheel + wheel);
        event(v, 0x80);
    }
}

/* ------------------------------------------------------ input from outside */

/* the pointer goes to nx, ny; the mickeys as if the mouse had moved it */
static void abs_to(struct vm *v, s32 nx, s32 ny)
{
    struct vmouse *m = M(v);
    if (nx != m->x || ny != m->y)
        move_to(v, nx, ny, (nx - m->x) * m->ratio_x / 8, (ny - m->y) * m->ratio_y / 8);
}

void vmouse_abs(struct vm *v, s32 x, s32 y, u32 cell, u8 buttons, s8 wheel)
{
    ensure(v);
    u32 cw = cell & 0xFF, ch = (cell >> 8) & 0xFF;
    if (text(v) && cw && ch) {
        abs_to(v, x * (s32)cellw(v) / (s32)cw, y * 8 / (s32)ch);
    } else if (!text(v) && !cell && vvga_on(v)) {
        /* a graphics mode in the window: x, y are the picture's pixels */
        u32 pw, ph;
        s32 vw, vh;
        vvga_frame_size(v, &pw, &ph);
        vsize(v, &vw, &vh);
        if ((s32)ph > vh)
            vh = (s32)ph;           /* taller than the BIOS mode (mode X) */
        abs_to(v, x * vw / (s32)pw, y * vh / (s32)ph);
    }
    set_buttons(v, buttons, wheel);
}

static s32 step(s16 *frac, s32 mickeys, u16 ratio)
{
    s32 f = *frac + mickeys * 8, r = ratio ? ratio : 8, s = f / r;
    *frac = (s16)(f - s * r);
    return s;
}

/* a packet of the kernel's PS/2 driver (counts, y down; dz 120 a notch,
 * away from the user positive): for the DOS window that has the screen */
void vmouse_ps2(s32 dx, s32 dy, s32 dz, u8 buttons)
{
    struct vm *v = vm_focus;
    if (!ready || !v || !v->dosbox || v == vm_display_owner())
        return;
    struct vmouse *m = M(v);
    ensure(v);
    if (dx || dy) {
        s32 lim = m->thresh / 10;   /* AX=13h: mickeys a second, packets come 100 a second... */
        if (lim < 3)
            lim = 3;                /* ...but a few counts at once is still a slow hand */
        if (dx * dx + dy * dy > lim * lim) {
            dx *= 2;                /* past the double speed threshold */
            dy *= 2;
        }
        s32 sx = step(&m->frac_x, dx, m->ratio_x), sy = step(&m->frac_y, dy, m->ratio_y);
        move_to(v, m->x + sx, m->y + sy, dx, dy);
    }
    set_buttons(v, buttons, (s8)(-dz / 120));
}

/* Changing screens does not change the INT 33h show/hide count. */
void vmouse_focus(struct vm *v, int full)
{
    if (full) {
        if (M(v)->ratio_x)          /* an uninitialised mouse has shown == 0 */
            draw(v);
    } else
        undraw(v);
}

void vmouse_mode_set(struct vm *v)
{
    undraw(v);                      /* AL bit 7 can preserve the masked cell */
}

u8 vmouse_flags(struct vm *v)
{
    struct vmouse *m = M(v);
    return (u8)((m->used ? 1 : 0) | (m->used && m->shown >= 0 ? 2 : 0));
}

/* a program ends (INT 21h AH=4Ch, INT 20h): the mouse it set up goes,
 * so its handler is never called in freed memory and the window gets
 * the mouse back for selecting text */
void vmouse_exit(struct vm *v, u16 psp)
{
    struct vmouse *m = M(v);
    if (!m->ratio_x || !psp)
        return;
    if ((m->h_off || m->h_seg) && m->h_seg >= psp) {
        m->h_off = m->h_seg = m->h_mask = 0;
        m->nq = 0;
    }
    if (m->used && m->owner_psp == psp)
        defaults(v);
}

/* --------------------------------------------------------------- INT 33h */

static uptr lin(u32 seg, u32 off) { return (seg << 4) + (off & 0xFFFF); }

static void int33(struct regs *r)
{
    struct vm *v = vm_cur;
    struct vmouse *m = M(v);
    ensure(v);
    u16 ax = (u16)r->eax, bx = (u16)r->ebx, cx = (u16)r->ecx, dx = (u16)r->edx;
    switch (ax) {
    case 0x00:                          /* reset */
    case 0x21:                          /* software reset */
        defaults(v);
        m->used = 1;
        m->owner_psp = vm_psp();
        SET16(r->eax, 0xFFFF);
        SET16(r->ebx, 5);               /* Windows 98 SE DOS box, even with a PS/2 mouse */
        break;
    case 0x01:                          /* show the cursor */
        if (m->shown < 0)
            m->shown++;
        draw(v);
        break;
    case 0x02:                          /* hide it */
        undraw(v);
        if (m->shown > -127)
            m->shown--;
        break;
    case 0x03:                          /* position and buttons */
        SET16(r->ebx, m->buttons | (u16)((u8)m->wheel << 8));
        SET16(r->ecx, px(v));
        SET16(r->edx, py(v));
        m->wheel = 0;
        break;
    case 0x04:                          /* set the position */
        undraw(v);
        m->x = (s16)cx;
        m->y = (s16)dx;
        clamp(v);
        draw(v);
        break;
    case 0x05:                          /* presses of button BX */
    case 0x06: {                        /* releases */
        u32 i = bx < 3 ? bx : 0;
        u16 *n = ax == 5 ? m->press_n : m->rel_n;
        SET16(r->eax, m->buttons);
        SET16(r->ebx, n[i]);
        SET16(r->ecx, ax == 5 ? m->press_x[i] : m->rel_x[i]);
        SET16(r->edx, ax == 5 ? m->press_y[i] : m->rel_y[i]);
        n[i] = 0;
        break;
    }
    case 0x07:                          /* horizontal range */
    case 0x08: {                        /* vertical range */
        s16 a = (s16)cx, b = (s16)dx;
        if (a > b) { s16 t = a; a = b; b = t; }
        undraw(v);
        if (ax == 7) { m->minx = a; m->maxx = b; m->ranges_set |= 1; }
        else { m->miny = a; m->maxy = b; m->ranges_set |= 2; }
        clamp(v);
        draw(v);
        break;
    }
    case 0x0A:                          /* text cursor */
        undraw(v);
        if (bx == 0) {
            m->smask = cx;
            m->cmask = dx;
        }                               /* a hardware cursor: ours stays */
        draw(v);
        break;
    case 0x0B:                          /* motion counters */
        SET16(r->ecx, m->mick_x);
        SET16(r->edx, m->mick_y);
        m->mick_x = m->mick_y = 0;
        break;
    case 0x0C:                          /* event handler */
        m->h_mask = cx;
        m->h_off = dx;
        m->h_seg = (u16)r->v86_es;
        m->nq = 0;
        break;
    case 0x0F:                          /* mickeys per 8 coordinates */
        if (cx) m->ratio_x = cx;
        if (dx) m->ratio_y = dx;
        break;
    case 0x10: {                        /* hide while in the region CX,DX-SI,DI */
        s16 x0 = (s16)cx, y0 = (s16)dx, x1 = (s16)r->esi, y1 = (s16)r->edi;
        if (m->shown >= 0 && m->x >= x0 && m->x <= x1 && m->y >= y0 && m->y <= y1) {
            undraw(v);
            m->shown--;
        }
        break;
    }
    case 0x11:                          /* SE leaves the CuteMouse probe registers intact */
        break;
    case 0x13:
        m->thresh = dx ? dx : 64;
        break;
    case 0x14: {                        /* swap the handler */
        u16 om = m->h_mask, oo = m->h_off, os = m->h_seg;
        m->h_mask = cx;
        m->h_off = dx;
        m->h_seg = (u16)r->v86_es;
        m->nq = 0;
        SET16(r->ecx, om);
        SET16(r->edx, oo);
        r->v86_es = os;
        break;
    }
    case 0x15:                          /* the state's size */
        SET16(r->ebx, VMOUSE_STATE);
        break;
    case 0x16:                          /* save it at ES:DX */
    case 0x17: {                        /* restore it */
        uptr a = lin(r->v86_es, dx);
        if (a + VMOUSE_STATE > 0x110000)
            break;
        u8 *s = (u8 *)m;
        if (ax == 0x16) {
            for (u32 i = 0; i < VMOUSE_STATE; i++)
                poke8(a + i, s[i]);
        } else {
            undraw(v);
            for (u32 i = 0; i < VMOUSE_STATE; i++)
                s[i] = peek8(a + i);
            if (!m->ratio_x) m->ratio_x = 8;
            if (!m->ratio_y) m->ratio_y = 16;
            clamp(v);
            draw(v);
        }
        break;
    }
    case 0x1A:                          /* sensitivity */
        m->sens[0] = bx; m->sens[1] = cx; m->sens[2] = dx;
        break;
    case 0x1B:
        SET16(r->ebx, m->sens[0]);
        SET16(r->ecx, m->sens[1]);
        SET16(r->edx, m->sens[2]);
        break;
    case 0x1D:
        m->page = bx;
        break;
    case 0x1E:
        SET16(r->ebx, m->page);
        break;
    case 0x1F:                          /* disable: the "old" vector is ours */
        undraw(v);
        m->shown = -1;
        SET16(r->ebx, int33_off);
        r->v86_es = stub_seg;
        break;
    case 0x20:                          /* enable */
        SET16(r->eax, 0xFFFF);
        break;
    case 0x24:                          /* version 8.05, PS/2 */
        SET16(r->ebx, 0x0805);
        SET16(r->ecx, 0x0400);
        break;
    case 0x26: {                        /* the virtual screen */
        s32 w, h;
        vsize(v, &w, &h);
        SET16(r->ebx, 0);
        SET16(r->ecx, w - 1);
        SET16(r->edx, h - 1);
        break;
    }
    case 0x2A:                          /* cursor count, hot spot, type */
        SET16(r->eax, (u16)(s16)m->shown);
        SET16(r->ebx, 0);
        SET16(r->ecx, 0);
        SET16(r->edx, 4);
        break;
    }
}

/* A DPMI client's INT 33h as a real-mode call (INT 31h AX=0300h BL=33h:
 * DOS/4GW passes on a game's INT 33h this way, once or twice a frame)
 * while the VM's vector is still ours: done at once, without going down
 * to V86 mode and back. r: the call structure's registers. 0: not ours. */
int vmouse_rm_int33(struct regs *r)
{
    if (!ready || !vm_cur)
        return 0;
    if (*(u32 *)vm_inst(vm_cur, 0x33 * 4) != ((u32)stub_seg << 16 | int33_off))
        return 0;                   /* a program hooked it: through V86 to its handler */
    int33(r);
    return 1;
}

static void int33_cb(struct regs *r)
{
    int33(r);
    v86_iret(r);
}

/* ------------------------------------------------------- the handler */

int vmouse_deliver(struct regs *r)
{
    struct vm *v = vm_cur;
    struct vmouse *m = M(v);
    if (!m->nq || m->in_handler || !ready || !(r->eflags & EFL_VM) || !(r->eflags & EFL_IF))
        return 0;
    if (!m->h_off && !m->h_seg) {
        m->nq = 0;
        return 0;
    }
    m->saved = *r;
    u16 sp = (u16)(r->esp - 4);
    uptr st = r->ss << 4;
    poke16(st + sp, done_off);
    poke16(st + (u16)(sp + 2), stub_seg);
    SET16(r->esp, sp);
    SET16(r->eax, m->q[0].ev);
    SET16(r->ebx, m->q[0].buttons | (u16)((u8)m->ev_wheel << 8));
    SET16(r->ecx, m->q[0].x);
    SET16(r->edx, m->q[0].y);
    SET16(r->esi, m->raw_x);
    SET16(r->edi, m->raw_y);
    r->cs = m->h_seg;
    r->eip = m->h_off;
    m->nq--;
    for (u32 i = 0; i < m->nq; i++)
        m->q[i] = m->q[i + 1];
    m->ev_wheel = 0;
    m->in_handler = 1;
    return 1;
}

static void done_cb(struct regs *r)
{
    struct vmouse *m = M(vm_cur);
    if (!m->in_handler) {
        v86_retf(r);
        return;
    }
    m->in_handler = 0;
    *r = m->saved;
}

/* --------------------------------------------------------------- setup */

INIT void vmouse_init(void)
{
    u16 s1, s2;
    if (!v86_callback_try(int33_cb, &s1, &int33_off) || !v86_callback_try(done_cb, &s2, &done_off) || s1 != s2) {
        kprintf("vmouse: no V86 stubs, DOS windows have no mouse\n");
        return;
    }
    stub_seg = s1;
    ready = 1;
}

void vmouse_vm_created(struct vm *v)
{
    memset(&v->ms, 0, sizeof v->ms);
    if (ready)
        *(u32 *)vm_inst(v, 0x33 * 4) = (u32)stub_seg << 16 | int33_off;
}
