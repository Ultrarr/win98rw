/* DOSPRMPT /T, the self-test: part of dosprmpt.c, included there after
 * everything it tests. What it does is in dosprmpt.c's first comment.
 * SPDX-License-Identifier: GPL-2.0-or-later */

static void test_fail(int n, const char *what)
{
    char b[160];
    if (D) {
        wsprintfA(b, "DOSPRMPT: vm %d screen %d flags %x mode %x %dx%d\r\n", (int)vm, have_screen, scr[3], scr[0], scr[1], scr[2]);
        debug_out(b);
        for (int y = 0; is_text() && y < rows; y++) {
            int x = 0;
            for (; x < cols && x < 80; x++) {
                BYTE c = *cell_of(x, y);
                b[x] = c >= ' ' && c < 0x7F ? (char)c : '.';
            }
            lstrcpyA(b + x, "\r\n");
            debug_out(b);
        }
    }
    wsprintfA(b, "DOSPRMPT: FAIL %d: %s\r\n", n, what);
    debug_out(b);
    ExitProcess((UINT)n);
}

/* s anywhere on the screen, or (col0) at the start of a line */
static int screen_has(const char *s, int col0)
{
    if (!is_text())
        return 0;
    int n = lstrlenA(s);
    for (int y = 0; y < rows; y++)
        for (int x = 0; x + n <= cols && (!col0 || !x); x++) {
            int k = 0;
            while (k < n && *cell_of(x + k, y) == (BYTE)s[k])
                k++;
            if (k == n)
                return 1;
        }
    return 0;
}

/* Only full-screen DOS masks the yellow X on blue under the pointer. */
static void check_mouse_cell(int code)
{
    const BYTE *p = cell_of(40, 12);
    if (!(scr[3] & 1) || scr[0] != 3 || cols != 80 || rows != 25 ||
        (scr[11] & 3) != 3 || p[0] != 'X' || p[1] != ((scr[3] & 2) ? 0x61 : 0x1E))
        test_fail(code, "MOUSTEST cursor over X in mode 3");
}

/* a pixel of the window's picture (a DAC index); -1 outside */
static int gfx_px(int x, int y)
{
    if (!gfx_mode || x < 0 || y < 0 || x >= D->f_gw || y >= D->f_gh)
        return -1;
    return D->f_gfx[16 + 768 + y * D->f_gw + x];
}

static int gfx_is(int mode, int w, int h)
{
    return gfx_mode && D->f_gfx[0] == mode && D->f_gw == w && D->f_gh == h;
}

static void gfx_check(int x, int y, int want, int code)
{
    int got = gfx_px(x, y);
    if (got != want) {
        char b[96];
        wsprintfA(b, "DOSPRMPT: pixel %d, %d is %d, not %d\r\n", x, y, got, want);
        debug_out(b);
        test_fail(code, "a pixel of the picture in the window");
    }
}

/* the picture of mode 12h as GFXTEST draws it (DAC indexes of the EGA
 * palette: colour 4 -> 4, 11 -> 3Bh, 9 -> 39h, 15 -> 3Fh, 13 -> 3Dh) */
static void check_12h(int code)
{
    gfx_check(100, 5, 4, code);         /* set/reset */
    gfx_check(100, 50, 0x3B, code);     /* XOR */
    gfx_check(8, 200, 0x39, code);      /* write mode 2, bit mask F0h */
    gfx_check(12, 200, 0, code);
    gfx_check(100, 305, 4, code);       /* write mode 1 copy */
    gfx_check(100, 150, 0, code);
    for (int i = 0; i < 16; i++)        /* 81h, 20h on each of the four planes */
        gfx_check(i, 120, i == 0 || i == 7 || i == 10 ? 0x3F : 0, code);
    gfx_check(639, 479, 0x3F, code);    /* BIOS pixel */
    int yellow = 0;
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 8; x++)
            yellow += gfx_px(x, y) == 0x3E;
    if (yellow < 10)
        test_fail(code, "the BIOS's 'B' in mode 12h");
}

/* a right click in the corner */
static void right_click(void)
{
    SendMessageA(main_wnd, WM_RBUTTONDOWN, MK_RBUTTON, MAKELPARAM(1, 1));
    SendMessageA(main_wnd, WM_RBUTTONUP, 0, MAKELPARAM(1, 1));
}

