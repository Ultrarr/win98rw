/* SHELL /T: the self-test for CI, part of shell.c (included there, after
 * everything it tests).
 *
 * Driven by a timer: a top-level window must get a task button through the
 * shell hook (or polling) and lose it when destroyed, SC_TASKLIST and a
 * real Ctrl+Esc (typed by scripts/qemu-input.py after "SHELL: input
 * ctrlesc") must open the Start menu and EndMenu close it, and the work
 * area must leave room for the bar, a folder of the Start Menu folder must
 * show in Programs. The strings must come from our
 * resources in the user's language, DOSPRMPT.DLL's from its own (the
 * checks compare with LoadStringA, so they pass in any language). Prints SHELL: PASS or SHELL: FAIL n to
 * the QEMU debug console (port E9h) and quits.
 * SPDX-License-Identifier: GPL-2.0-or-later */

static int test_step;
static HWND test_wnd;

static void test_end(int n, const char *what)
{
    char b[256];
    wsprintfA(b, n ? "SHELL: FAIL %d: %s\r\n" : "SHELL: PASS\r\n", n, what);
    debug_out(b);
    KillTimer(bar, TIMER_TEST);
    if (test_wnd) DestroyWindow(test_wnd);
    PostQuitMessage(n);
}
/* ends the test and the step: failure n; the step again at the next tick */
#define FAIL(n, what) do { test_end(n, what); return; } while (0)
#define AGAIN(step) do { step--; return; } while (0)

static int has_task(HWND w)
{
    if (!shellhook_msg) poll_tasks();
    return task_find(w) >= 0;
}

/* makes an empty file */
static int test_file(const char *path)
{
    HANDLE h = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    return h != INVALID_HANDLE_VALUE;
}

/* the Start menu again: a test's own replaced its commands */
static void start_again(void)
{
    if (startmenu) DestroyMenu(startmenu);
    startmenu = start_build();
}

/* a submenu named name somewhere in m */
static HMENU find_sub(HMENU m, const char *name, int depth)
{
    char t[128];
    int n = GetMenuItemCount(m);
    for (int i = 0; i < n && depth < 4; i++) {
        HMENU sub = GetSubMenu(m, i);
        if (!sub) continue;
        if (GetMenuStringA(m, (UINT)i, t, sizeof t, MF_BYPOSITION) && sieq(t, name)) return sub;
        HMENU r = find_sub(sub, name, depth + 1);
        if (r) return r;
    }
    return NULL;
}

/* a folder with a PIF in the Start Menu's Programs folder shows in
 * Programs as a submenu with "Test" in it */
static int test_start_folder(void)
{
    char dir[MAX_PATH], file[MAX_PATH], t[64];
    if (!folder_path(CSIDL_PROGRAMS, dir, TRUE)) return 0;
    scat(dir, "\\W98RW Shell Test", sizeof dir);
    CreateDirectoryA(dir, NULL);
    path_in(file, dir, "Test.pif");
    if (!test_file(file)) return 0;
    HMENU m = start_build();
    HMENU sub = m ? find_sub(m, "W98RW Shell Test", 0) : NULL;
    int ok = sub && GetMenuItemCount(sub) == 1 && GetMenuStringA(sub, 0, t, sizeof t, MF_BYPOSITION) && sieq(t, "Test");
    if (m) DestroyMenu(m);
    DeleteFileA(file);
    RemoveDirectoryA(dir);
    start_again();
    return ok;
}


/* the first step that failed stays in bad */
#define STEP(n, ok) do { if (!(ok) && !bad) bad = n; } while (0)

static int place_of(int i) { return items[i].pos.y << 16 | items[i].pos.x; }

/* What is in the Desktop folders shows after SHELL.INI's items: a PIF as
 * "W98RW Desk", a folder, a file of all users. The items that stay keep
 * their places, a new one takes the first free one; a hidden file does not
 * show. desk_watch alone (the timer's work) sees each change. */
static int test_desk_folder(void)       /* 0 or the step that failed */
{
    static char pif[MAX_PATH], dir[MAX_PATH], all[MAX_PATH], hid[MAX_PATH];
    if (!folder_path(CSIDL_DESKTOPDIRECTORY, dir, TRUE) || !folder_path(CSIDL_COMMON_DESKTOPDIRECTORY, all, TRUE)) return 9;
    path_in(pif, dir, "W98RW Desk.pif");
    path_in(hid, dir, "W98RW Hidden.txt");
    scat(dir, "\\W98RW Dir", sizeof dir);
    scat(all, "\\W98RW All.txt", sizeof all);
    desk_watch();
    int was = nicons, bad = 0;          /* the first step that failed */
    STEP(1, test_file(pif));
    desk_watch();
    int i = icon_find(pif), at = i >= 0 ? place_of(i) : -1;
    STEP(2, nicons == was + 1 && i >= 0 && sieq(items[i].name, "W98RW Desk"));
    STEP(3, CreateDirectoryA(dir, NULL) && test_file(hid) && SetFileAttributesA(hid, FILE_ATTRIBUTE_HIDDEN));
    desk_watch();
    i = icon_find(pif);
    int d = icon_find(dir);             /* before the file in the list, after it on the screen */
    STEP(4, nicons == was + 2);
    STEP(5, d >= 0 && d < i && place_of(i) == at && place_of(d) != at);
    DeleteFileA(pif);
    STEP(6, test_file(all));
    desk_watch();
    i = icon_find(all);
    STEP(7, nicons == was + 2 && i >= 0 && place_of(i) == at && sieq(items[i].name, "W98RW All.txt"));
    DeleteFileA(all);
    SetFileAttributesA(hid, FILE_ATTRIBUTE_NORMAL);
    DeleteFileA(hid);
    RemoveDirectoryA(dir);
    desk_watch();
    STEP(8, nicons == was);
    return bad;
}

