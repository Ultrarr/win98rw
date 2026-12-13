/* KERNEL32.DLL for win98rw: the console.
 *
 * A Win32 console program gets a real console, as in a DOS box of 9x: the
 * screen buffer is the VM's text screen itself (written directly, no DOS
 * or BIOS call per character), input comes from the BIOS keyboard (and the
 * mouse driver, if there is one) as KEY_EVENT/MOUSE_EVENT records, with
 * line editing, echo and Ctrl+C handlers as in Windows. Handles 0-2 that
 * DOS has redirected to files stay files. Extra screen buffers live in
 * memory until they are made active. While the program waits for input
 * the VM gives its time away (INT 2Fh AX=1680h).
 *
 * The screen holds the VM's text mode (80x25, 80x43 or 80x50); in a
 * graphics mode the buffer is kept in memory only (for a console window
 * of the GUI later). Characters are OEM (code page 437 or 866, as DOS
 * reports); the W functions convert.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "k32.h"

#define MAX_SB 8
#define OBJ_INPUT 16
#define QMAX 64

static struct sb {
    u8 used, onscreen;
    u16 w, h;
    u16 *mem;           /* the video memory while on screen */
    u16 attr;
    COORD cpos;
    DWORD mode;
    CONSOLE_CURSOR_INFO ci;
} sbs[MAX_SB];
static int active;                  /* the screen buffer on screen */
static int text_ok;                 /* the VM is in a text mode */
static u32 vid_base;
static u16 vid_w, vid_h;
static u8 vid_page, char_h;

static INPUT_RECORD q[QMAX];
static u32 qn;
static DWORD in_mode = ENABLE_PROCESSED_INPUT | ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_MOUSE_INPUT;
static char line[256];
static u32 line_n, line_pos;        /* a cooked line not yet read */
static UINT cp_in = 437, cp_out = 437;
static char title[256];
static int freed;
static int mouse_buttons;
static u16 m_x, m_y, m_b;

static PHANDLER_ROUTINE handlers[16];
static u32 nhandlers;
static int ignore_ctrl_c;

/* ----------------------------------------------------- code pages */

static const u16 oem437[128] = {
    0x00C7, 0x00FC, 0x00E9, 0x00E2, 0x00E4, 0x00E0, 0x00E5, 0x00E7, 0x00EA, 0x00EB, 0x00E8, 0x00EF, 0x00EE, 0x00EC, 0x00C4, 0x00C5,
    0x00C9, 0x00E6, 0x00C6, 0x00F4, 0x00F6, 0x00F2, 0x00FB, 0x00F9, 0x00FF, 0x00D6, 0x00DC, 0x00A2, 0x00A3, 0x00A5, 0x20A7, 0x0192,
    0x00E1, 0x00ED, 0x00F3, 0x00FA, 0x00F1, 0x00D1, 0x00AA, 0x00BA, 0x00BF, 0x2310, 0x00AC, 0x00BD, 0x00BC, 0x00A1, 0x00AB, 0x00BB,
    0x2591, 0x2592, 0x2593, 0x2502, 0x2524, 0x2561, 0x2562, 0x2556, 0x2555, 0x2563, 0x2551, 0x2557, 0x255D, 0x255C, 0x255B, 0x2510,
    0x2514, 0x2534, 0x252C, 0x251C, 0x2500, 0x253C, 0x255E, 0x255F, 0x255A, 0x2554, 0x2569, 0x2566, 0x2560, 0x2550, 0x256C, 0x2567,
    0x2568, 0x2564, 0x2565, 0x2559, 0x2558, 0x2552, 0x2553, 0x256B, 0x256A, 0x2518, 0x250C, 0x2588, 0x2584, 0x258C, 0x2590, 0x2580,
    0x03B1, 0x00DF, 0x0393, 0x03C0, 0x03A3, 0x03C3, 0x00B5, 0x03C4, 0x03A6, 0x0398, 0x03A9, 0x03B4, 0x221E, 0x03C6, 0x03B5, 0x2229,
    0x2261, 0x00B1, 0x2265, 0x2264, 0x2320, 0x2321, 0x00F7, 0x2248, 0x00B0, 0x2219, 0x00B7, 0x221A, 0x207F, 0x00B2, 0x25A0, 0x00A0,
};
static const u16 oem866[128] = {
    0x0410, 0x0411, 0x0412, 0x0413, 0x0414, 0x0415, 0x0416, 0x0417, 0x0418, 0x0419, 0x041A, 0x041B, 0x041C, 0x041D, 0x041E, 0x041F,
    0x0420, 0x0421, 0x0422, 0x0423, 0x0424, 0x0425, 0x0426, 0x0427, 0x0428, 0x0429, 0x042A, 0x042B, 0x042C, 0x042D, 0x042E, 0x042F,
    0x0430, 0x0431, 0x0432, 0x0433, 0x0434, 0x0435, 0x0436, 0x0437, 0x0438, 0x0439, 0x043A, 0x043B, 0x043C, 0x043D, 0x043E, 0x043F,
    0x2591, 0x2592, 0x2593, 0x2502, 0x2524, 0x2561, 0x2562, 0x2556, 0x2555, 0x2563, 0x2551, 0x2557, 0x255D, 0x255C, 0x255B, 0x2510,
    0x2514, 0x2534, 0x252C, 0x251C, 0x2500, 0x253C, 0x255E, 0x255F, 0x255A, 0x2554, 0x2569, 0x2566, 0x2560, 0x2550, 0x256C, 0x2567,
    0x2568, 0x2564, 0x2565, 0x2559, 0x2558, 0x2552, 0x2553, 0x256B, 0x256A, 0x2518, 0x250C, 0x2588, 0x2584, 0x258C, 0x2590, 0x2580,
    0x0440, 0x0441, 0x0442, 0x0443, 0x0444, 0x0445, 0x0446, 0x0447, 0x0448, 0x0449, 0x044A, 0x044B, 0x044C, 0x044D, 0x044E, 0x044F,
    0x0401, 0x0451, 0x0404, 0x0454, 0x0407, 0x0457, 0x040E, 0x045E, 0x00B0, 0x2219, 0x00B7, 0x221A, 0x2116, 0x00A4, 0x25A0, 0x00A0,
};

static const u16 *oem_table(UINT cp) { return cp == 866 ? oem866 : oem437; }

static WCHAR to_uni(UINT cp, u8 c)
{
    return c < 0x80 ? c : oem_table(cp)[c - 0x80];
}

static u8 to_oem(UINT cp, WCHAR w)
{
    if (w < 0x80)
        return (u8)w;
    const u16 *t = oem_table(cp);
    for (u32 i = 0; i < 128; i++)
        if (t[i] == w)
            return (u8)(0x80 + i);
    return '?';
}

/* ------------------------------------------------------ the screen */

/* low memory (the BIOS data area, vectors) through a pointer GCC cannot
 * see as a constant, so it does not warn about address 0 */