static void check_rotates(int code)
{
    for (int i = 0; i < 8; i++)
        gfx_check(i, 120, i < 4 ? 0x81 : 0x20, code);
}

/* the graphics part of the self-test (GFXTEST.COM): 1 when a step is done */
static int gfx_step(int *step)
{
    switch (*step) {
    case 20:                            /* mode 4 */
        if (!gfx_is(4, 320, 200) || gfx_px(319, 199) != 0x15)
            return 0;
        gfx_check(0, 0, 0x17, 40);      /* B800:0 = E4h: colours 3, 2, 1, 0 */
        gfx_check(1, 0, 0x15, 40);
        gfx_check(2, 0, 0x13, 40);
        gfx_check(3, 0, 0, 40);
        gfx_check(10, 10, 0x17, 40);
        if (D->f_sx != 2 || D->f_sy != 2)
            test_fail(41, "320x200 is not shown at double size");
        debug_out("DOSPRMPT: mode 4 in the window\r\n");
        type_text(" ");
        *step = 21;
        return 1;
    case 21:                            /* mode 13h */
        if (!gfx_is(0x13, 320, 200) || gfx_px(0, 199) != 0xAA || !(scr[11] & 1))
            return 0;
        gfx_check(300, 150, 1, 42);
        for (int x = 20; x < 256; x += 47)
            gfx_check(x, 10, x, 42);
        gfx_check(100, 100, 0x37, 42);
        if (D->f_gfx[16 + 3] != 63 || D->f_gfx[16 + 4] || D->f_gfx[16 + 7] != 63 || D->f_gfx[16 + 6])
            test_fail(43, "the DAC in mode 13h");
        {
            int white = 0;
            for (int y = 0; y < 8; y++)
                for (int x = 0; x < 8; x++)
                    white += gfx_px(x, y) == 15;
            if (white < 8)
                test_fail(44, "the BIOS's 'A' in mode 13h");
        }
        /* the mouse: picture pixel 160, 50 is 320, 50 for INT 33h */
        vm_mouse(vm, 160, 50, 0, 0);
        vm_mouse(vm, 160, 50, 1, 0);
        vm_mouse(vm, 160, 50, 0, 0);
        debug_out("DOSPRMPT: mode 13h in the window, clicked at 160, 50\r\n");
        if (!vm_request_full(vm))
            test_fail(75, "full screen in mode 13h");
        *step = 75;
        return 1;
    case 75:
        if (!(scr[3] & 2))
            return 0;
        type_text(" ");
        *step = 76;
        return 1;
    case 76:
        if (!(scr[3] & 2) || !screen_has("GFXTEST: mouse PASS", 1))
            return 0;
        if (!vm_full(vm, FALSE))
            test_fail(76, "return from the mode 13h mouse test");
        *step = 77;
        return 1;
    case 77:
        if ((scr[3] & 2) || GetForegroundWindow() != main_wnd)
            return 0;
        type_text(" ");
        *step = 22;
        return 1;
    case 22:                            /* mode 12h */
        if (!gfx_is(0x12, 640, 480) || gfx_px(0, 479) != 0x3D)
            return 0;
        check_12h(45);
        debug_out("DOSPRMPT: mode 12h in the window\r\n");
        if (!vm_request_full(vm))
            test_fail(46, "full screen in mode 12h");
        *step = 23;
        return 1;
    case 23:
        if (!(scr[3] & 2))
            return 0;
        if (!vm_full(vm, FALSE))
            test_fail(47, "back into the window in mode 12h");
        *step = 24;
        return 1;
    case 24:
        if ((scr[3] & 2) || !gfx_is(0x12, 640, 480) || GetForegroundWindow() != main_wnd)
            return 0;
        check_12h(48);                  /* through the card and back */
        debug_out("DOSPRMPT: graphics full screen and back\r\n");
        /* mark 16x16 pixels from 96, 0 (Shift: the program has no mouse
         * now, but marking must work either way) and copy them */
        SendMessageA(main_wnd, WM_LBUTTONDOWN, MK_LBUTTON | MK_SHIFT, MAKELPARAM(96, 0));
        SendMessageA(main_wnd, WM_MOUSEMOVE, MK_LBUTTON | MK_SHIFT, MAKELPARAM(111, 15));
        SendMessageA(main_wnd, WM_LBUTTONUP, MK_SHIFT, MAKELPARAM(111, 15));
        right_click();
        {
            int ok = 0;
            if (OpenClipboard(main_wnd)) {
                HGLOBAL g = GetClipboardData(CF_DIB);
                const BITMAPINFOHEADER *bh = g ? GlobalLock(g) : NULL;
                if (bh) {
                    const RGBQUAD *pal = (const RGBQUAD *)(bh + 1);
                    const BYTE *bits = (const BYTE *)(pal + 256);
                    ok = bh->biWidth == 16 && bh->biHeight == 16 && bh->biBitCount == 8 &&
                         bits[0] == 4 && pal[4].rgbRed == 170 && !pal[4].rgbGreen && !pal[4].rgbBlue;
                    GlobalUnlock(g);
                }
                CloseClipboard();
            }
            if (!ok || sel)
                test_fail(49, "copying a block of the picture (CF_DIB)");
        }
        debug_out("DOSPRMPT: copied a block of the picture\r\n");
        type_text(" ");
        *step = 25;
        return 1;
    case 25:                            /* mode X */
        if (!gfx_is(0x13, 320, 200) || gfx_px(0, 199) != 0xAB)
            return 0;
        if (D->f_gfx[1] != 2)
            test_fail(50, "mode X is not unchained");
        gfx_check(5, 3, 0x2C, 50);
        gfx_check(6, 3, 0x2D, 50);
        check_rotates(50);
        gfx_check(4, 3, 0, 50);
        debug_out("DOSPRMPT: mode X in the window\r\n");
        type_text(" ");
        *step = 70;
        return 1;
    case 70:                            /* mode 0Fh: plane 0 grey, plane 2 white */
        if (!gfx_is(0x0F, 640, 350) || gfx_px(639, 349) != 0x18)
            return 0;
        gfx_check(0, 0, 0x08, 70);
        gfx_check(8, 0, 0x18, 70);
        gfx_check(16, 0, 0x18, 70);
        gfx_check(24, 0, 0, 70);
        debug_out("DOSPRMPT: mode 0Fh in the window\r\n");
        type_text(" ");
        *step = 71;
        return 1;
    case 71:                            /* rows 60 on, 3 pixels to the left; from line 150 on row 0 */
        if (!gfx_is(0x0D, 320, 200) || gfx_px(319, 199) != 0x16)
            return 0;
        gfx_check(4, 0, 0x17, 71);
        gfx_check(5, 0, 60 & 7, 71);
        gfx_check(319, 0, 0x17, 71);    /* the next row's first byte */
        gfx_check(5, 149, (60 + 149) & 7, 71);
        gfx_check(7, 150, 0x17, 71);    /* not panned here */
        gfx_check(8, 150, 0, 71);
        gfx_check(8, 151, 1, 71);
        debug_out("DOSPRMPT: a split screen and panning in the window\r\n");
        type_text(" ");
        *step = 72;
        return 1;
    case 72:                            /* a DPMI client draws planar: the full screen first */
        if (!(scr[3] & 2))
            return 0;
        if (!vm_full(vm, FALSE))
            test_fail(72, "back into the window from protected mode");
        *step = 73;
        return 1;
    case 73:
        if ((scr[3] & 2) || !gfx_is(0x13, 320, 200) || gfx_px(0, 199) != 0xA1 || GetForegroundWindow() != main_wnd)
            return 0;
        gfx_check(319, 9, 0x41, 73);
        check_rotates(73);
        type_text(" ");
        *step = 74;
        return 1;
    case 74:                            /* and then in the window */
        if (!gfx_is(0x13, 320, 200) || gfx_px(0, 199) != 0xA2)
            return 0;
        gfx_check(0, 9, 0x41, 74);
        check_rotates(74);
        gfx_check(3, 20, 0x45, 74);
        gfx_check(4, 20, 0x42, 74);
        gfx_check(319, 29, 0x42, 74);
        gfx_check(0, 21, 0x46, 74);
        for (int i = 0; i < 4; i++)
            gfx_check(2 + 4 * i, 22, 0x50 + i, 74);
        debug_out("DOSPRMPT: planar graphics from protected mode, full screen and in the window\r\n");
        type_text(" ");
        *step = 27;
        return 1;
    }
    return 0;
}