/* the button goes down on item i, the mouse moves to where the item lies
 * at x, y; the button is still down */
static void test_drag(int i, int x, int y)
{
    int cx = items[i].pos.x + ICON_W / 2, cy = items[i].pos.y + 18;
    SendMessageA(desk, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(cx, cy));
    SendMessageA(desk, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM((cx + x + ICON_W / 2) / 2, cy));
    SendMessageA(desk, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(x + ICON_W / 2, y + 18));
}

static void test_drop(int x, int y) { SendMessageA(desk, WM_LBUTTONUP, 0, MAKELPARAM(x + ICON_W / 2, y + 18)); }

/* A desktop item is dragged, the drag of it given up, its place read again
 * as after a restart and on a smaller screen, renamed, dropped on a folder;
 * the folder is deleted with it; an entry of SHELL.INI is written and
 * deleted. 0 or the step that failed */
static int test_desk_items(void)
{
    static char file[MAX_PATH], dir[MAX_PATH], renamed[MAX_PATH], moved[MAX_PATH], t[64];
    if (!folder_path(CSIDL_DESKTOPDIRECTORY, dir, TRUE)) return 9;
    path_in(file, dir, "W98RW Item.pif");
    path_in(renamed, dir, "W98RW Name.pif");
    scat(dir, "\\W98RW Dir", sizeof dir);
    path_in(moved, dir, "W98RW Name.pif");
    if (!test_file(file) || !CreateDirectoryA(dir, NULL)) return 9;
    desk_folder();
    int i = icon_find(file), was = nicons, bad = 0;
    if (i < 0) return 9;
    int x = scr_w - 2 * ICON_W + 7, y = scr_h / 2 + 5;      /* no place of the grid */
    POINT p;
    test_drag(i, x, y);
    STEP(1, drag_on && press_i == i && GetCapture() == desk);
    test_drop(x, y);
    STEP(1, !drag_on && press_i < 0 && GetCapture() != desk && icon_sel == i);
    STEP(1, items[i].pos.x == x && items[i].pos.y == y && place_read(file, &p) && p.x == x && p.y == y);
    test_drag(i, x - 90, y);
    SendMessageA(desk, WM_KEYDOWN, VK_ESCAPE, 0);
    test_drop(x - 90, y);
    STEP(2, press_i < 0 && items[i].pos.x == x && items[i].pos.y == y);
    for (int k = 0; k < nicons; k++) {                      /* as a new desktop reads them */
        p = items[k].pos;
        items[k].pos.x = items[k].pos.y = 0;
        items[k].kept = (char)place_read(items[k].cmd, &items[k].home);
        STEP(3, items[k].kept && items[k].home.x == p.x && items[k].home.y == p.y);
    }
    int w = scr_w;
    scr_w = x + ICON_W / 2;
    icons_layout();
    STEP(4, items[i].pos.x + ICON_W <= scr_w);
    scr_w = w;
    icons_layout();
    STEP(4, items[i].pos.x == x && items[i].pos.y == y);
    name_begin(i, items[i].name);
    STEP(5, name_edit && GetWindowTextA(name_edit, t, sizeof t) && sieq(t, "W98RW Item"));
    SetWindowTextA(name_edit, " W98RW Name. ");
    SendMessageA(desk, WM_NAME_END, 1, (LPARAM)name_edit);
    i = icon_find(renamed);
    STEP(5, !name_edit && nicons == was && i >= 0 && has_file(renamed) && !has_file(file));
    STEP(5, i >= 0 && icon_sel == i && items[i].pos.x == x && items[i].pos.y == y && !place_read(file, &p));
    int d = icon_find(dir);
    if (i >= 0 && d >= 0) {
        p = items[d].pos;
        test_drag(i, p.x, p.y);
        STEP(6, drag_over == d);
        test_drop(p.x, p.y);
    }
    STEP(6, has_file(moved) && icon_find(renamed) < 0 && nicons == was - 1);
    STEP(7, file_delete(dir) && !has_file(dir));
    DeleteFileA(file);
    DeleteFileA(renamed);
    desk_folder();
    STEP(7, nicons == was - 2 && !place_read(renamed, &p));
    path_in(file, exedir, "SHELL.INI");
    if (ini_section("Desktop") > 0) {
        scpy(moved, lines[ini_section("Desktop") - 1] + 1, sizeof moved);
        moved[slen(moved) - 1] = 0;
        STEP(8, ini_item_write("W98RW Test", "@run") && GetPrivateProfileStringA(moved, "W98RW Test", "", t, sizeof t, file) && sieq(t, "@run"));
        STEP(8, ini_item_write("W98RW Test", NULL) && !GetPrivateProfileStringA(moved, "W98RW Test", "", t, sizeof t, file));
    }
    return bad;
}

/* The Program Manager's DDE server (SHELL32's ShellDDEInit, started by
 * main): a client as a setup program is one makes a group with two items,
 * which show in the Start menu's Programs; the groups and the group's
 * items are asked for; a command nobody knows and an item for a program
 * that is not there are refused; the item and the group are deleted; a
 * 16-bit program (W16APP) makes a group by messages. 0, or the failure:
 * 40 to 45. */
static HDDEDATA CALLBACK dde_test_cb(UINT type, UINT fmt, HCONV c, HSZ h1, HSZ h2, HDDEDATA d, ULONG_PTR d1, ULONG_PTR d2)
{
    (void)type; (void)fmt; (void)c; (void)h1; (void)h2; (void)d; (void)d1; (void)d2;
    return 0;
}

static int starts_with(const char *s, const char *what)
{
    while (*what && *s == *what) s++, what++;
    return !*what;
}

static int has_text(const char *s, const char *what)
{
    for (; *s; s++)
        if (starts_with(s, what)) return 1;
    return 0;
}