static volatile void *low(u32 a) { __asm__("" : "+r"(a)); return (volatile void *)a; }
static u8 bda8(u32 o) { return *(volatile u8 *)low(0x400 + o); }
static u16 bda16(u32 o) { return *(volatile u16 *)low(0x400 + o); }

static void int10(u32 ax, u32 bx, u32 cx, u32 dx)
{
    struct rm r = { 0 };
    r.eax = ax; r.ebx = bx; r.ecx = cx; r.edx = dx;
    rm_int(0x10, &r);
}

/* Read the VM's text mode from the BIOS data area. */
static void probe_screen(void)
{
    u8 m = bda8(0x49) & 0x7F;
    text_ok = m <= 3 || m == 7;
    vid_w = bda16(0x4A);
    vid_h = (u16)(bda8(0x84) + 1);
    if (vid_w < 40 || vid_w > 132)
        vid_w = 80;
    if (vid_h < 12 || vid_h > 60)
        vid_h = 25;
    vid_page = bda8(0x62);
    char_h = bda8(0x85);
    if (char_h < 4 || char_h > 32)
        char_h = 16;
    vid_base = (m == 7 ? 0xB0000 : 0xB8000) + bda16(0x4E);
}

static void sync_cursor(void)
{
    struct sb *b = &sbs[active];
    if (!b->onscreen)
        return;
    int10(0x0200, (u32)vid_page << 8, 0, (u32)b->cpos.Y << 8 | (u8)b->cpos.X);
}

static void sync_shape(void)
{
    struct sb *b = &sbs[active];
    if (!b->onscreen)
        return;
    u32 n = char_h * b->ci.dwSize / 100;
    if (n < 1) n = 1;
    if (n > char_h) n = char_h;
    u32 start = char_h - n, end = char_h - 1u;
    if (!b->ci.bVisible)
        start = 0x20;               /* bit 5: cursor off */
    int10(0x0100, 0, start << 8 | end, 0);
}

/* the cells of a buffer off screen: in the shared heap, as the console and
 * its buffers are the same for every process */
static u16 *heap_cells(u32 n, u16 attr)
{
    u16 *p = HeapAlloc(W98RW_SharedHeap(), 0, n * 2 + 2);
    if (p)
        for (u32 i = 0; i < n; i++)
            p[i] = (u16)(attr << 8 | ' ');
    return p;
}

static int sb_new(u16 w, u16 h, u16 attr)
{
    for (int i = 0; i < MAX_SB; i++)
        if (!sbs[i].used) {
            struct sb *b = &sbs[i];
            memset(b, 0, sizeof *b);
            b->mem = heap_cells((u32)w * h, attr);
            if (!b->mem)
                return -1;
            b->used = 1;
            b->w = w;
            b->h = h;
            b->attr = attr;
            b->mode = ENABLE_PROCESSED_OUTPUT | ENABLE_WRAP_AT_EOL_OUTPUT;
            b->ci.dwSize = 12;
            b->ci.bVisible = TRUE;
            return i;
        }
    return -1;
}

/* Put buffer i on the screen (its cells move into video memory), or take
 * it off (a copy of the screen goes to the heap). */
static void sb_show(int i, int on)
{
    struct sb *b = &sbs[i];
    if (on == b->onscreen || (on && !text_ok))
        return;
    u16 *vid = (u16 *)low(vid_base);
    if (on) {
        for (u32 y = 0; y < vid_h; y++)
            for (u32 x = 0; x < vid_w; x++)
                vid[y * vid_w + x] = x < b->w && y < b->h ? b->mem[y * b->w + x] : (u16)(b->attr << 8 | ' ');
        HeapFree(W98RW_SharedHeap(), 0, b->mem);
        b->mem = vid;
        b->w = vid_w;
        b->h = vid_h;
        b->onscreen = 1;
        if (b->cpos.X >= b->w) b->cpos.X = (SHORT)(b->w - 1);
        if (b->cpos.Y >= b->h) b->cpos.Y = (SHORT)(b->h - 1);
    } else {
        u16 *m = heap_cells((u32)b->w * b->h, b->attr);
        if (!m)
            return;
        memcpy(m, b->mem, (u32)b->w * b->h * 2);
        b->mem = m;
        b->onscreen = 0;
    }
}