static int clip_text_is(const char *want)
{
    int ok = 0;
    if (OpenClipboard(main_wnd)) {
        HGLOBAL g = GetClipboardData(CF_TEXT);
        const char *t = g ? GlobalLock(g) : NULL;
        ok = t && !lstrcmpA(t, want);
        if (t)
            GlobalUnlock(g);
        CloseClipboard();
    }
    return ok;
}

static void clip_set_text(const char *s)
{
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, (DWORD)lstrlenA(s) + 1);
    char *t = g ? GlobalLock(g) : NULL;
    if (!t)
        test_fail(16, "clipboard");
    lstrcpyA(t, s);
    GlobalUnlock(g);
    if (!clip_set(CF_TEXT, g, 0, NULL))
        test_fail(16, "clipboard");
}

/* The next step of the test, with a line of what was done. A step that
 * does not get there within its ticks fails. */
static int step, ticks;
static void next(int to, const char *done)
{
    step = to;
    ticks = 0;
    debug_out("DOSPRMPT: ");
    debug_out(done);
    debug_out("\r\n");
}

static void test_step(void)
{
    static DWORD returned;
    static const char *command;
    static int sent;
    ticks++;
    /* DosVmKeys acknowledges scan bytes queued for IRQ 1, not characters
     * read by COMMAND.COM. The BIOS holds only 15 characters. Wait for
     * the root prompt and the echo of each short burst, including the
     * last one before Enter. In particular, type IF only after START /W
     * has returned and the next prompt is on the screen. */
    if (command) {
        if (ticks > 300)
            test_fail(56, "the shell did not echo the typed command");
        if (pend_n || !have_screen || !(scr[3] & 1) || scr[5] >= rows ||
            scr[4] != 4 + sent || scr[4] >= cols)
            return;
        const BYTE *line = cell_of(0, scr[5]);
        if (line[2] != ':' || line[4] != '\\' || line[6] != '>')
            return;
        for (int i = 0; i < sent; i++)
            if (line[2 * (4 + i)] != (BYTE)command[i])
                return;
        if (command[sent] == '\r') {
            type_text("\r");
            command += sent + 1;
            sent = 0;
            if (!*command)
                command = NULL;
        } else {
            char part[9];
            int n = 0;
            while (n < 8 && command[sent] && command[sent] != '\r')
                part[n++] = command[sent++];
            part[n] = 0;
            type_text(part);
        }
        return;
    }
    switch (step) {
    case 0:                             /* the shell's prompt */
        if (ticks == 1) {               /* the title: our string, any language */
            char want[128], got[128];
            if (LoadStringA(inst, IDS_DOS_TITLE, want, sizeof want) <= 0)
                test_fail(8, "no string resources");
            if (!GetWindowTextA(main_wnd, got, sizeof got) || lstrcmpA(want, got))
                test_fail(9, "the window title is not the resource string");
        }
        if (screen_has(":\\>", 0)) {
            command = "echo dosprompt ok\r";
            next(1, "the shell runs in the window");
        } else if (ticks > 300) {
            test_fail(1, "no shell prompt in the window");
        }
        break;
    case 1:
        if (screen_has("dosprompt ok", 1) && !pend_n) {   /* ECHO's output line */
            next(10, "typed keys run a command");
            if (!vm_mouse || !vm_paste)
                test_fail(11, "W98RW_DosVmMouse, W98RW_DosVmPaste");
            command = "moustest /t\r";
        } else if (ticks > 300) {
            test_fail(2, "typed command did not run");
        }
        break;
    case 10:                            /* MOUSTEST has the mouse, its cursor shows */
        if (screen_has("MOUSTEST: READY", 1) && (scr[11] & 3) == 3 && !pend_n) {
            check_mouse_cell(57);
            if (!vm_has_mouse() || (!test_keys && !vm_request_full(vm)))
                test_fail(58, "MOUSTEST full-screen request");
            if (test_keys)
                debug_out("DOSPRMPT: input dosfull\r\n");
            step = 13, ticks = 0;
        } else if (ticks > 300) {
            test_fail(13, "MOUSTEST did not take the mouse");
        }
        break;
    case 13:
        if (scr[3] & 2) {
            check_mouse_cell(59);
            if (test_keys)
                debug_out("DOSPRMPT: input dosmode\r\n");
            else
                type_text("f");
            step = 14, ticks = 0;
        } else if (ticks > 300) {
            test_fail(60, "MOUSTEST did not go full screen");
        }
        break;
    case 14:
        if ((scr[3] & 2) && screen_has("MOUSTEST: FULL", 1)) {
            check_mouse_cell(61);
            if (test_keys && ((GetAsyncKeyState(VK_RETURN) | GetAsyncKeyState(VK_MENU)) & 0x8000))
                test_fail(69, "Alt or Enter still down in full screen");
            if (test_keys)
                debug_out("DOSPRMPT: input dosback\r\n");
            else if (!vm_full(vm, FALSE))
                test_fail(62, "MOUSTEST back into the window");
            step = 15, ticks = 0;
        } else if (ticks > 300) {
            test_fail(63, "MOUSTEST did not finish the full-screen mode set");
        }
        break;
    case 15:
    case 16:
        if (!(scr[3] & 2) && GetForegroundWindow() == main_wnd) {
            if (test_keys) {
                /* A repeated Enter can take the screen back after a brief
                 * return. Wait past even the longest keyboard delay. */
                if (step == 15) {
                    returned = GetTickCount();
                    step = 16;
                }
                if (GetTickCount() - returned < 1200)
                    break;
                if ((GetAsyncKeyState(VK_RETURN) | GetAsyncKeyState(VK_MENU)) & 0x8000)
                    test_fail(67, "Alt or Enter still down after Alt+Enter");
                debug_out("DOSPRMPT: Alt+Enter round trip: PASS\r\n");
            }
            check_mouse_cell(64);
            if (test_keys)
                debug_out("DOSPRMPT: input dosread\r\n");
            else
                type_text("r");
            step = 17, ticks = 0;
        } else if (step == 16) {
            test_fail(66, "MOUSTEST lost the window after Alt+Enter");
        } else if (ticks > 300) {
            test_fail(65, "MOUSTEST did not return to the foreground");
        }
        break;
    case 17:                            /* DOS has sampled B800h before the mouse moves */
        if (screen_has("MOUSTEST: BACK 1E58 6158 1E58", 1)) {
            DWORD cell = (DWORD)(cw | ch << 8);
            int x = 10 * cw + cw / 2, y = 5 * ch + ch / 2;
            if (!vm_has_mouse())
                test_fail(12, "the window does not give the mouse to the program");
            vm_mouse(vm, x, y, 0, cell);
            vm_mouse(vm, x, y, 1, cell);
            vm_mouse(vm, x, y, 0, cell);
            vm_mouse(vm, x, y, 1u << 8, cell);
            next(11, "MOUSTEST has the mouse, clicked at 10, 5");
        } else if (ticks > 300) {
            test_fail(68, "MOUSTEST did not verify the windowed cell");
        }
        break;
    case 11:
        if (screen_has("MOUSTEST: PASS", 1) && !(scr[11] & 1)) {
            /* mark "dosprompt ok" with the mouse and copy it (right button) */
            int y = 0;
            while (y < rows && !(*cell_of(0, y) == 'd' && *cell_of(1, y) == 'o'))
                y++;
            if (y == rows)
                test_fail(14, "no line to mark");
            SendMessageA(main_wnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(1, y * ch + 1));
            SendMessageA(main_wnd, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(11 * cw + 1, y * ch + ch - 1));
            SendMessageA(main_wnd, WM_LBUTTONUP, 0, MAKELPARAM(11 * cw + 1, y * ch + ch - 1));
            right_click();
            if (!clip_text_is("dosprompt ok") || sel)
                test_fail(15, "marking with the mouse did not copy \"dosprompt ok\"");
            debug_out("DOSPRMPT: marked and copied a line with the mouse\r\n");
            /* paste a command: the right button with nothing marked */
            clip_set_text("echo pasted ok\r\n");
            right_click();
            step = 12, ticks = 0;
        } else if (ticks > 300) {
            test_fail(17, "MOUSTEST did not pass, or kept the mouse after it ended");
        }
        break;
    case 12:
        if (screen_has("pasted ok", 1) && !paste_n) {
            next(20, "pasted a command");
            if (!vm_gfx)
                test_fail(19, "W98RW_DosVmGraphics");
            command = "gfxtest /t\r";
        } else if (ticks > 300) {
            test_fail(18, "the pasted command did not run");
        }
        break;
    case 20: case 21: case 22: case 23: case 24: case 25:
    case 70: case 71: case 72: case 73: case 74:
    case 75: case 76: case 77:
        if (gfx_step(&step))
            ticks = 0;
        else if (ticks > 400)
            test_fail(step < 70 ? 30 + step - 20 : step, "graphics in the window (GFXTEST)");
        break;
    case 27:                            /* GFXTEST is back in text mode */
        if (screen_has("GFXTEST: PASS", 1) && !(scr[3] & 0x20) && !D->f_shown_gfx) {
            next(28, "GFXTEST ran in the window");
            command = "cls\rdpmitest /t\r";
        } else if (ticks > 300) {
            test_fail(37, "GFXTEST did not pass in the window");
        }
        break;
    case 28:                            /* a DPMI client in the window, next to the desktop's */
        if (screen_has("DPMITEST: PASS", 1) && screen_has("In a DOS VM with a host", 1) && !pend_n) {
            next(29, "DPMITEST ran in the window");
            command = "cls\rc:\\w4g\\w4gtest\r";
        } else if (ticks > 400) {
            test_fail(38, "DPMITEST did not pass in the window");
        }
        break;
    case 29:                            /* a DOS/4GW program (WMAKE) in the window */
        if (screen_has("W4GTEST: WMAKE under DOS/4GW in a DOS VM: PASS", 1) && !pend_n) {
            next(30, "a DOS/4GW program ran in the window");
            if (!vm_vcpi)
                test_fail(40, "W98RW_DosVmVcpi");
            command = "cls\rvcpitest /t /w\r";
        } else if (ticks > 600) {
            test_fail(39, "the DOS/4GW program (C:\\W4G\\W4GTEST.BAT) did not pass in the window");
        }
        break;
    case 30:                            /* VCPI asked for in the window: no at once, the offer after */
        if (screen_has("VCPITEST: no VCPI in a DOS window: PASS", 1) && vcpi_seen && !pend_n) {
            next(31, "a VCPI program got no VCPI in the window, then MS-DOS mode was offered");
            if (!vm_winreq || !vm_windone)
                test_fail(51, "W98RW_DosVmWinRequest");
            command = "cls\rwinxtest /t\r";
        } else if (ticks > 300) {
            test_fail(41, "VCPITEST /W: no VCPI answer, or no MS-DOS mode offer after it");
        }
        break;
    case 31:                            /* Windows programs from the window's VM */
        if (screen_has("WINXTEST: PASS", 1) && wx_seen && !pend_n) {
            next(32, "WINXTEST started Windows programs from the window");
            command = "cls\rstart /w winxw exit 7\rif errorlevel 7 echo start-w-ok\r";
        } else if (ticks > 600) {
            test_fail(52, "WINXTEST did not pass in the window");
        }
        break;
    case 32:                            /* START.COM by a name: found, waited for, its exit code */
        if (screen_has("start-w-ok", 1) && !pend_n) {
            next(33, "START /W waited for a Windows program");
            if (!clip_get || !clip_put)
                test_fail(55, "W98RW_DosClipGet, W98RW_DosClipPut");
            clip_set_text("win-to-dos");
            command = "cls\rcliptest /t\r";
        } else if (ticks > 400) {
            test_fail(53, "START /W WINXW EXIT 7 did not set ERRORLEVEL 7");
        }
        break;
    case 33:                            /* the clipboard of DOS programs, both ways */
        if (screen_has("CLIPTEST: PASS", 1) && clip_text_is("dos-to-win") && !pend_n) {
            next(2, "CLIPTEST copied text between a DOS program and the desktop");
            if (!vm_request_full(vm))
                test_fail(3, "W98RW_DosVmRequestFullScreen");
        } else if (ticks > 500) {
            test_fail(54, "CLIPTEST did not pass, or its text did not reach the desktop's clipboard");
        }
        break;
    case 2:                             /* USER32 puts it full screen */
        if (scr[3] & 2) {
            step = 3, ticks = 0;
            if (!vm_full(vm, FALSE))
                test_fail(5, "back into the window");
        } else if (ticks > 300) {
            test_fail(4, "Alt+Enter request did not go full screen");
        }
        break;
    case 3:
        if (!(scr[3] & 2) && GetForegroundWindow() == main_wnd) {
            debug_out("DOSPRMPT: full screen and back into the window\r\n");
            command = "exit\r";
            step = 4, ticks = 0;
        } else if (ticks > 300) {
            test_fail(6, "the window did not get the screen back");
        }
        break;
    case 4:
        if (!vm) {
            debug_out("DOSPRMPT: PASS\r\n");
            step = 5;
        } else if (ticks > 300) {
            test_fail(7, "EXIT did not end the VM");
        }
        break;
    }
}