/* sends PROGMAN commands: was it done? */
static int dde_test_exec(HCONV c, const char *cmd)
{
    return DdeClientTransaction((LPBYTE)cmd, (DWORD)lstrlenA(cmd) + 1, c, 0, 0, XTYP_EXECUTE, 5000, NULL) != NULL;
}

static int dde_test_request(DWORD id, HCONV c, const char *item, char *out, int max)
{
    HSZ h = DdeCreateStringHandleA(id, item, CP_WINANSI);
    HDDEDATA d = DdeClientTransaction(NULL, 0, c, h, CF_TEXT, XTYP_REQUEST, 5000, NULL);
    DWORD n = d ? DdeGetData(d, (LPBYTE)out, (DWORD)max - 1, 0) : 0;
    out[n] = 0;
    if (d) DdeFreeDataHandle(d);
    DdeFreeStringHandle(id, h);
    return d != 0;
}

static int test_dde(void)
{
    static char text[2048];
    char dir[MAX_PATH], file[MAX_PATH], t[64];
    DWORD id = 0;
    int fail = 0;
    if (!folder_path(CSIDL_PROGRAMS, dir, TRUE)) return 40;
    scat(dir, "\\W98RW DDE Test", sizeof dir);
    if (DdeInitializeA(&id, dde_test_cb, APPCMD_CLIENTONLY, 0) != DMLERR_NO_ERROR) return 40;
    HSZ pm = DdeCreateStringHandleA(id, "PROGMAN", CP_WINANSI);
    HCONV c = DdeConnect(id, pm, pm, NULL);
    if (!c) fail = 40;
    /* the group and its two items: link files, and a submenu of Programs */
    if (!fail && !dde_test_exec(c, "[CreateGroup(W98RW DDE Test)][AddItem(guitest readme.txt,\"Note, Pad\")]"
                                   "[ShowGroup(W98RW DDE Test,1)][AddItem(SHELL.EXE)]"))
        fail = 41;
    if (!fail) {
        if (!has_file(path_in(file, dir, "Note, Pad.lnk")) || !has_file(path_in(file, dir, "SHELL.lnk"))) fail = 41;
        HMENU m = start_build();
        HMENU sub = m ? find_sub(m, "W98RW DDE Test", 0) : NULL;
        int seen = 0;
        for (int i = 0; sub && i < GetMenuItemCount(sub); i++)
            seen += GetMenuStringA(sub, (UINT)i, t, sizeof t, MF_BYPOSITION) && sieq(t, "Note, Pad");
        if (!sub || GetMenuItemCount(sub) != 2 || seen != 1) fail = 41;
        if (m) DestroyMenu(m);
    }
    /* what a program asks to see whether its group is there */
    if (!fail && (!dde_test_request(id, c, "Groups", text, sizeof text) || !has_text(text, "W98RW DDE Test\r\n")))
        fail = 42;
    if (!fail && (!dde_test_request(id, c, "W98RW DDE Test", text, sizeof text) ||
                  !starts_with(text, "\"W98RW DDE Test\",") || !has_text(text, ",2,") ||
                  !has_text(text, "\"Note, Pad\",\"") || !has_text(text, " readme.txt\",")))
        fail = 42;
    if (!fail && dde_test_request(id, c, "W98RW No Such Group", text, sizeof text)) fail = 42;
    if (!fail && (dde_test_exec(c, "[NoSuchCommand(1)]") || dde_test_exec(c, "[AddItem(W98NONE.EXE)]"))) fail = 43;
    /* how commands are written, as Windows takes and refuses them */
    static const struct { const char *text; int ok; } forms[] = {
        { "", 0 }, { "CreateGroup", 0 }, { "[CreateGroup", 0 }, { "[CreateGroup]", 0 }, { "[CreateGroup()]", 0 },
        { "[sHOWgROUP(W98RW DDE Test,1)]", 1 }, { "[ShowGroup(W98RW DDE Test)]", 0 },
        { "[AddItem(guitest,a[b,c]d)]", 0 }, { "[AddItem(guitest,\"a[b,c]d\")]", 1 },
        { "  [  AddItem  (  guitest  ,  spaced  )  ]  ", 1 }, { "[AddItem(guitest,one)][AddItem(guitest,two)]", 1 },
        { "[FakeCommand(test)][DeleteGroup(W98RW DDE Test)]", 0 }, { "[DeleteItem(one.lnk)]", 0 },
        { "[DeleteItem(one)]", 1 }, { "[DeleteItem(one)]", 0 }, { "[ReplaceItem(two)]", 1 },
        { "[ExitProgman]", 1 }, { "[ExitProgman(1)]", 1 }, { "[Reload(W98RW DDE Test)]", 1 },
    };
    for (unsigned i = 0; !fail && i < sizeof forms / sizeof *forms; i++)
        if (dde_test_exec(c, forms[i].text) != forms[i].ok) {
            debug_out("SHELL: DDE command ");
            debug_out(forms[i].text);
            debug_out(forms[i].ok ? " was refused\r\n" : " was taken\r\n");
            fail = 43;
        }
    if (!fail && (!has_file(path_in(file, dir, "a[b,c]d.lnk")) || !has_file(path_in(file, dir, "spaced.lnk")) ||
                  has_file(path_in(file, dir, "two.lnk"))))
        fail = 43;
    if (!fail && (!dde_test_exec(c, "[DeleteItem(SHELL)]") || has_file(path_in(file, dir, "SHELL.lnk")))) fail = 44;
    if (c && (!dde_test_exec(c, "[DeleteGroup(W98RW DDE Test)]") || has_file(dir)) && !fail) fail = 44;
    /* a 16-bit program asks for its group with WM_DDE_* messages, as
     * 16-bit setup programs do */
    if (!fail) {
        static char cmd16[] = "W16APP.EXE progman";
        PROCESS_INFORMATION pi;
        DWORD code = STILL_ACTIVE, t0 = GetTickCount();
        if (!spawn(NULL, cmd16, NULL, &pi)) {
            fail = 45;
        } else {
            while (code == STILL_ACTIVE && GetTickCount() - t0 < 30000) {
                MSG m;
                MsgWaitForMultipleObjects(1, &pi.hProcess, FALSE, 100, QS_ALLINPUT);
                while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) DispatchMessageA(&m);
                GetExitCodeProcess(pi.hProcess, &code);
            }
            CloseHandle(pi.hProcess);
            folder_path(CSIDL_PROGRAMS, file, TRUE);
            scat(file, "\\W98RW Sixteen\\Sixteen Bits.lnk", sizeof file);
            if (code != 45 || !has_file(file)) {
                debug_out("SHELL: the 16-bit DDE client ended with ");
                debug_out(code == 45 ? "45 and no link\r\n" : code == STILL_ACTIVE ? "no end\r\n" : "another code\r\n");
                fail = 45;
            }
            dde_test_exec(c, "[DeleteGroup(W98RW Sixteen)]");
        }
    }
    if (c) DdeDisconnect(c);
    DdeFreeStringHandle(id, pm);
    DdeUninitialize(id);
    start_again();
    return fail;
}