static struct sb *sb_get(int o)
{
    if (o < 0 || o >= MAX_SB || !sbs[o].used) {
        SETERR(ERROR_INVALID_HANDLE);
        return NULL;
    }
    struct sb *b = &sbs[o];
    if (!b->mem && !(b->mem = heap_cells((u32)b->w * b->h, b->attr))) {
        SETERR(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;                /* buffer 0 in a graphics mode */
    }
    return b;
}

static struct sb *sb_of(HANDLE h) { return sb_get(con_obj(h)); }

static u16 *cell(struct sb *b, u32 x, u32 y) { return &b->mem[y * b->w + x]; }

static void scroll_up(struct sb *b)
{
    memmove(b->mem, b->mem + b->w, (u32)b->w * (b->h - 1) * 2);
    for (u32 x = 0; x < b->w; x++)
        *cell(b, x, b->h - 1u) = (u16)(b->attr << 8 | ' ');
}

static void newline(struct sb *b)
{
    b->cpos.X = 0;
    if (b->cpos.Y + 1 >= b->h)
        scroll_up(b);
    else
        b->cpos.Y++;
}

static void put_ch(struct sb *b, u8 c)
{
    if (b->mode & ENABLE_PROCESSED_OUTPUT) {
        switch (c) {
        case '\r': b->cpos.X = 0; return;
        case '\n': newline(b); return;
        case '\b': if (b->cpos.X > 0) b->cpos.X--; return;
        case 7: return;
        case '\t':
            do put_ch(b, ' '); while (b->cpos.X & 7);
            return;
        }
    }
    *cell(b, (u32)b->cpos.X, (u32)b->cpos.Y) = (u16)(b->attr << 8 | c);
    if (++b->cpos.X >= b->w) {
        if (b->mode & ENABLE_WRAP_AT_EOL_OUTPUT)
            newline(b);
        else
            b->cpos.X = (SHORT)(b->w - 1);
    }
}

static void write_oem(struct sb *b, const u8 *s, u32 n)
{
    for (u32 i = 0; i < n; i++)
        put_ch(b, s[i]);
    if (b == &sbs[active])
        sync_cursor();
}

/* ------------------------------------------------------- the input */

static const u8 vk_main[0x59] = {
    0, VK_ESCAPE, '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', VK_OEM_MINUS, VK_OEM_PLUS, VK_BACK, VK_TAB,
    'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', VK_OEM_4, VK_OEM_6, VK_RETURN, VK_CONTROL, 'A', 'S',
    'D', 'F', 'G', 'H', 'J', 'K', 'L', VK_OEM_1, VK_OEM_7, VK_OEM_3, VK_SHIFT, VK_OEM_5, 'Z', 'X', 'C', 'V',
    'B', 'N', 'M', VK_OEM_COMMA, VK_OEM_PERIOD, VK_OEM_2, VK_SHIFT, VK_MULTIPLY, VK_MENU, VK_SPACE, VK_CAPITAL, VK_F1, VK_F2, VK_F3, VK_F4, VK_F5,
    VK_F6, VK_F7, VK_F8, VK_F9, VK_F10, VK_NUMLOCK, VK_SCROLL, VK_HOME, VK_UP, VK_PRIOR, VK_SUBTRACT, VK_LEFT, VK_CLEAR, VK_RIGHT, VK_ADD, VK_END,
    VK_DOWN, VK_NEXT, VK_INSERT, VK_DELETE, 0, 0, VK_OEM_102, VK_F11, VK_F12,
};

/* the BIOS's scan codes for keys with Shift/Ctrl/Alt (54h-A6h) */
static const u8 vk_ext[0x53] = {
    VK_F1, VK_F2, VK_F3, VK_F4, VK_F5, VK_F6, VK_F7, VK_F8, VK_F9, VK_F10,                 /* 54 Shift */
    VK_F1, VK_F2, VK_F3, VK_F4, VK_F5, VK_F6, VK_F7, VK_F8, VK_F9, VK_F10,                 /* 5E Ctrl */
    VK_F1, VK_F2, VK_F3, VK_F4, VK_F5, VK_F6, VK_F7, VK_F8, VK_F9, VK_F10,                 /* 68 Alt */
    VK_SNAPSHOT, VK_LEFT, VK_RIGHT, VK_END, VK_NEXT, VK_HOME,                              /* 72 */
    '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', VK_OEM_MINUS, VK_OEM_PLUS, VK_PRIOR, /* 78 Alt */
    VK_F11, VK_F12, VK_F11, VK_F12, VK_F11, VK_F12, VK_F11, VK_F12,                        /* 85 */
    VK_UP, VK_SUBTRACT, VK_CLEAR, VK_ADD, VK_DOWN, VK_INSERT, VK_DELETE, VK_TAB, VK_DIVIDE, VK_MULTIPLY, /* 8D Ctrl */
    VK_HOME, VK_UP, VK_PRIOR, 0, VK_LEFT, 0, VK_RIGHT, 0, VK_END, VK_DOWN, VK_NEXT, VK_INSERT, VK_DELETE, /* 97 Alt */
    VK_DIVIDE, VK_TAB, VK_RETURN,                                                          /* A4 */
};

static DWORD shift_state(void)
{
    struct rm r = { 0 };
    r.eax = 0x1200;
    rm_int(0x16, &r);
    u8 lo = (u8)r.eax, hi = (u8)(r.eax >> 8);
    DWORD s = 0;
    if (lo & 3) s |= SHIFT_PRESSED;
    if (hi & 1) s |= LEFT_CTRL_PRESSED;
    if (hi & 4) s |= RIGHT_CTRL_PRESSED;
    if (hi & 2) s |= LEFT_ALT_PRESSED;
    if (hi & 8) s |= RIGHT_ALT_PRESSED;
    if ((lo & 4) && !(hi & 5)) s |= LEFT_CTRL_PRESSED;
    if ((lo & 8) && !(hi & 0xA)) s |= LEFT_ALT_PRESSED;
    if (lo & 0x10) s |= SCROLLLOCK_ON;
    if (lo & 0x20) s |= NUMLOCK_ON;
    if (lo & 0x40) s |= CAPSLOCK_ON;
    return s;
}

static void q_add(const INPUT_RECORD *ir)
{
    if (qn < QMAX)
        q[qn++] = *ir;
}

static void q_drop(u32 n)
{
    if (n > qn)
        n = qn;
    memmove(q, q + n, (qn - n) * sizeof *q);
    qn -= n;
}

/* Ctrl+C / Ctrl+Break: the handlers, newest first, then the default. */
static void ctrl_event(DWORD ev)
{
    if (ev == CTRL_C_EVENT && ignore_ctrl_c)
        return;
    for (u32 i = nhandlers; i-- > 0;)
        if (handlers[i](ev))
            return;
    ExitProcess(STATUS_CONTROL_C_EXIT);
}

static void key_record(u8 scan, u8 ascii, DWORD state)
{
    INPUT_RECORD ir;
    memset(&ir, 0, sizeof ir);
    ir.EventType = KEY_EVENT;
    KEY_EVENT_RECORD *k = &ir.Event.KeyEvent;
    u8 vk = 0;
    if (ascii == 0xE0 && scan) {    /* grey keys of the enhanced keyboard */
        ascii = 0;
        state |= ENHANCED_KEY;
    } else if (scan == 0xE0) {      /* keypad Enter and / */
        scan = ascii == '/' ? 0x35 : 0x1C;
        vk = ascii == '/' ? VK_DIVIDE : VK_RETURN;
        state |= ENHANCED_KEY;
    }
    if (!vk)
        vk = scan < sizeof vk_main ? vk_main[scan] :
             scan >= 0x54 && scan - 0x54u < sizeof vk_ext ? vk_ext[scan - 0x54] : 0;
    if (scan >= 0x47 && scan <= 0x53 && ascii >= '0' && ascii <= '9')
        vk = (u8)(VK_NUMPAD0 + ascii - '0');
    if (scan == 0x53 && ascii == '.')
        vk = VK_DECIMAL;
    k->bKeyDown = TRUE;
    k->wRepeatCount = 1;
    k->wVirtualKeyCode = vk;
    k->wVirtualScanCode = scan;
    k->uChar.AsciiChar = (CHAR)ascii;
    k->dwControlKeyState = state;
    if (ascii == 3 && (in_mode & ENABLE_PROCESSED_INPUT)) {
        ctrl_event(CTRL_C_EVENT);
        return;
    }
    q_add(&ir);
    k->bKeyDown = FALSE;            /* the BIOS has no key-up: send one at once */
    q_add(&ir);
}

/* Move what the keyboard and mouse have into the queue. */
static void pump(void)
{
    for (;;) {
        struct rm r = { 0 };
        r.eax = 0x1100;
        rm_int(0x16, &r);
        if (r.flags & 0x40)         /* ZF: nothing */
            break;
        DWORD st = shift_state();
        r.eax = 0x1000;
        rm_int(0x16, &r);
        if (qn + 2 > QMAX)
            break;
        key_record((u8)(r.eax >> 8), (u8)r.eax, st);
    }
    if (mouse_buttons && (in_mode & ENABLE_MOUSE_INPUT) && qn < QMAX) {
        struct rm r = { 0 };
        r.eax = 3;
        rm_int(0x33, &r);
        u16 x = (u16)(r.ecx / 8), y = (u16)(r.edx / 8), b = (u16)(r.ebx & 7);
        if (x != m_x || y != m_y || b != m_b) {
            INPUT_RECORD ir;
            memset(&ir, 0, sizeof ir);
            ir.EventType = MOUSE_EVENT;
            MOUSE_EVENT_RECORD *m = &ir.Event.MouseEvent;
            m->dwMousePosition.X = (SHORT)x;
            m->dwMousePosition.Y = (SHORT)y;
            m->dwButtonState = (b & 1 ? FROM_LEFT_1ST_BUTTON_PRESSED : 0) |
                               (b & 2 ? RIGHTMOST_BUTTON_PRESSED : 0) |
                               (b & 4 ? FROM_LEFT_2ND_BUTTON_PRESSED : 0);
            m->dwEventFlags = b == m_b ? MOUSE_MOVED : 0;
            m->dwControlKeyState = shift_state();
            m_x = x; m_y = y; m_b = b;
            q_add(&ir);
        }
    }
}

/* waiting for input: other threads and processes run meanwhile (a
 * console program that waits for a key does not stop the system) */
static void idle(void)
{
    k32_wait(50, 1);
}

/* The next key-down character from the queue (waiting for it); key-ups and
 * other events are dropped, as a cooked read does. */
static int next_char(int wait, u8 *c, KEY_EVENT_RECORD *key)
{
    for (;;) {
        pump();
        while (qn) {
            INPUT_RECORD ir = q[0];
            q_drop(1);
            if (ir.EventType == KEY_EVENT && ir.Event.KeyEvent.bKeyDown) {
                *key = ir.Event.KeyEvent;
                *c = (u8)ir.Event.KeyEvent.uChar.AsciiChar;
                if (*c || !(in_mode & ENABLE_LINE_INPUT))
                    return 1;
            }
        }
        if (!wait)
            return 0;
        idle();
    }
}

static void echo(const char *s, u32 n)
{
    struct sb *b = sb_get(active);
    if (b && (in_mode & ENABLE_ECHO_INPUT))
        write_oem(b, (const u8 *)s, n);
}

/* ReadConsoleA/ReadFile: a cooked line, or raw characters. */
static BOOL read_chars(char *buf, DWORD n, DWORD *got)
{
    u32 k = 0;
    if (in_mode & ENABLE_LINE_INPUT) {
        if (line_pos >= line_n) {
            line_n = line_pos = 0;
            u32 maxlen = sizeof line - 2;
            for (;;) {
                u8 c;
                KEY_EVENT_RECORD key;
                next_char(1, &c, &key);
                if (c == '\r') {
                    line[line_n++] = '\r';
                    line[line_n++] = '\n';
                    echo("\r\n", 2);
                    break;
                }
                if (c == '\b') {
                    if (line_n) {
                        line_n--;
                        echo("\b \b", 3);
                    }
                    continue;
                }
                if (c == 27) {      /* Esc: the line again from the start */
                    while (line_n) {
                        line_n--;
                        echo("\b \b", 3);
                    }
                    continue;
                }
                if (c == 26 && !line_n) { /* Ctrl+Z alone: end of file */
                    line[line_n++] = 26;
                    break;
                }
                if (line_n < maxlen && (c >= ' ' || c == '\t' || c > 0x7F)) {
                    line[line_n++] = (char)c;
                    echo((const char *)&c, 1);
                }
            }
            if (line_n == 1 && line[0] == 26)
                line_n = 0;
        }
        while (k < n && line_pos < line_n)
            buf[k++] = line[line_pos++];
    } else {
        u8 c;
        KEY_EVENT_RECORD key;
        if (n) {
            next_char(1, &c, &key);
            buf[k++] = (char)c;
            while (k < n && next_char(0, &c, &key))
                buf[k++] = (char)c;
        }
    }
    if (got)
        *got = k;
    return TRUE;
}

/* ------------------------------------------------- api.c helpers */

static int std_is_console(u32 dos_h, int out)
{
    struct rm r = { 0 };
    r.eax = 0x4400;
    r.ebx = dos_h;
    if (dos(&r))
        return 0;
    u32 dx = r.edx & 0xFFFF;
    return (dx & 0x80) && (dx & (out ? 2 : 1));
}

static void con_setup(void)
{
    probe_screen();
    memset(sbs, 0, sizeof sbs);
    /* buffer 0 without the heap: it is created after the program is
     * loaded, so it does not take the program's image base */
    active = 0;
    struct sb *b = &sbs[0];
    b->used = 1;
    b->w = vid_w;
    b->h = vid_h;
    b->attr = 0x07;
    b->mode = ENABLE_PROCESSED_OUTPUT | ENABLE_WRAP_AT_EOL_OUTPUT;
    b->ci.dwSize = 12;
    b->ci.bVisible = TRUE;
    if (text_ok) {
        u16 pos = bda16(0x50 + vid_page * 2u);
        u16 shape = bda16(0x60);
        u16 *vid = (u16 *)low(vid_base);
        b->attr = (u16)(vid[(u32)(pos >> 8) * vid_w + (pos & 0xFF)] >> 8);
        if (!b->attr)
            b->attr = 0x07;
        b->mem = vid;
        b->onscreen = 1;
        b->cpos.X = (SHORT)(pos & 0xFF);
        b->cpos.Y = (SHORT)(pos >> 8);
        if (b->cpos.X >= b->w) b->cpos.X = 0;
        if (b->cpos.Y >= b->h) b->cpos.Y = (SHORT)(b->h - 1);
        b->ci.bVisible = !(shape & 0x2000);
        u32 lines = (u32)(shape & 0x1F) - ((shape >> 8) & 0x1F) + 1;
        b->ci.dwSize = lines > 0 && lines <= char_h ? lines * 100 / char_h : 12;
        if (b->ci.dwSize < 1)
            b->ci.dwSize = 1;
    }
    struct rm r = { 0 };
    r.eax = 0x6601;
    if (!dos(&r) && ((r.ebx & 0xFFFF) == 437 || (r.ebx & 0xFFFF) == 866))
        cp_in = cp_out = r.ebx & 0xFFFF;
    /* is there a mouse driver? (the vector must be set before INT 33h) */
    /* The interrupt table is below W32RUN's null-pointer guard. Ask the
     * DPMI host for the real-mode vector instead of reading it through DS. */
    u32 vec_fn = 0x0200, vec_seg, vec_off;
    __asm__ volatile("int $0x31"
                     : "+a"(vec_fn), "=c"(vec_seg), "=d"(vec_off)
                     : "b"(0x33)
                     : "memory", "cc");
    u32 v33 = ((vec_seg & 0xFFFF) << 16) | (vec_off & 0xFFFF);
    if (v33 && (v33 >> 16) != 0xF000) {
        r.eax = 0x0021;             /* software reset: no screen side effects */
        r.ebx = 0;
        rm_int(0x33, &r);
        if ((r.eax & 0xFFFF) == 0xFFFF) {
            mouse_buttons = (r.ebx & 0xFFFF) == 0xFFFF ? 2 : (int)(r.ebx & 0xFFFF);
            r.eax = 3;
            rm_int(0x33, &r);
            m_x = (u16)(r.ecx / 8); m_y = (u16)(r.edx / 8); m_b = (u16)(r.ebx & 7);
        }
    }
}

void con_init(void)
{
    con_setup();
}

/* Handles 0-2: console handles where DOS has the console device. */
HANDLE con_std(u32 i)
{
    if (!std_is_console(i, i != 0))
        return NULL;
    return con_handle(i == 0 ? OBJ_INPUT : active);
}

void con_exit(void)
{
    if (active != 0 && sbs[0].used && text_ok) {
        sb_show(active, 0);
        active = 0;
        sb_show(0, 1);
    }
    sync_cursor();
}

HANDLE con_open(const char *name, DWORD access)
{
    int in = !stricmp_(name, "CONIN$") || (!stricmp_(name, "CON") && !(access & GENERIC_WRITE));
    return con_handle(in ? OBJ_INPUT : active);
}

BOOL con_read_file(int obj, void *buf, DWORD n, DWORD *got)
{
    if (obj != OBJ_INPUT) {
        SETERR(ERROR_INVALID_HANDLE);
        return FALSE;
    }
    return read_chars(buf, n, got);
}

BOOL con_write_file(int obj, const void *buf, DWORD n, DWORD *put)
{
    struct sb *b = sb_get(obj);
    if (!b)
        return FALSE;
    write_oem(b, buf, n);
    if (put)
        *put = n;
    return TRUE;
}

void con_close(int obj)
{
    (void)obj;                      /* buffers live until FreeConsole */
}

/* ---------------------------------------------------- the console API */

EXPORT BOOL WINAPI AllocConsole(void)
{
    if (!freed) {
        SETERR(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    freed = 0;
    con_setup();
    return TRUE;
}

EXPORT BOOL WINAPI FreeConsole(void)
{
    con_exit();
    freed = 1;
    return TRUE;
}

EXPORT HANDLE WINAPI CreateConsoleScreenBuffer(DWORD access, DWORD share, const SECURITY_ATTRIBUTES *sa,
                                               DWORD flags, LPVOID data)
{
    (void)access; (void)share; (void)sa; (void)data;
    if (flags != CONSOLE_TEXTMODE_BUFFER) {
        SETERR(ERROR_INVALID_PARAMETER);
        return INVALID_HANDLE_VALUE;
    }
    int i = sb_new(vid_w, vid_h, 0x07);
    if (i < 0) {
        SETERR(ERROR_NOT_ENOUGH_MEMORY);
        return INVALID_HANDLE_VALUE;
    }
    return con_handle(i);
}

EXPORT BOOL WINAPI SetConsoleActiveScreenBuffer(HANDLE h)
{
    struct sb *b = sb_of(h);
    if (!b)
        return FALSE;
    int i = (int)(b - sbs);
    if (i != active) {
        sb_show(active, 0);
        active = i;
        sb_show(i, 1);
        sync_cursor();
        sync_shape();
    }
    return TRUE;
}

EXPORT BOOL WINAPI GetConsoleScreenBufferInfo(HANDLE h, PCONSOLE_SCREEN_BUFFER_INFO info)
{
    struct sb *b = sb_of(h);
    if (!b)
        return FALSE;
    info->dwSize.X = (SHORT)b->w;
    info->dwSize.Y = (SHORT)b->h;
    info->dwCursorPosition = b->cpos;
    info->wAttributes = b->attr;
    info->srWindow.Left = 0;
    info->srWindow.Top = 0;
    info->srWindow.Right = (SHORT)(b->w - 1);
    info->srWindow.Bottom = (SHORT)(b->h - 1);
    info->dwMaximumWindowSize = info->dwSize;
    return TRUE;
}

/* Sizes: 80 columns and 25, 43 or 50 rows (the text modes of a VGA/EGA);
 * for the buffer on screen the VM's mode changes. */
EXPORT BOOL WINAPI SetConsoleScreenBufferSize(HANDLE h, COORD size)
{
    struct sb *b = sb_of(h);
    if (!b)
        return FALSE;
    if (size.X == b->w && size.Y == b->h)
        return TRUE;
    if (size.X != 80 || (size.Y != 25 && size.Y != 43 && size.Y != 50)) {
        SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    u32 n = 80u * (u32)size.Y;
    u16 *m = heap_cells(n, b->attr);
    if (!m) {
        SETERR(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    for (u32 y = 0; y < (u32)size.Y && y < b->h; y++)
        for (u32 x = 0; x < 80 && x < b->w; x++)
            m[y * 80 + x] = *cell(b, x, y);
    int on = b->onscreen;
    if (!on)
        HeapFree(W98RW_SharedHeap(), 0, b->mem);
    b->mem = m;
    b->onscreen = 0;
    b->w = 80;
    b->h = (u16)size.Y;
    if (on) {
        int10(0x0003, 0, 0, 0);     /* 80x25, then the 8x14 or 8x8 font */
        if (size.Y == 43)
            int10(0x1111, 0, 0, 0);
        else if (size.Y == 50)
            int10(0x1112, 0, 0, 0);
        probe_screen();
        sb_show((int)(b - sbs), 1);
        sync_shape();
    }
    if (b->cpos.Y >= b->h)
        b->cpos.Y = (SHORT)(b->h - 1);
    if (on)
        sync_cursor();
    return TRUE;
}

EXPORT BOOL WINAPI SetConsoleWindowInfo(HANDLE h, BOOL abs, const SMALL_RECT *r)
{
    struct sb *b = sb_of(h);
    if (!b)
        return FALSE;
    /* the window is always the whole buffer */
    if (abs && r->Left == 0 && r->Top == 0 && r->Right == b->w - 1 && r->Bottom == b->h - 1)
        return TRUE;
    if (!abs && !r->Left && !r->Top && !r->Right && !r->Bottom)
        return TRUE;
    SETERR(ERROR_INVALID_PARAMETER);
    return FALSE;
}

EXPORT COORD WINAPI GetLargestConsoleWindowSize(HANDLE h)
{
    (void)h;
    COORD c = { 80, 50 };
    return c;
}

EXPORT BOOL WINAPI SetConsoleCursorPosition(HANDLE h, COORD c)
{
    struct sb *b = sb_of(h);
    if (!b)
        return FALSE;
    if (c.X < 0 || c.Y < 0 || c.X >= b->w || c.Y >= b->h) {
        SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    b->cpos = c;
    if (b == &sbs[active])
        sync_cursor();
    return TRUE;
}

EXPORT BOOL WINAPI GetConsoleCursorInfo(HANDLE h, PCONSOLE_CURSOR_INFO ci)
{
    struct sb *b = sb_of(h);
    if (!b)
        return FALSE;
    *ci = b->ci;
    return TRUE;
}

EXPORT BOOL WINAPI SetConsoleCursorInfo(HANDLE h, const CONSOLE_CURSOR_INFO *ci)
{
    struct sb *b = sb_of(h);
    if (!b)
        return FALSE;
    if (ci->dwSize < 1 || ci->dwSize > 100) {
        SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    b->ci = *ci;
    if (b == &sbs[active])
        sync_shape();
    return TRUE;
}

EXPORT BOOL WINAPI SetConsoleTextAttribute(HANDLE h, WORD a)
{
    struct sb *b = sb_of(h);
    if (!b)
        return FALSE;
    b->attr = a & 0xFF;
    return TRUE;
}

/* Runs of cells from a position on, line after line, to the buffer's end. */
static u32 run_len(struct sb *b, COORD c, DWORD n)
{
    if (c.X < 0 || c.Y < 0 || c.X >= b->w || c.Y >= b->h)
        return 0;
    u32 left = (u32)b->w * b->h - ((u32)c.Y * b->w + (u32)c.X);
    return n < left ? n : left;
}

static u16 *run_at(struct sb *b, COORD c) { return cell(b, (u32)c.X, (u32)c.Y); }

EXPORT BOOL WINAPI FillConsoleOutputCharacterA(HANDLE h, CHAR ch, DWORD n, COORD c, LPDWORD done)
{
    struct sb *b = sb_of(h);
    if (!b)
        return FALSE;
    u32 k = run_len(b, c, n);
    u16 *p = run_at(b, c);
    for (u32 i = 0; i < k; i++)
        p[i] = (u16)((p[i] & 0xFF00) | (u8)ch);
    if (done)
        *done = k;
    return TRUE;
}

EXPORT BOOL WINAPI FillConsoleOutputCharacterW(HANDLE h, WCHAR ch, DWORD n, COORD c, LPDWORD done)
{
    return FillConsoleOutputCharacterA(h, (CHAR)to_oem(cp_out, ch), n, c, done);
}

EXPORT BOOL WINAPI FillConsoleOutputAttribute(HANDLE h, WORD a, DWORD n, COORD c, LPDWORD done)
{
    struct sb *b = sb_of(h);
    if (!b)
        return FALSE;
    u32 k = run_len(b, c, n);
    u16 *p = run_at(b, c);
    for (u32 i = 0; i < k; i++)
        p[i] = (u16)((p[i] & 0xFF) | (a & 0xFF) << 8);
    if (done)
        *done = k;
    return TRUE;
}

EXPORT BOOL WINAPI WriteConsoleOutputCharacterA(HANDLE h, LPCSTR s, DWORD n, COORD c, LPDWORD done)
{
    struct sb *b = sb_of(h);
    if (!b)
        return FALSE;
    u32 k = run_len(b, c, n);
    u16 *p = run_at(b, c);
    for (u32 i = 0; i < k; i++)
        p[i] = (u16)((p[i] & 0xFF00) | (u8)s[i]);
    if (done)
        *done = k;
    return TRUE;
}

EXPORT BOOL WINAPI WriteConsoleOutputCharacterW(HANDLE h, LPCWSTR s, DWORD n, COORD c, LPDWORD done)
{
    struct sb *b = sb_of(h);
    if (!b)
        return FALSE;
    u32 k = run_len(b, c, n);
    u16 *p = run_at(b, c);
    for (u32 i = 0; i < k; i++)
        p[i] = (u16)((p[i] & 0xFF00) | to_oem(cp_out, s[i]));
    if (done)
        *done = k;
    return TRUE;
}

EXPORT BOOL WINAPI WriteConsoleOutputAttribute(HANDLE h, const WORD *a, DWORD n, COORD c, LPDWORD done)
{
    struct sb *b = sb_of(h);
    if (!b)
        return FALSE;
    u32 k = run_len(b, c, n);
    u16 *p = run_at(b, c);
    for (u32 i = 0; i < k; i++)
        p[i] = (u16)((p[i] & 0xFF) | (a[i] & 0xFF) << 8);
    if (done)
        *done = k;
    return TRUE;
}

EXPORT BOOL WINAPI ReadConsoleOutputCharacterA(HANDLE h, LPSTR s, DWORD n, COORD c, LPDWORD done)
{
    struct sb *b = sb_of(h);
    if (!b)
        return FALSE;
    u32 k = run_len(b, c, n);
    u16 *p = run_at(b, c);
    for (u32 i = 0; i < k; i++)
        s[i] = (CHAR)(u8)p[i];
    if (done)
        *done = k;
    return TRUE;
}

EXPORT BOOL WINAPI ReadConsoleOutputCharacterW(HANDLE h, LPWSTR s, DWORD n, COORD c, LPDWORD done)
{
    struct sb *b = sb_of(h);
    if (!b)
        return FALSE;
    u32 k = run_len(b, c, n);
    u16 *p = run_at(b, c);
    for (u32 i = 0; i < k; i++)
        s[i] = to_uni(cp_out, (u8)p[i]);
    if (done)
        *done = k;
    return TRUE;
}

EXPORT BOOL WINAPI ReadConsoleOutputAttribute(HANDLE h, LPWORD a, DWORD n, COORD c, LPDWORD done)
{
    struct sb *b = sb_of(h);
    if (!b)
        return FALSE;
    u32 k = run_len(b, c, n);
    u16 *p = run_at(b, c);
    for (u32 i = 0; i < k; i++)
        a[i] = p[i] >> 8;
    if (done)
        *done = k;
    return TRUE;
}

/* WriteConsoleOutput/ReadConsoleOutput: a rectangle of CHAR_INFOs. */
static BOOL rect_io(HANDLE h, CHAR_INFO *buf, COORD bsize, COORD bpos, PSMALL_RECT rg, int wr, int wide)
{
    struct sb *b = sb_of(h);
    if (!b)
        return FALSE;
    int l = rg->Left, t = rg->Top, r = rg->Right, bt = rg->Bottom;
    if (l < 0) { bpos.X = (SHORT)(bpos.X - l); l = 0; }
    if (t < 0) { bpos.Y = (SHORT)(bpos.Y - t); t = 0; }
    if (r >= b->w) r = b->w - 1;
    if (bt >= b->h) bt = b->h - 1;
    if (r - l + 1 > bsize.X - bpos.X) r = l + bsize.X - bpos.X - 1;
    if (bt - t + 1 > bsize.Y - bpos.Y) bt = t + bsize.Y - bpos.Y - 1;
    if (r < l || bt < t || bpos.X < 0 || bpos.Y < 0) {
        rg->Right = (SHORT)(rg->Left - 1);
        rg->Bottom = (SHORT)(rg->Top - 1);
        return TRUE;
    }
    for (int y = t; y <= bt; y++)
        for (int x = l; x <= r; x++) {
            CHAR_INFO *ci = &buf[(bpos.Y + y - t) * bsize.X + bpos.X + x - l];
            u16 *p = cell(b, (u32)x, (u32)y);
            if (wr) {
                u8 ch = wide ? to_oem(cp_out, ci->Char.UnicodeChar) : (u8)ci->Char.AsciiChar;
                *p = (u16)((ci->Attributes & 0xFF) << 8 | ch);
            } else {
                if (wide)
                    ci->Char.UnicodeChar = to_uni(cp_out, (u8)*p);
                else {
                    ci->Char.UnicodeChar = 0;
                    ci->Char.AsciiChar = (CHAR)(u8)*p;
                }
                ci->Attributes = *p >> 8;
            }
        }
    rg->Left = (SHORT)l; rg->Top = (SHORT)t; rg->Right = (SHORT)r; rg->Bottom = (SHORT)bt;
    return TRUE;
}

EXPORT BOOL WINAPI WriteConsoleOutputA(HANDLE h, const CHAR_INFO *buf, COORD bs, COORD bp, PSMALL_RECT rg)
{
    return rect_io(h, (CHAR_INFO *)buf, bs, bp, rg, 1, 0);
}

EXPORT BOOL WINAPI WriteConsoleOutputW(HANDLE h, const CHAR_INFO *buf, COORD bs, COORD bp, PSMALL_RECT rg)
{
    return rect_io(h, (CHAR_INFO *)buf, bs, bp, rg, 1, 1);
}

EXPORT BOOL WINAPI ReadConsoleOutputA(HANDLE h, PCHAR_INFO buf, COORD bs, COORD bp, PSMALL_RECT rg)
{
    return rect_io(h, buf, bs, bp, rg, 0, 0);
}

EXPORT BOOL WINAPI ReadConsoleOutputW(HANDLE h, PCHAR_INFO buf, COORD bs, COORD bp, PSMALL_RECT rg)
{
    return rect_io(h, buf, bs, bp, rg, 0, 1);
}

static BOOL scroll(HANDLE h, const SMALL_RECT *src, const SMALL_RECT *clip, COORD dst, u16 fill)
{
    struct sb *b = sb_of(h);
    if (!b)
        return FALSE;
    int l = src->Left, t = src->Top, r = src->Right, bt = src->Bottom;
    int cl = 0, ct = 0, cr = b->w - 1, cb = b->h - 1;
    if (clip) {
        if (clip->Left > cl) cl = clip->Left;
        if (clip->Top > ct) ct = clip->Top;
        if (clip->Right < cr) cr = clip->Right;
        if (clip->Bottom < cb) cb = clip->Bottom;
    }
    if (l < 0) l = 0;
    if (t < 0) t = 0;
    if (r >= b->w) r = b->w - 1;
    if (bt >= b->h) bt = b->h - 1;
    if (r < l || bt < t)
        return TRUE;
    u32 w = (u32)(r - l + 1), hh = (u32)(bt - t + 1);
    u16 *tmp = HeapAlloc(GetProcessHeap(), 0, w * hh * 2);
    if (!tmp) {
        SETERR(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    for (u32 y = 0; y < hh; y++)
        for (u32 x = 0; x < w; x++)
            tmp[y * w + x] = *cell(b, (u32)l + x, (u32)t + y);
    for (int y = t; y <= bt; y++)       /* the source, clipped, gets the fill */
        for (int x = l; x <= r; x++)
            if (x >= cl && x <= cr && y >= ct && y <= cb)
                *cell(b, (u32)x, (u32)y) = fill;
    for (u32 y = 0; y < hh; y++)
        for (u32 x = 0; x < w; x++) {
            int dx = dst.X + (int)x, dy = dst.Y + (int)y;
            if (dx >= cl && dx <= cr && dy >= ct && dy <= cb)
                *cell(b, (u32)dx, (u32)dy) = tmp[y * w + x];
        }
    HeapFree(GetProcessHeap(), 0, tmp);
    return TRUE;
}

EXPORT BOOL WINAPI ScrollConsoleScreenBufferA(HANDLE h, const SMALL_RECT *src, const SMALL_RECT *clip,
                                              COORD dst, const CHAR_INFO *fill)
{
    return scroll(h, src, clip, dst, (u16)((fill->Attributes & 0xFF) << 8 | (u8)fill->Char.AsciiChar));
}

EXPORT BOOL WINAPI ScrollConsoleScreenBufferW(HANDLE h, const SMALL_RECT *src, const SMALL_RECT *clip,
                                              COORD dst, const CHAR_INFO *fill)
{
    return scroll(h, src, clip, dst, (u16)((fill->Attributes & 0xFF) << 8 | to_oem(cp_out, fill->Char.UnicodeChar)));
}

EXPORT BOOL WINAPI WriteConsoleA(HANDLE h, const VOID *buf, DWORD n, LPDWORD put, LPVOID res)
{
    (void)res;
    int o = con_obj(h);
    if (o < 0)                      /* not a console: a redirected handle */
        return WriteFile(h, buf, n, put, NULL);
    return con_write_file(o, buf, n, put);
}

EXPORT BOOL WINAPI WriteConsoleW(HANDLE h, const VOID *buf, DWORD n, LPDWORD put, LPVOID res)
{
    (void)res;
    struct sb *b = sb_of(h);
    if (!b)
        return FALSE;
    const WCHAR *w = buf;
    u8 tmp[128];
    for (DWORD i = 0; i < n;) {
        u32 k = 0;
        while (k < sizeof tmp && i < n)
            tmp[k++] = to_oem(cp_out, w[i++]);
        write_oem(b, tmp, k);
    }
    if (put)
        *put = n;
    return TRUE;
}

EXPORT BOOL WINAPI ReadConsoleA(HANDLE h, LPVOID buf, DWORD n, LPDWORD got, LPVOID res)
{
    (void)res;
    int o = con_obj(h);
    if (o < 0)
        return ReadFile(h, buf, n, got, NULL);
    return con_read_file(o, buf, n, got);
}

EXPORT BOOL WINAPI ReadConsoleW(HANDLE h, LPVOID buf, DWORD n, LPDWORD got, LPVOID res)
{
    (void)res;
    if (con_obj(h) != OBJ_INPUT) {
        SETERR(ERROR_INVALID_HANDLE);
        return FALSE;
    }
    char tmp[256];
    DWORD k = 0;
    if (!read_chars(tmp, n < sizeof tmp ? n : sizeof tmp, &k))
        return FALSE;
    for (DWORD i = 0; i < k; i++)
        ((WCHAR *)buf)[i] = to_uni(cp_in, (u8)tmp[i]);
    if (got)
        *got = k;
    return TRUE;
}

static BOOL input_ok(HANDLE h)
{
    if (con_obj(h) == OBJ_INPUT)
        return TRUE;
    SETERR(ERROR_INVALID_HANDLE);
    return FALSE;
}

static void rec_to_wide(INPUT_RECORD *ir)
{
    if (ir->EventType == KEY_EVENT) {
        u8 c = (u8)ir->Event.KeyEvent.uChar.AsciiChar;
        ir->Event.KeyEvent.uChar.UnicodeChar = to_uni(cp_in, c);
    }
}

static BOOL peek_read(HANDLE h, PINPUT_RECORD buf, DWORD n, LPDWORD got, int remove, int wide)
{
    if (!input_ok(h))
        return FALSE;
    pump();
    while (remove && !qn && n) {    /* ReadConsoleInput waits for one */
        idle();
        pump();
    }
    u32 k = n < qn ? n : qn;
    for (u32 i = 0; i < k; i++) {
        buf[i] = q[i];
        if (buf[i].EventType == KEY_EVENT)
            buf[i].Event.KeyEvent.uChar.UnicodeChar = (u8)q[i].Event.KeyEvent.uChar.AsciiChar;
        if (wide)
            rec_to_wide(&buf[i]);
    }
    if (remove)
        q_drop(k);
    if (got)
        *got = k;
    return TRUE;
}

EXPORT BOOL WINAPI PeekConsoleInputA(HANDLE h, PINPUT_RECORD b, DWORD n, LPDWORD got) { return peek_read(h, b, n, got, 0, 0); }
EXPORT BOOL WINAPI PeekConsoleInputW(HANDLE h, PINPUT_RECORD b, DWORD n, LPDWORD got) { return peek_read(h, b, n, got, 0, 1); }
EXPORT BOOL WINAPI ReadConsoleInputA(HANDLE h, PINPUT_RECORD b, DWORD n, LPDWORD got) { return peek_read(h, b, n, got, 1, 0); }
EXPORT BOOL WINAPI ReadConsoleInputW(HANDLE h, PINPUT_RECORD b, DWORD n, LPDWORD got) { return peek_read(h, b, n, got, 1, 1); }

static BOOL write_input(HANDLE h, const INPUT_RECORD *buf, DWORD n, LPDWORD put, int wide)
{
    if (!input_ok(h))
        return FALSE;
    DWORD k = 0;
    for (; k < n && qn < QMAX; k++) {
        INPUT_RECORD ir = buf[k];
        if (ir.EventType == KEY_EVENT) {
            u8 c = wide ? to_oem(cp_in, ir.Event.KeyEvent.uChar.UnicodeChar)
                        : (u8)ir.Event.KeyEvent.uChar.AsciiChar;
            ir.Event.KeyEvent.uChar.UnicodeChar = c;
            if (c == 3 && ir.Event.KeyEvent.bKeyDown && (in_mode & ENABLE_PROCESSED_INPUT)) {
                ctrl_event(CTRL_C_EVENT);
                continue;
            }
        }
        q_add(&ir);
    }
    if (put)
        *put = k;
    return TRUE;
}

EXPORT BOOL WINAPI WriteConsoleInputA(HANDLE h, const INPUT_RECORD *b, DWORD n, LPDWORD put) { return write_input(h, b, n, put, 0); }
EXPORT BOOL WINAPI WriteConsoleInputW(HANDLE h, const INPUT_RECORD *b, DWORD n, LPDWORD put) { return write_input(h, b, n, put, 1); }

EXPORT BOOL WINAPI GetNumberOfConsoleInputEvents(HANDLE h, LPDWORD n)
{
    if (!input_ok(h))
        return FALSE;
    pump();
    *n = qn;
    return TRUE;
}

EXPORT BOOL WINAPI FlushConsoleInputBuffer(HANDLE h)
{
    if (!input_ok(h))
        return FALSE;
    for (;;) {                      /* what the BIOS has goes too */
        struct rm r = { 0 };
        r.eax = 0x1100;
        rm_int(0x16, &r);
        if (r.flags & 0x40)
            break;
        r.eax = 0x1000;
        rm_int(0x16, &r);
    }
    qn = 0;
    line_n = line_pos = 0;
    return TRUE;
}

EXPORT BOOL WINAPI GetNumberOfConsoleMouseButtons(LPDWORD n)
{
    *n = (DWORD)mouse_buttons;
    return TRUE;
}

EXPORT BOOL WINAPI GetConsoleMode(HANDLE h, LPDWORD mode)
{
    int o = con_obj(h);
    if (o == OBJ_INPUT) {
        *mode = in_mode;
        return TRUE;
    }
    struct sb *b = sb_of(h);
    if (!b)
        return FALSE;
    *mode = b->mode;
    return TRUE;
}

EXPORT BOOL WINAPI SetConsoleMode(HANDLE h, DWORD mode)
{
    int o = con_obj(h);
    if (o == OBJ_INPUT) {
        if ((mode & ENABLE_ECHO_INPUT) && !(mode & ENABLE_LINE_INPUT)) {
            SETERR(ERROR_INVALID_PARAMETER);
            return FALSE;
        }
        in_mode = mode;
        return TRUE;
    }
    struct sb *b = sb_of(h);
    if (!b)
        return FALSE;
    b->mode = mode & (ENABLE_PROCESSED_OUTPUT | ENABLE_WRAP_AT_EOL_OUTPUT);
    return TRUE;
}

EXPORT UINT WINAPI GetConsoleCP(void) { return cp_in; }
EXPORT UINT WINAPI GetConsoleOutputCP(void) { return cp_out; }

EXPORT BOOL WINAPI SetConsoleCP(UINT cp)
{
    if (cp != 437 && cp != 866) {
        SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    cp_in = cp;
    return TRUE;
}

EXPORT BOOL WINAPI SetConsoleOutputCP(UINT cp)
{
    if (cp != 437 && cp != 866) {
        SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    cp_out = cp;
    return TRUE;
}

EXPORT BOOL WINAPI SetConsoleCtrlHandler(PHANDLER_ROUTINE f, BOOL add)
{
    if (!f) {
        ignore_ctrl_c = add != 0;
        return TRUE;
    }
    if (add) {
        if (nhandlers >= sizeof handlers / sizeof *handlers) {
            SETERR(ERROR_NOT_ENOUGH_MEMORY);
            return FALSE;
        }
        handlers[nhandlers++] = f;
        return TRUE;
    }
    for (u32 i = nhandlers; i-- > 0;)
        if (handlers[i] == f) {
            memmove(&handlers[i], &handlers[i + 1], (nhandlers - i - 1) * sizeof *handlers);
            nhandlers--;
            return TRUE;
        }
    SETERR(ERROR_INVALID_PARAMETER);
    return FALSE;
}

EXPORT BOOL WINAPI GenerateConsoleCtrlEvent(DWORD ev, DWORD group)
{
    (void)group;
    if (ev != CTRL_C_EVENT && ev != CTRL_BREAK_EVENT) {
        SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    ctrl_event(ev);
    return TRUE;
}

EXPORT DWORD WINAPI GetConsoleTitleA(LPSTR s, DWORD n)
{
    u32 k = strlen(title);
    if (!n)
        return 0;
    if (k >= n)
        k = n - 1;
    memcpy(s, title, k);
    s[k] = 0;
    return k;
}

EXPORT DWORD WINAPI GetConsoleTitleW(LPWSTR s, DWORD n)
{
    u32 k = strlen(title);
    if (!n)
        return 0;
    if (k >= n)
        k = n - 1;
    for (u32 i = 0; i < k; i++)
        s[i] = (u8)title[i];
    s[k] = 0;
    return k;
}

EXPORT BOOL WINAPI SetConsoleTitleA(LPCSTR t)
{
    u32 k = strlen(t);
    if (k >= sizeof title)
        k = sizeof title - 1;
    memcpy(title, t, k);
    title[k] = 0;
    return TRUE;
}

EXPORT BOOL WINAPI SetConsoleTitleW(LPCWSTR t)
{
    u32 k = 0;
    while (t[k] && k < sizeof title - 1) {
        title[k] = t[k] < 0x80 ? (char)t[k] : '?';
        k++;
    }
    title[k] = 0;
    return TRUE;
}