/* The notification area (part of SHELL /T, before the rest): an icon
 * through SHELL32 as a program adds it (its own handle destroyed at once),
 * its room on the bar, the mouse to its window, its tip and a change of it,
 * the clock's tip, NIM_DELETE, the icon of a window that went away, and
 * TaskbarCreated to the programs' windows. Failures 20 to 29. */
#define TRAY_TEST_MSG (WM_APP + 7)
static HWND tray_twnd;
static UINT tray_last_m, tray_last_id, tray_created;
static int tray_test_step, tray_test_done;
static __typeof__(&Shell_NotifyIconA) tray_notify_fn;

static LRESULT CALLBACK tray_test_proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == TRAY_TEST_MSG) { tray_last_id = (UINT)wp; tray_last_m = (UINT)lp; return 0; }
    if (taskbar_created_msg && m == taskbar_created_msg) { tray_created++; return 0; }
    return DefWindowProcA(w, m, wp, lp);
}

static BOOL tray_test_cmd(DWORD msg, UINT id, UINT flags, HICON icon, const char *tip)
{
    NOTIFYICONDATAA nd;
    memset(&nd, 0, sizeof nd);
    nd.cbSize = NOTIFYICONDATAA_V1_SIZE;
    nd.hWnd = tray_twnd;
    nd.uID = id;
    nd.uFlags = flags;
    nd.uCallbackMessage = TRAY_TEST_MSG;
    nd.hIcon = icon;
    if (tip) scpy(nd.szTip, tip, sizeof nd.szTip);
    return tray_notify_fn(msg, &nd);
}

/* the x of the middle of the icon at place k, of the clock */
static int tray_test_x(int k) { RECT r; GetClientRect(bar, &r); return r.right - 2 - clock_w + 4 + k * TRAY_SLOT + 8; }

static int tip_is(const char *want)
{
    char got[128];
    return tipwnd && IsWindowVisible(tipwnd) && GetWindowTextA(tipwnd, got, sizeof got) > 0 && !lstrcmpA(got, want);
}

static void tray_tick(void)
{
    char want[128];
    RECT r;
    switch (tray_test_step++) {
    case 0: {
        tray_notify_fn = DLLFN("SHELL32.DLL", Shell_NotifyIconA);
        reg("W98RWTrayTest", tray_test_proc, 0, 0);
        tray_twnd = CreateWindowExA(0, "W98RWTrayTest", "Tray test", WS_OVERLAPPED, 0, 0, 10, 10, NULL, NULL, inst, NULL);
        if (!tray_notify_fn || !tray_twnd) FAIL(20, "no Shell_NotifyIconA or no window");
        HICON ic = CopyIcon(res_icon(IDI_DOS, 32));
        if (!tray_test_cmd(NIM_ADD, 5, NIF_MESSAGE | NIF_ICON | NIF_TIP, ic, "W98RW tray test")) FAIL(20, "NIM_ADD failed");
        DestroyIcon(ic);                /* the taskbar keeps a copy */
        if (tray_test_cmd(NIM_ADD, 5, NIF_ICON, ic, NULL)) FAIL(20, "NIM_ADD of the same icon twice");
        if (ntray != 1 || !tray[0].icon || tray[0].icon == ic || lstrcmpA(tray[0].tip, "W98RW tray test")) FAIL(21, "the icon is not kept");
        UpdateWindow(bar);              /* measures the bar again */
        if (!bar_metrics_ok || tray_w != TRAY_SLOT + 4 || hot_at(tray_test_x(0)) != 0) FAIL(22, "no room for the icon on the bar");
        SendMessageA(bar, WM_MOUSEMOVE, 0, MAKELPARAM(tray_test_x(0), 10));
        SendMessageA(bar, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(tray_test_x(0), 10));
        return;
    }
    case 1:
        if (tray_last_id != 5 || tray_last_m != WM_LBUTTONDOWN) FAIL(23, "the click did not reach the icon's window");
        /* the real pointer too: any window that changes makes USER32 look
         * where it is, and the bar would hear that the mouse left */
        POINT at = { tray_test_x(0), 10 };
        ClientToScreen(bar, &at);
        SetCursorPos(at.x, at.y);
        SendMessageA(bar, WM_MOUSEMOVE, 0, MAKELPARAM(tray_test_x(0) + 1, 10));   /* the click hid the tip: rest again */
        hot = HOT_NONE;
        SendMessageA(bar, WM_MOUSEMOVE, 0, MAKELPARAM(tray_test_x(0), 10));
        return;
    case 2:                             /* 300 ms later: no tip yet */
        return;
    case 3:                             /* 600 ms after the pointer came to rest */
        if (!tip_is("W98RW tray test")) FAIL(24, "no tip over the icon");
        if (!tray_test_cmd(NIM_MODIFY, 5, NIF_TIP, NULL, "Changed") || !tip_is("Changed")) FAIL(25, "NIM_MODIFY of the tip");
        if (tray_test_cmd(NIM_MODIFY, 6, NIF_TIP, NULL, "None")) FAIL(25, "NIM_MODIFY of an icon that is not there");
        GetClientRect(bar, &r);
        SendMessageA(bar, WM_MOUSEMOVE, 0, MAKELPARAM(r.right - 8, 10));
        if (GetDateFormatA(LOCALE_USER_DEFAULT, DATE_LONGDATE, NULL, NULL, want, sizeof want) <= 0 || !tip_is(want)) FAIL(26, "the clock's tip is not the date");
        SendMessageA(bar, WM_MOUSELEAVE, 0, 0);
        if (tipwnd && IsWindowVisible(tipwnd)) FAIL(26, "the tip stays after the mouse left");
        /* a second icon goes and comes back as the program says */
        if (!tray_test_cmd(NIM_ADD, 6, NIF_ICON, res_icon(IDI_RUN, 16), NULL) || ntray != 2 ||
            !tray_test_cmd(NIM_DELETE, 6, 0, NULL, NULL) || ntray != 1 || tray_test_cmd(NIM_DELETE, 6, 0, NULL, NULL)) FAIL(27, "NIM_DELETE");
        /* the window ends without NIM_DELETE: its icon goes at the minute */
        DestroyWindow(tray_twnd);
        tray_sweep();
        UpdateWindow(bar);
        if (ntray || tray_w) FAIL(28, "the icon of a window that went away stays");
        /* a shell that starts says so to the programs */
        tray_twnd = CreateWindowExA(0, "W98RWTrayTest", "Tray test", WS_OVERLAPPED, 0, 0, 10, 10, NULL, NULL, inst, NULL);
        tray_created = 0;
        if (taskbar_created_msg != RegisterWindowMessageA("TaskbarCreated")) FAIL(29, "no TaskbarCreated message");
        SendNotifyMessageA(HWND_BROADCAST, taskbar_created_msg, 0, 0);
        return;
    default:
        if (tray_created != 1) FAIL(29, "TaskbarCreated did not reach the programs");
        DestroyWindow(tray_twnd);
        tray_twnd = NULL;
        tray_test_done = 1;
        return;
    }
}


/* The test of the wallpaper and the desktop's menu: a 4x2 picture, red
 * on the left half and green on the right, tiled, centred and stretched
 * through SPI_SETDESKWALLPAPER as the display settings set it; the screen
 * is read back where no desktop item is. The user's settings are put
 * back after. */
static int desk_test_step, desk_test_done;
static char dt_path[MAX_PATH], dt_old[MAX_PATH], dt_tile[16], dt_style[16];
static int dt_had_tile, dt_had_style;
#define DT_KEY "Control Panel\\Desktop"

static int near_(COLORREF a, COLORREF b)
{
    int d0 = GetRValue(a) - GetRValue(b), d1 = GetGValue(a) - GetGValue(b), d2 = GetBValue(a) - GetBValue(b);
    return d0 > -24 && d0 < 24 && d1 > -24 && d1 < 24 && d2 > -24 && d2 < 24;
}

static COLORREF dt_pixel(int x, int y)
{
    UpdateWindow(desk);
    HDC dc = GetDC(desk);
    COLORREF c = GetPixel(dc, x, y);
    ReleaseDC(desk, dc);
    return c;
}

static int is_red(COLORREF c) { return GetRValue(c) >= 200 && GetGValue(c) < 64 && GetBValue(c) < 64; }
static int is_green(COLORREF c) { return GetGValue(c) >= 200 && GetRValue(c) < 64 && GetBValue(c) < 64; }

static int dt_set(const char *tile, const char *style)
{
    return reg_write(HKEY_CURRENT_USER, DT_KEY, "TileWallpaper", tile) &&
           reg_write(HKEY_CURRENT_USER, DT_KEY, "WallpaperStyle", style) &&
           SystemParametersInfoA(SPI_SETDESKWALLPAPER, 0, dt_path, SPIF_UPDATEINIFILE | SPIF_SENDCHANGE);
}

static void desk_tick(void)
{
    int y = scr_h - BAR_H - 6;          /* below the desktop items, above the bar */
    int xt = (scr_w - 40) & ~3;         /* tile: x % 4 is 0 there */
    switch (desk_test_step++) {
    case 0: {
        static const BYTE bmp[78] = {
            'B', 'M', 78, 0, 0, 0, 0, 0, 0, 0, 54, 0, 0, 0,
            40, 0, 0, 0, 4, 0, 0, 0, 2, 0, 0, 0, 1, 0, 24, 0, 0, 0, 0, 0, 24, 0, 0, 0,
            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
            0, 0, 255, 0, 0, 255, 0, 255, 0, 0, 255, 0,
            0, 0, 255, 0, 0, 255, 0, 255, 0, 0, 255, 0,
        };
        DWORD n;
        path_in(dt_path, exedir, "W98RWWP.BMP");
        HANDLE f = CreateFileA(dt_path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        int ok = f != INVALID_HANDLE_VALUE && WriteFile(f, bmp, sizeof bmp, &n, NULL) && n == sizeof bmp;
        if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
        if (!ok) FAIL(30, "cannot write the test picture");
        if (!SystemParametersInfoA(SPI_GETDESKWALLPAPER, sizeof dt_old, dt_old, 0)) FAIL(31, "SPI_GETDESKWALLPAPER failed");
        dt_had_tile = reg_read(HKEY_CURRENT_USER, DT_KEY, "TileWallpaper", dt_tile, sizeof dt_tile);
        dt_had_style = reg_read(HKEY_CURRENT_USER, DT_KEY, "WallpaperStyle", dt_style, sizeof dt_style);
        if (!dt_set("1", "0")) FAIL(31, "SPI_SETDESKWALLPAPER failed");
        char got[MAX_PATH];
        if (!SystemParametersInfoA(SPI_GETDESKWALLPAPER, sizeof got, got, 0) || !sieq(got, dt_path)) FAIL(31, "SPI_GETDESKWALLPAPER: not the new picture");
        if (!reg_read(HKEY_CURRENT_USER, DT_KEY, "Wallpaper", got, sizeof got) || !sieq(got, dt_path)) FAIL(31, "Wallpaper not in the registry");
        if (!wp_loaded || wp_style != WP_TILE) FAIL(32, "WM_SETTINGCHANGE did not load the tiled picture");
        if (!is_red(dt_pixel(xt + 1, y)) || !is_green(dt_pixel(xt + 2, y))) FAIL(33, "the tiled wallpaper is not on the screen");
        return;
    }
    case 1: {
        if (!dt_set("0", "0")) FAIL(31, "SPI_SETDESKWALLPAPER failed");
        int x0 = (scr_w - 4) / 2, y0 = (scr_h - 2) / 2;
        if (!wp_loaded || wp_style != WP_CENTER) FAIL(32, "no centred picture");
        if (!near_(dt_pixel(xt + 1, y), GetSysColor(COLOR_BACKGROUND))) FAIL(34, "no background colour around the centred picture");
        if (!is_red(dt_pixel(x0, y0)) || !is_green(dt_pixel(x0 + 3, y0 + 1))) FAIL(34, "the centred picture is not in the middle");
        return;
    }
    case 2:
        if (!dt_set("0", "2")) FAIL(31, "SPI_SETDESKWALLPAPER failed");
        if (!wp_loaded || wp_style != WP_STRETCH) FAIL(32, "no stretched picture");
        if (!is_red(dt_pixel(scr_w * 3 / 8, y)) || !is_green(dt_pixel(scr_w * 5 / 8, y))) FAIL(35, "the stretched picture does not cover the screen");
        return;
    case 3:     /* the user's settings back */
        reg_write(HKEY_CURRENT_USER, DT_KEY, "TileWallpaper", dt_had_tile ? dt_tile : NULL);
        reg_write(HKEY_CURRENT_USER, DT_KEY, "WallpaperStyle", dt_had_style ? dt_style : NULL);
        SystemParametersInfoA(SPI_SETDESKWALLPAPER, 0, dt_old, SPIF_UPDATEINIFILE | SPIF_SENDCHANGE);
        DeleteFileA(dt_path);
        if (!dt_old[0] && wp_loaded) FAIL(36, "the wallpaper did not go away");
        /* the shortcut menu of the empty desktop; ticks go on inside it */
        PostMessageA(desk, WM_CONTEXTMENU, (WPARAM)desk, MAKELPARAM(xt - 40, y - 40));
        return;
    case 4:
        if (!deskmenu_open || !deskmenu_last) FAIL(37, "a right click on the desktop opened no menu");
        if (GetMenuItemCount(deskmenu_last) != 6 || GetMenuItemID(deskmenu_last, 0) != DM_ARRANGE ||
            GetMenuItemID(deskmenu_last, 3) != DM_REFRESH || GetMenuItemID(deskmenu_last, 5) != DM_PROPERTIES) FAIL(37, "the desktop menu has not Arrange Icons, Refresh and Properties");
        EndMenu();
        return;
    default:
        if (deskmenu_open) {
            if (desk_test_step > 50) test_end(38, "the desktop menu did not close");
            return;
        }
        desk_test_done = 1;
        return;
    }
}

static void test_steps(void)
{
    RECT r;
    char want[128], got[160];
    if (!tray_test_done) {
        tray_tick();
        return;
    }
    if (!desk_test_done) {
        desk_tick();
        return;
    }
    switch (test_step++) {
    case 0:
        if (!startmenu || GetMenuItemCount(startmenu) < 1) FAIL(1, "empty Start menu");
        if (!test_start_folder()) FAIL(19, "the Start Menu folder is not in Programs");
        /* the failure's text, which lists the steps, ends with the one that failed */
        int f = test_desk_folder();
        wsprintfA(got, "the Desktop folders on the desktop, step %d", f);
        if (f) FAIL(19, got);
        f = test_desk_items();
        wsprintfA(got, "a desktop item dragged 1, given up 2, its place read 3, on a small screen 4, renamed 5, "
                       "moved 6, deleted 7, in SHELL.INI 8: step %d", f);
        if (f) FAIL(39, got);
        f = test_dde();
        if (f) FAIL(f, "DDE to PROGMAN: connect 40, group and items 41, requests 42, how commands are written 43, delete 44, a 16-bit program 45");
        if (LoadStringA(inst, IDS_START, want, sizeof want) <= 0 ||
            LoadStringA(inst, IDS_SHELL_LAST, got, sizeof got) <= 0) FAIL(16, "no string resources");
        if (SystemParametersInfoA(SPI_GETWORKAREA, 0, &r, 0) && r.bottom != scr_h - BAR_H) FAIL(2, "work area not set");
        test_wnd = CreateWindowExA(0, "W98RWTest", "Shell test", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                   40, 40, 300, 200, NULL, NULL, inst, NULL);
        if (!test_wnd) test_end(3, "cannot create a window");
        return;
    case 1:
        /* the button goes when the window is hidden and comes back with it;
         * a window with an owner has one only with WS_EX_APPWINDOW */
        static int hid;
        static HWND own;
        switch (hid++) {
        case 0:
            if (!has_task(test_wnd)) FAIL(4, "no task button for a new window");
            ShowWindow(test_wnd, SW_HIDE);
            AGAIN(test_step);
        case 1:
            if (has_task(test_wnd)) FAIL(55, "task button left for a hidden window");
            ShowWindow(test_wnd, SW_SHOWNA);
            own = CreateWindowExA(0, "W98RWTest", "Owned", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                  60, 60, 200, 100, test_wnd, NULL, inst, NULL);
            AGAIN(test_step);
        case 2:
            if (!has_task(test_wnd)) FAIL(55, "no task button for a window shown again");
            if (has_task(own)) FAIL(56, "task button for a window with an owner");
            ShowWindow(own, SW_HIDE);
            SetWindowLongA(own, GWL_EXSTYLE, WS_EX_APPWINDOW);
            ShowWindow(own, SW_SHOW);
            AGAIN(test_step);
        case 3:
            if (!has_task(own)) FAIL(56, "no task button with WS_EX_APPWINDOW");
            DestroyWindow(own);
            break;
        }
        PostMessageA(bar, WM_SYSCOMMAND, SC_TASKLIST, 0);   /* opens the menu; ticks go on inside it */
        return;
    case 2:
        if (!start_down) FAIL(5, "SC_TASKLIST did not open the Start menu");
        EndMenu();
        return;
    case 3: {
        /* Ctrl+Esc pressed for real: the test runner types it through the
         * QEMU monitor (scripts/qemu-input.py), USER32 turns it into
         * SC_TASKLIST for the shell hook window. Then the Windows key alone,
         * which does the same, Win+R (the Run box) and Win+M. Up to 20 s
         * for each key. */
        static const struct { const char *ask; int code; const char *what; } keys[] = {
            { "SHELL: input ctrlesc\n", 50, "Ctrl+Esc did not open the Start menu" },
            { "SHELL: input winkey\n", 59, "the Windows key did not open the Start menu" },
            { "SHELL: input winr\n", 60, "Win+R did not open the Run box" },
            { "SHELL: input winm\n", 61, "Win+M did not minimize the window" },
        };
        static int tries, k;
        if (k < 2 ? start_down : k == 2 ? runwnd != NULL : IsIconic(test_wnd)) {
            if (k < 2) EndMenu();
            else if (k == 2) DestroyWindow(runwnd);
            else {
                minimize_undo();
                if (IsIconic(test_wnd)) FAIL(61, "Win+Shift+M did not bring the window back");
                return;
            }
            k++;
            tries = 0;
            AGAIN(test_step);
        }
        if (start_down) AGAIN(test_step);       /* still closing */
        if (!tries) debug_out(keys[k].ask);
        if (++tries > 66) FAIL(keys[k].code, keys[k].what);
        AGAIN(test_step);
    }
    case 4:
        if (start_down) FAIL(6, "Start menu did not close");
        DestroyWindow(test_wnd);
        return;
    case 5:
        if (has_task(test_wnd)) FAIL(7, "task button left after DestroyWindow");
        test_wnd = NULL;
        launch("GUITEST.EXE /P");   /* a Win32 program: a process of its own */
        return;
    case 6: {
        /* its window gets a task button; a click on it activates the window
         * of the other process, WM_CLOSE ends it */
        static int tries;
        DWORD pid = 0;
        test_wnd = FindWindowA(NULL, "GUITEST child");
        if (!test_wnd || !has_task(test_wnd)) {
            if (++tries > 100) FAIL(13, "GUITEST.EXE /P: no window or no task button");
            AGAIN(test_step);
        }
        static int phase, keys;
        if (!phase) {
            GetWindowThreadProcessId(test_wnd, &pid);
            if (pid == GetCurrentProcessId()) FAIL(13, "GUITEST.EXE /P runs in our process");
            if (active != test_wnd) task_click(task_find(test_wnd));
            if (GetForegroundWindow() != test_wnd) FAIL(14, "task button did not activate GUITEST.EXE");
            phase = 1;
            AGAIN(test_step);
        }
        /* Ctrl+Esc while the other process's window is in front: the key
         * is the user's input to the shell, so the Start menu takes the
         * foreground (a full-screen game behind it loses it) */
        if (phase == 1) {
            if (!start_down) {
                if (!keys) debug_out("SHELL: input ctrlesc2\n");
                if (++keys > 66) FAIL(51, "Ctrl+Esc over another program did not open the Start menu");
                AGAIN(test_step);
            }
            if (GetForegroundWindow() != bar) FAIL(52, "Ctrl+Esc over another program: the Start menu did not take the foreground");
            phase = 2;
            EndMenu();
            AGAIN(test_step);
        }
        if (start_down) AGAIN(test_step);
        /* the other program's window covers the screen: the bar goes
         * behind it, and comes back when the program ends (case 7) */
        SetWindowPos(test_wnd, NULL, 0, 0, scr_w, scr_h, SWP_NOZORDER);
        SetForegroundWindow(test_wnd);
        bar_fullscreen_check();
        if (!bar_behind) FAIL(53, "the bar did not go behind a full-screen window");
        /* a message over that window, not owned by it, leaves the bar there;
         * the bar itself comes to the front */
        HWND over = CreateWindowExA(0, "STATIC", "a message", WS_POPUP | WS_VISIBLE, 100, 100, 80, 40, NULL, NULL, inst, NULL);
        DWORD lock = 0;             /* the other program has the last word otherwise */
        SystemParametersInfoA(SPI_GETFOREGROUNDLOCKTIMEOUT, 0, &lock, 0);
        SystemParametersInfoA(SPI_SETFOREGROUNDLOCKTIMEOUT, 0, NULL, 0);
        Sleep(20);
        SetForegroundWindow(over);
        if (GetForegroundWindow() != over) FAIL(58, "the message did not get the foreground");
        bar_fullscreen_check();
        if (!bar_behind) FAIL(58, "the bar came over a full-screen window with a message");
        SetForegroundWindow(bar);
        bar_fullscreen_check();
        if (bar_behind) FAIL(58, "the active bar stayed behind a full-screen window");
        SetForegroundWindow(over);
        bar_fullscreen_check();
        if (!bar_behind) FAIL(58, "the bar stayed over a full-screen window once it was not active");
        DestroyWindow(over);
        SetForegroundWindow(test_wnd);
        bar_fullscreen_check();
        if (!bar_behind) FAIL(58, "the bar did not go behind the full-screen window again");
        SystemParametersInfoA(SPI_SETFOREGROUNDLOCKTIMEOUT, 0, (void *)lock, 0);
        PostMessageA(test_wnd, WM_CLOSE, 0, 0);
        return;
    }
    case 7: {
        static int tries;
        if (IsWindow(test_wnd)) {
            if (++tries > 100) FAIL(15, "GUITEST.EXE /P did not end on WM_CLOSE");
            AGAIN(test_step);
        }
        if (has_task(test_wnd)) FAIL(15, "task button left after GUITEST.EXE ended");
        static int back;
        if (bar_behind || !(GetWindowLongA(bar, GWL_EXSTYLE) & WS_EX_TOPMOST)) {
            if (++back > 10) FAIL(54, "the bar stayed behind after the full-screen program ended");
            AGAIN(test_step);
        }
        /* The user's last input was Ctrl+Esc and the shell has the
         * foreground. A program started by one that has ended since is
         * new and comes to the front all the same, as on Windows 98 */
        static int relaunch;
        if (!relaunch) {
            relaunch = 1;
            tries = 0;
            SetForegroundWindow(bar);
            launch("GUITEST.EXE /L");
            test_wnd = NULL;
            AGAIN(test_step);
        }
        if (relaunch == 1) {
            test_wnd = FindWindowA(NULL, "GUITEST child");
            if (!test_wnd) {
                if (++tries > 100) FAIL(57, "GUITEST.EXE /L: no window");
                AGAIN(test_step);
            }
            if (GetForegroundWindow() != test_wnd) FAIL(57, "a new program did not get the foreground");
            relaunch = 2;
            tries = 0;
            PostMessageA(test_wnd, WM_CLOSE, 0, 0);
            AGAIN(test_step);
        }
        test_wnd = NULL;
        return;
    }
    case 8:
        /* a program whose image does not fit in memory and the swap file
         * (tests/bigimg.c, 1.75 GB of zeros): it ends at once, and the
         * shell says that memory is short */
        launch("BIGIMG.EXE");
        return;
    case 9: {
        static int tries;
        static char text[256];
        HWND box = FindWindowA(NULL, "BIGIMG.EXE");
        if (!box) {
            if (++tries > 100) FAIL(18, "BIGIMG.EXE: no box about the memory");
            AGAIN(test_step);
        }
        /* the box's text is the IDS_NO_MEMORY string */
        HWND c = GetWindow(box, GW_CHILD);
        int seen = 0;
        for (; c && !seen; c = GetWindow(c, GW_HWNDNEXT))
            if (GetWindowTextA(c, text, sizeof text) > 0)
                seen = has_text(text, "BIGIMG.EXE");
        PostMessageA(box, WM_COMMAND, IDOK, 0);
        if (!seen) FAIL(18, "BIGIMG.EXE: the box does not name the program");
        return;
    }
    case 10: {
        /* CreateProcessA: a missing program fails, a DOS program runs (text
         * mode and back) and its exit code arrives */
        static char none[] = "NOSUCH.EXE", dos[] = "XMSTEST.COM";
        PROCESS_INFORMATION pi;
        if (spawn(NULL, none, NULL, &pi) ||
            GetLastError() != ERROR_FILE_NOT_FOUND) FAIL(8, "CreateProcessA of a missing program");
        DWORD code = 1;
        if (!spawn(NULL, dos, NULL, &pi)) FAIL(9, "CreateProcessA XMSTEST.COM failed");
        if (WaitForSingleObject(pi.hProcess, INFINITE) != WAIT_OBJECT_0 ||
            !GetExitCodeProcess(pi.hProcess, &code) || code != 0) FAIL(9, "XMSTEST.COM: no wait or exit code");
        CloseHandle(pi.hProcess);
        launch("@dos");             /* the Start menu's MS-DOS Prompt */
        return;
    }
    case 11: {
        /* the DOS window has a task button; EXIT ends its VM and the window */
        static const BYTE exit_keys[] = { 0x12, 0x2D, 0x17, 0x14, 0x1C };   /* e x i t Enter */
        test_wnd = FindWindowA("W98RW_DosPrompt", NULL);
        if (!test_wnd) FAIL(10, "@dos opened no MS-DOS Prompt window");
        if (!has_task(test_wnd)) FAIL(11, "no task button for the MS-DOS Prompt");
        HMODULE dm = GetModuleHandleA("DOSPRMPT.DLL");
        if (!dm || LoadStringA(dm, IDS_DOS_TITLE, want, sizeof want) <= 0 ||
            !GetWindowTextA(test_wnd, got, sizeof got) || lstrcmpA(want, got)) FAIL(17, "MS-DOS Prompt title is not DOSPRMPT.DLL's string");
        for (int i = 0; i < (int)sizeof exit_keys; i++)
            PostMessageA(test_wnd, WM_KEYDOWN, 0, 1 | (LPARAM)exit_keys[i] << 16);
        return;
    }
    default:
        if (!IsWindow(test_wnd)) {
            test_wnd = NULL;
            test_end(0, "");
        } else if (test_step > 11 + 100) {
            test_end(12, "MS-DOS Prompt did not end on EXIT");
        }
        return;
    }
}

static void test_tick(void)
{
    static int busy;            /* a step that runs a message loop (DDE) is not run again inside it */
    if (busy) return;
    busy = 1;
    test_steps();
    busy = 0;
}
