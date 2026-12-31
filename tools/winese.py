"""Expect Windows 98 SE results at specific Wine 11.0 checks.

Run on Wine's committed sources, like skip.lst. See docs/directx/winetest.md.
SPDX-License-Identifier: GPL-2.0-or-later
"""

import re


def change(text, old, new):
    if text.count(old) != 1:
        raise SystemExit(f'Wine SE check: expected one occurrence of {old!r}')
    return text.replace(old, new)


def msg_listbox(text):
    # With LBS_HASSTRINGS itemData at WM_MEASUREITEM is opaque on SE.
    # Read back the strings through the control. Keep hashing application
    # data for the sorted list without LBS_HASSTRINGS.
    ctrl = 'HWND ctrl = GetDlgItem(msg->hwnd, mis->CtlID);\n                    '
    text = change(text, ctrl + 'is_unicode_data = GetWindowLongA(ctrl, GWL_STYLE) & LBS_HASSTRINGS;',
                  ctrl + 'is_unicode_data = !ctrl || (GetWindowLongA(ctrl, GWL_STYLE) & LBS_HASSTRINGS);')
    test = 'if (is_unicode_data)\n                    seq->lParam = mis->itemData'
    text = change(text, test, '''if (mis->CtlType == ODT_LISTBOX && is_unicode_data)
                    seq->lParam = 0;
                else ''' + test)
    start = text.index('static const struct message wm_lb_addstring_ownerdraw[]')
    seq = text[start:text.index('\n};', start)]
    expected, n = re.subn(r'(WM_MEASUREITEM, [^\n]+?, 0x\w+, )0x\w+', r'\g<1>0', seq)
    if n != 3:
        raise SystemExit('Wine SE check: expected three list box measurements')
    text = change(text, seq, expected)
    start = text.index('static void test_listbox_messages(void)')
    body = text[start:text.index('\n}', start)]
    added = '    ok_sequence(wm_lb_addstring_ownerdraw, "LB_ADDSTRING", FALSE);'
    revised = change(body, added, added + r'''
    {
        char str[16];
        int i;
        for (i = 0; i < 3; i++)
        {
            ret = CallWindowProcA(listbox_orig_proc, listbox, LB_GETTEXTLEN, i, 0);
            ok(ret == 6, "item %d length %Id\n", i, ret);
            if (ret != 6) continue;
            memset(str, 0xff, sizeof(str));
            ret = CallWindowProcA(listbox_orig_proc, listbox, LB_GETTEXT, i, (LPARAM)str);
            ok(ret == 6 && !memcmp(str, "item ", 5) && str[5] == '0' + i && !str[6],
               "unexpected list box text for item %d\n", i);
        }
    }''')
    # The first reset follows deletion of the last item. The others
    # discard a populated list and return one on SE.
    reset = '    ret = SendMessageA(listbox, LB_RESETCONTENT, 0, 0);\n'
    empty = '    ok(ret == LB_OKAY, "expected LB_OKAY, got %Id\\n", ret);'
    parts = revised.split(reset + empty)
    if len(parts) != 5:
        raise SystemExit('Wine SE check: expected four list box resets')
    full = '    ok(ret == 1, "expected 1, got %Id\\n", ret);'
    revised = parts[0] + reset + empty + (reset + full).join(parts[1:])

    # WM_USER+1 inserts an item on SE. Use a marker outside that range.
    # The foreground helper can cover the whole list, leaving an empty clip.
    revised = change(revised, 'CreateWindowExA(0, "TestParentClass"',
                     'CreateWindowExA(WS_EX_TOPMOST, "TestParentClass"')
    marker = '    SendMessageA(listbox, WM_USER+1, 0, 0); /* Mark */'
    revised = change(revised, marker, marker.replace('WM_USER', 'WM_APP') + r'''
    ret = CallWindowProcA(listbox_orig_proc, listbox, LB_GETCOUNT, 0, 0);
    ok(ret == 100, "expected 100 items, got %Id\n", ret);''')
    revised = change(revised, '    todo_wine\n    ok(EqualRect(&rc, &rc1)', '    ok(EqualRect(&rc, &rc1)')
    text = change(text, body, revised)
    start = text.index('static const struct message wm_lb_setcount[]')
    seq = text[start:text.index('\n};', start)]
    count = '    { LB_SETCOUNT, sent|wparam|lparam, 100, 0 },\n'
    create = '    { EVENT_OBJECT_CREATE, winevent_hook|wparam|lparam, OBJID_CLIENT, %d },\n'
    expected = change(seq, count, count + ''.join(create % i for i in range(1, 101)))
    value = '    { EVENT_OBJECT_VALUECHANGE, winevent_hook|wparam|lparam, OBJID_VSCROLL, 0 },\n'
    expected = change(expected, value, value * 3)
    expected = change(expected, '{ WM_USER+1, sent|', '{ WM_APP+1, sent|')
    return change(text, seq, expected.replace('|msg_todo', ''))


def msg_desktop(text):
    # SE has one desktop. Test the unsupported APIs directly, then run all
    # four painting tests in their original worker threads on that desktop.
    start = text.index('static DWORD WINAPI run_in_temp_desktop_thread_func(')
    end = text.index('\n}', start)
    body = text[start:end]
    first = body.index('    temp_desktop = CreateDesktopA(')
    last = body.index('    return 0;', first)
    revised = body[:first] + r'''    SetLastError(0xdeadbeef);
    temp_desktop = CreateDesktopA(temp_desktop_name, NULL, NULL, 0, GENERIC_ALL, NULL);
    ok_(file, line)(!temp_desktop && GetLastError() == ERROR_CALL_NOT_IMPLEMENTED,
                    "CreateDesktopA returned %p, error %lu\n", temp_desktop, GetLastError());
    SetLastError(0xdeadbeef);
    prev_inp_desktop = OpenInputDesktop(0, FALSE, DESKTOP_SWITCHDESKTOP);
    ok_(file, line)(!prev_inp_desktop && GetLastError() == ERROR_CALL_NOT_IMPLEMENTED,
                    "OpenInputDesktop returned %p, error %lu\n", prev_inp_desktop, GetLastError());
    prev_thr_desktop = GetThreadDesktop(GetCurrentThreadId());
    ok_(file, line)(prev_thr_desktop != NULL, "GetThreadDesktop error %lu\n", GetLastError());
    SetLastError(0xdeadbeef);
    result = GetUserObjectInformationA(prev_thr_desktop, UOI_NAME, curr_desktop_name,
                                       sizeof(curr_desktop_name), &length);
    ok_(file, line)(!result && GetLastError() == ERROR_CALL_NOT_IMPLEMENTED,
                    "GetUserObjectInformationA returned %d, error %lu\n", result, GetLastError());
    SetLastError(0xdeadbeef);
    result = SwitchDesktop(prev_thr_desktop);
    ok_(file, line)(!result && GetLastError() == ERROR_CALL_NOT_IMPLEMENTED,
                    "SwitchDesktop returned %d, error %lu\n", result, GetLastError());
    result = SetThreadDesktop(prev_thr_desktop);
    ok_(file, line)(result, "SetThreadDesktop error %lu\n", GetLastError());

    args->test_func();

    ok_(file, line)(GetThreadDesktop(GetCurrentThreadId()) == prev_thr_desktop, "desktop changed\n");
    SetLastError(0xdeadbeef);
    post_inp_desktop = OpenInputDesktop(0, FALSE, DESKTOP_ENUMERATE);
    ok_(file, line)(!post_inp_desktop && GetLastError() == ERROR_CALL_NOT_IMPLEMENTED,
                    "OpenInputDesktop returned %p, error %lu\n", post_inp_desktop, GetLastError());
''' + body[last:]
    text = change(text, body, revised)

    # Still set WS_EX_COMPOSITED in every original case. SE draws these
    # windows without composition, including when the Z order changes.
    start = text.index('static void subtest_swp_paint_regions_(')
    body = text[start:text.index('\n}', start)]
    first = body.index('    is_composition_possible =')
    last = body.index(';', first)
    revised = body[:first] + '    is_composition_possible = FALSE' + body[last:]
    # EqualRgn on SE can report different empty regions after the move.
    # Compare emptiness directly, retaining exact equality for nonempty ones.
    equal = '            rgn_ok = EqualRgn( hrgn_expect_child, hrgn_actual_child );'
    revised = change(revised, equal, '''            if (GetRgnBox(hrgn_expect_child, &rect_child_clip) == NULLREGION)
                rgn_ok = GetRgnBox(hrgn_actual_child, &rect_child_clip) == NULLREGION;
            else
    ''' + equal)
    return change(text, body, revised)


def msg_interthread(text):
    # No activation contexts on SE. Check exports in both threads while
    # keeping the synchronous and asynchronous WM_USER+10 exchanges.
    first = text.index('static const char manifest_dep[] =')
    start = text.index('static void test_interthread_messages(void)', first)
    text = text[:first] + r'''static void check_se_context(void)
{
    HMODULE kernel = GetModuleHandleA("kernel32.dll");
    static const char *names[] = {
        "CreateActCtxW", "GetCurrentActCtx", "ActivateActCtx", "QueryActCtxW",
        "DeactivateActCtx", "ReleaseActCtx"
    };
    unsigned int i;
    ok(kernel != NULL, "kernel32 missing\n");
    for (i = 0; i < ARRAY_SIZE(names); i++)
        ok(!GetProcAddress(kernel, names[i]), "unexpected export %s\n", names[i]);
}

''' + text[start:]
    start = text.index('static void test_interthread_messages(void)')
    body = text[start:text.index('\n}', start)]
    revised = change(body, 'HANDLE hThread, context, handle, event;\n    ULONG_PTR cookie;',
                     'HANDLE hThread, event;')
    first = revised.index('    if (!wnd_event.start_event)')
    last = revised.index('    hThread = CreateThread(', first)
    revised = revised[:first] + r'''    ok(wnd_event.start_event != NULL, "CreateEventA error %lu\n", GetLastError());
    if (!wnd_event.start_event) return;

''' + revised[last:]
    # Dispatch to another thread neither copies the string nor sets an error.
    revised = change(revised, '(!len && GetLastError() == ERROR_MESSAGE_SYNC_ONLY) || broken(len), /* nt4 */',
                     '!len && !buf[0] && GetLastError() == 0xdeadbeef,')
    # A callback address here crashes USER.EXE on SE. Dispatch the
    # window timer without a callback, still to the other thread.
    revised = change(revised, '    msg.lParam = GetWindowLongPtrA(wnd_event.hwnd, GWLP_WNDPROC);',
                     '    msg.lParam = 0;')
    revised = change(revised, '    /* the following test causes an exception in user.exe under win9x */',
                     '    /* Use a window timer without a callback on SE. */')
    first = revised.index('    /* Activation context tests */')
    last = revised.index('    wnd_event.start_event = CreateEventW(', first)
    revised = revised[:first] + '    check_se_context();\n' + revised[last:]
    first = revised.index('    /* context is activated after thread creation')
    last = revised.index('    ret = SendMessageA(wnd_event.hwnd, WM_USER+10', first)
    revised = revised[:first] + revised[last:]
    revised = revised[:revised.index('\n\n    ret = DeactivateActCtx(')]
    revised = change(revised, '    struct wnd_event wnd_event;', '    struct wnd_event wnd_event = {0};')
    for kind in ('SendMessageA', 'PostMessageA'):
        revised = change(revised, kind + '(wnd_event.hwnd, WM_USER+10, 0,',
                         kind + '(wnd_event.hwnd, WM_APP+10, tid,')
    if revised.count('CreateEventW(') != 3:
        raise SystemExit('Wine SE check: expected three interthread events')
    text = change(text, body, revised.replace('CreateEventW(', 'CreateEventA('))
    # SE uses WM_USER+10 for GetScrollInfo(SB_CTL). Its lParam is not an event.
    text = change(text, 'case WM_USER+10:', 'case WM_APP+10:')
    first = text.index('\t    ACTIVATION_CONTEXT_BASIC_INFORMATION basicinfo;')
    last = text.index('\t    if (event) SetEvent(event);', first)
    text = text[:first] + r'''            HANDLE event = (HANDLE)lParam;
            ok(wParam == GetCurrentThreadId(), "wrong receiver thread %lu\n", GetCurrentThreadId());
            ok(!!InSendMessage() == !event, "unexpected delivery mode\n");
            check_se_context();
''' + text[last:]
    # On thread exit neither child procedure sees destroy messages.
    # A foreground change can deactivate the parent before it paints.
    text = change(text, '    { WM_NCDESTROY, sent },  /* actually in grandchild */',
                  '    { WM_ACTIVATEAPP, sent|parent|optional|wparam, FALSE },')
    text = change(text, '    child_event.start_event = wnd_event->start_event;',
                  '    wnd_event->child = child_event.hwnd;\n    child_event.start_event = wnd_event->start_event;')
    text = change(text, 'struct wnd_event\n{\n    HWND hwnd;', 'struct wnd_event\n{\n    HWND hwnd, child;')
    check = '    ok_sequence(WmExitThreadSeq, "destroy child on thread exit", FALSE);'
    return change(text, check, check + r'''
    ok(!IsWindow(wnd_event.child), "child still present after thread exit\n");
    ok(IsWindow(wnd_event.hwnd), "parent lost after thread exit\n");''')


def msg_hooks(text):
    # ANSI calls reach the hooks on SE. Bound the probes themselves:
    # unrestricted nested peeks exhaust the guest stack on SE.
    first = text.index('static LRESULT WINAPI rec_get_message_hook(')
    last = text.index('\n}', text.index('static void test_recursive_messages(', first))
    block = text[first:last]
    revised = block
    for name, count in (('PeekMessage', 6), ('GetMessage', 1), ('PostMessage', 2), ('SetWindowsHookEx', 1)):
        if revised.count(name + 'W(') != count:
            raise SystemExit(f'Wine SE check: unexpected number of {name}W calls')
        revised = revised.replace(name + 'W(', name + 'A(')
    get = '    b = PeekMessageA(&msg, hook_hwnd, 0, 0, PM_NOREMOVE);'
    peek = get + '\n    ok(b, "PeekMessage failed\\n");'
    revised = change(revised, peek, '    if (hook_depth < 18)\n    {\n        ' +
                     peek.strip().replace('\n', '\n    ') + '\n    }')
    revised = change(revised, '15 <= max_hook_depth && max_hook_depth < 45', 'max_hook_depth == 18')
    mouse = 'PeekMessageA(&msg, NULL, WM_MOUSEFIRST, WM_MOUSELAST, PM_REMOVE);'
    if revised.count(mouse) != 2:
        raise SystemExit('Wine SE check: expected both mouse peeks')
    revised = revised.replace(mouse, 'if (hook_depth < 12) ' + mouse)
    revised = change(revised, 'ok(max_hook_depth > 10,', 'ok(max_hook_depth == 12,')
    revised = change(revised, 'ok(max_hook_depth <= 10,', 'ok(max_hook_depth == 4,')
    text = change(text, block, revised)

    # SE accepts global CBT and journal hooks without a module. Remove
    # both before the next test, or the CBT procedure sees other threads.
    start = text.index('static void test_set_hook(void)')
    block = text[start:text.index('\n}\n\nstatic HWND hook_hwnd;', start)]
    first = block.index('    SetLastError(0xdeadbeef);')
    last = block.index('    test_dll_path =', first)
    checks = block[first:last]
    install = '    ok(!hhook, "global hook requires hModule != 0\\n");'
    if checks.count(install) != 2:
        raise SystemExit('Wine SE check: expected two global hooks without a module')
    checks = checks.replace(install, '    ok(!!hhook, "missing global hook\\n");')
    for error in ('ERROR_HOOK_NEEDS_HMOD', 'ERROR_ACCESS_DENIED', 'ERROR_INVALID_FILTER_PROC',
                  'ERROR_INVALID_HOOK_HANDLE'):
        after = '0xdeadbeef, "unexpected error %ld\\n", GetLastError());'
        if error in ('ERROR_HOOK_NEEDS_HMOD', 'ERROR_ACCESS_DENIED'):
            after += '\n    if (hhook) ok(UnhookWindowsHookEx(hhook), "unhook failed\\n");'
        checks = change(checks, error + ', "unexpected error %ld\\n", GetLastError());', after)
    revised = block[:first] + checks + block[last:]

    # All hook types from WH_MIN to WH_MAX leave last error unchanged.
    first = revised.index('        /* Test that setting hooks')
    last = revised.index('        winetest_pop_context();', first)
    revised = revised[:first] + r'''        SetLastError(0xdeadbeef);
        hhook = SetWindowsHookExA(i, p_dummy_hook_proc, test_dll_module, 0);
        error = GetLastError();
        ok(!!hhook == (i != WH_KEYBOARD_LL && i != WH_MOUSE_LL),
           "unexpected global hook %p\n", hhook);
        ok(error == 0xdeadbeef, "unexpected error %lu\n", error);
        if (hhook) ok(UnhookWindowsHookEx(hhook), "unhook failed\n");

        SetLastError(0xdeadbeef);
        hhook = SetWindowsHookExA(i, p_dummy_hook_proc, test_dll_module, GetCurrentThreadId());
        error = GetLastError();
        ok(!!hhook == (i != WH_JOURNALRECORD && i != WH_JOURNALPLAYBACK && i != WH_SYSMSGFILTER &&
                       i != WH_KEYBOARD_LL && i != WH_MOUSE_LL), "unexpected thread hook %p\n", hhook);
        ok(error == 0xdeadbeef, "unexpected error %lu\n", error);
        if (hhook) ok(UnhookWindowsHookEx(hhook), "unhook failed\n");

''' + revised[last:]

    # Inverted ranges and a nonexistent thread still return handles on SE.
    first = revised.index('    /* even process local incontext')
    events = revised[first:]
    for what, count in (('invalid event range', 2), ('invalid tid', 1)):
        check = '    ok(!hwinevent_hook, "SetWinEventHook with ' + what + ' should fail\\n");'
        if events.count(check) != count:
            raise SystemExit('Wine SE check: unexpected event hook checks')
        events = events.replace(check, '    ok(!!hwinevent_hook, "missing event hook\\n");')
    events = change(events, '    todo_wine\n', '')
    for error, count in (('ERROR_HOOK_NEEDS_HMOD', 2), ('ERROR_INVALID_HOOK_FILTER', 2),
                         ('ERROR_INVALID_THREAD_ID', 1)):
        check = '    ok(GetLastError() == ' + error + ', "unexpected error %ld\\n", GetLastError());'
        if events.count(check) != count:
            raise SystemExit('Wine SE check: unexpected event hook errors')
        expected = check.replace(error, '0xdeadbeef')
        if error != 'ERROR_HOOK_NEEDS_HMOD':
            expected += '\n    if (hwinevent_hook) ok(pUnhookWinEvent(hwinevent_hook), "unhook failed\\n");'
        events = events.replace(check, expected)
    events = change(events, 'todo_wine {', '{')
    events = change(events, 'GetLastError() == ERROR_INVALID_HANDLE,', 'GetLastError() == 0xdeadbeef,')
    text = change(text, block, revised[:first] + events)

    # Exercise the injected mouse events in both threads. Neither may
    # arrive through a low-level hook on SE.
    first = text.index('    hCBT_global_hook = SetWindowsHookExA(WH_MOUSE_LL,')
    last = text.index('    hevent = CreateEventA(', first)
    call = text[first:text.index('\n', first)]
    text = text[:first] + '    SetLastError(0xdeadbeef);\n' + call + r'''
    ok(!hCBT_global_hook && GetLastError() == 0xdeadbeef, "hook %p, error %lu\n",
       hCBT_global_hook, GetLastError());

''' + text[last:]
    first = text.index('static const struct message WmMouseLLHookSeq[]')
    last = text.index('    { 0 }', first)
    text = text[:text.index('\n', first) + 1] + text[last:]
    text = change(text, 'skip_mouse_ll_hook_test:\n', '')
    first = text.index('    ret = UnhookWindowsHookEx(hCBT_global_hook);', text.index(call))
    return text[:first] + '    if (hCBT_global_hook) UnhookWindowsHookEx(hCBT_global_hook);\n' + text[text.index('    PostThreadMessageA(', first):]


def msg_hover(text):
    # SE reports a default delay as zero, but remembers an explicit delay.
    first = text.index('static void test_TrackMouseEvent(void)')
    last = text.index('#undef track_hover', first)
    block = text[first:last]
    revised = change(block, 'tme.dwHoverTime == default_hover_time', 'tme.dwHoverTime == 0')
    revised = change(revised, 'tme.dwHoverTime, default_hover_time);', 'tme.dwHoverTime, 0u);')
    query = 'track_query(TME_HOVER, hwnd, default_hover_time);'
    if revised.count(query) != 4:
        raise SystemExit('Wine SE check: expected four default hover queries')
    revised = revised.replace(query, 'track_query(TME_HOVER, hwnd, 0);')
    revised = change(revised, '    track_hover_cancel(hwnd);', '''    track_hover_cancel(hwnd);
    track_query(0, NULL, 0);
    flush_sequence();
    track_hover(hwnd, 150);
    track_query(TME_HOVER, hwnd, 150);
    pump_msg_loop_timeout(default_hover_time, FALSE);
    ok_sequence(WmMouseHoverSeq, "custom hover", FALSE);
    flush_sequence();
    track_query(0, NULL, 0);''')
    return text[:first] + revised + text[last:]


def msg_dispatch(text):
    # With a null PAINTSTRUCT SE returns a DC and paints the frame.
    # Only the ordinary cases always erase.
    first = text.index('static void test_DispatchMessage(void)')
    last = text.index('\n}', first)
    block = text[first:last]
    revised = change(block, '    RECT rect;', '''    static const struct message no_struct[] = {
        { WM_NCPAINT, sent },
        { WM_GETTEXT, sent|defwinproc|optional },
        { WM_GETTEXT, sent|defwinproc|optional },
        { WM_ERASEBKGND, sent|optional },
        { 0 }
    };
    RECT rect;''')
    revised = change(revised, r'''            ok( !hdc, "got valid hdc %p from BeginPaint\n", hdc );
            ok( !EndPaint( hwnd, NULL ), "EndPaint succeeded\n" );
            ok_sequence( WmDispatchPaint, "WmDispatchPaint", FALSE );''', r'''            ok( !!hdc && GetObjectType(hdc) == OBJ_DC, "bad BeginPaint DC %p\n", hdc );
            ok( EndPaint( hwnd, NULL ), "EndPaint failed\n" );
            ok_sequence( no_struct, "BeginPaint without PAINTSTRUCT", FALSE );''')
    return text[:first] + revised + text[last:]


def msg_edit(text):
    # The English SE image has no IME. Keep all status requests and both
    # composition attempts, including the checks for unsolicited characters.
    first = text.index('static DWORD WINAPI test_edit_ime_messages(')
    last = text.index('\n}', first)
    block = text[first:last]
    revised = change(block, '    MSG msg;', '''    MSG msg;
    BOOL us;
    char content[16];
    static const struct message ime_char_only[] = {
        {WM_IME_CHAR, sent | wparam, '0'}, {0}
    };''')
    revised = change(revised, '    hkl = GetKeyboardLayout(0);', '''    hkl = GetKeyboardLayout(0);
    us = hkl == (HKL)0x04090409;''')
    revised, count = re.subn(r'ok\(lr == ([^,]+),(\s*"Got unexpected lr)',
                             r'ok(lr == (us ? 0 : \1),\2', revised)
    if count != 23:
        raise SystemExit('Wine SE check: expected 23 edit IME status checks')
    revised = change(revised, '    himc = ImmGetContext(hwnd);', r'''    himc = ImmGetContext(hwnd);
    if (us) ok(!himc, "unexpected input context %p\n", himc);''')
    for name in ('ImmSetCompositionStringA', 'ImmNotifyIME'):
        check = f'ok(ret, "{name} failed.'
        if revised.count(check) != 2:
            raise SystemExit(f'Wine SE check: expected both {name} calls')
        revised = revised.replace(check, f'ok(!!ret == !us, "unexpected {name} result.')
    if revised.count('if (hkl == korean_hkl)') != 2 or revised.count('ok_sequence(edit_wm_ime_char_seq,') != 2:
        raise SystemExit('Wine SE check: expected both IME sequences')
    revised = revised.replace('if (hkl == korean_hkl)', '''if (us)
        ok_sequence(WmEmptySeq, "no composition without an IME", FALSE);
    else if (hkl == korean_hkl)''')
    revised = revised.replace('ok_sequence(edit_wm_ime_char_seq,',
                              'ok_sequence(us ? ime_char_only : edit_wm_ime_char_seq,')
    revised = change(revised, '    ImmReleaseContext(hwnd, himc);', r'''    ret = ImmReleaseContext(hwnd, himc);
    if (us)
    {
        ok(!ret, "released a null input context\n");
        ok(GetWindowTextA(hwnd, content, sizeof(content)) == 4 && !strcmp(content, "Test"),
           "IME messages changed the text\n");
    }''')
    return text[:first] + revised + text[last:]


def msg_button_paint(text):
    # Changing the text sends one name event and one colour request.
    # A group box also erases its old title before changing the name.
    for seq, colour in (('Button', 'BTN'), ('Static', 'STATIC'), ('Group', 'STATIC')):
        first = text.index('static const struct message WmSetText' + seq + 'Seq[]')
        last = text.index('\n};', first)
        block = text[first:last]
        request = f'    {{ WM_CTLCOLOR{colour}, sent|parent'
        if seq == 'Group':
            duplicate = request + '|msg_todo }, /* FIXME: Missing in Wine */'
            revised = change(block, duplicate + '\n' + duplicate, request + ' },')
        else:
            duplicate = ('    { EVENT_OBJECT_NAMECHANGE, winevent_hook|wparam|lparam|wine_only, 0, 0 },\n'
                         + request + ' },\n')
            revised = change(block, duplicate, '')
            revised = change(revised, 'winevent_hook|wparam|lparam|msg_todo', 'winevent_hook|wparam|lparam')
        text = text[:first] + revised + text[last:]
    # The preceding popup takes the foreground. Restore the parent before
    # recording focus so that reactivation is not counted as a focus event.
    for msg_name in ('WM_PRINTCLIENT', 'WM_PAINT'):
        font = 'ok(hfont2 != GetCurrentObject(hdc, OBJ_FONT), "button[%u]: unexpected font selected after ' + msg_name
        text = change(text, font, font.replace('hfont2 !=', 'prevfont =='))
    first = text.index('static void test_button_messages(void)')
    last = text.index('        log_all_parent_messages++;', first)
    block = text[first:last]
    show = '        ShowWindow(hwnd, SW_SHOW);'
    revised = change(block, show, '''        SetForegroundWindow(parent);
        UpdateWindow(parent);
        flush_events();
''' + show)
    return text[:first] + revised + text[last:]


def msg_device(text):
    # SE rejects all 15 posts without setting last error. Keep checking
    # the wait and the queue even for the seven high-bit notifications.
    first = text.index('static void test_WM_DEVICECHANGE(HWND hwnd)')
    last = text.index('\n}', first)
    block = text[first:last]
    start = block.index('        if (wparams[i] & 0x8000)')
    end = block.index('\n    }', start)
    if block[start:end].count('ok(') != 5:
        raise SystemExit('Wine SE check: expected five device post checks')
    revised = block[:start] + r'''        ok(!ret, "posted device event %#Ix\n", wparams[i]);
        ok(GetLastError() == 0xdeadbeef, "PostMessage error %08lx\n", GetLastError());
        ret = MsgWaitForMultipleObjects(0, NULL, FALSE, 0, QS_POSTMESSAGE);
        ok(ret == WAIT_TIMEOUT, "unexpected queue wake %lx\n", ret);
        ok(!PeekMessageA(&msg, hwnd, WM_DEVICECHANGE, WM_DEVICECHANGE, PM_REMOVE),
           "queued device event %#Ix\n", wparams[i]);''' + block[end:]
    return text[:first] + revised + text[last:]


def scroll(text):
    # Control subclasses receive SBM_SETSCROLLINFO on SE. Keep the
    # original structure checks. SBM_GETSCROLLBARINFO is unsupported.
    text = change(text, 'ok(res == 1, "SBM_GETSCROLLBARINFO returned', 'ok(!res, "SBM_GETSCROLLBARINFO returned')
    # Setting a range adds the requested bar even if the other exists.
    for other, added in [('H', 'V'), ('V', 'H')]:
        case = f'if (bThemeActive || style != WS_{other}SCROLL)'
        start = text.index(case)
        end = text.index('\n    }', start)
        block = text[start:end]
        old = '== style,'
        text = change(text, block, change(block, old, f'== (style | WS_{added}SCROLL),'))
    # Window bars are still uninitialized at WM_CREATE, including
    # when DefWindowProc handled WM_NCCREATE.
    text = change(text, 'ok(h_ret && v_ret, "GetScrollInfo() should return NON-zero ',
                  'ok(!h_ret && !v_ret, "GetScrollInfo() should return zero ')
    for bar in ('horz', 'vert'):
        text = change(text, f'ok({bar}.nMin == 0 && {bar}.nMax == 100,',
                      f'ok({bar}.nMin == 0xdeadbeaf && {bar}.nMax == 0xbaadc0de,')
    return text


def msg_scroll(text):
    # SB_CTL goes through USER's 16-bit scrollbar messages. Turn Wine's
    # diagnostic traces into assertions on the exact message IDs.
    first = text.index('static void test_scroll_messages(')
    last = text.index('\n}', first)
    block = text[first:last]
    check = re.compile(r'    if \(sequence->message != Wm(Get|Set)Scroll(?:Range|Info)Seq\[0\].message\)\n'
                       r'        trace\("([^"]+?) generated unknown message %04x\\n", sequence->message\);')

    def verify(m):
        offset = 10 if m[1] == 'Get' else 9
        return (f'    ok(sequence->message == WM_USER + {offset},\n'
                f'       "{m[2]} generated message %04x\\n", sequence->message);')

    revised, count = check.subn(verify, block)
    if count != 7:
        raise SystemExit(f'Wine SE check: unexpected number of scrollbar probes: {count}')
    text = text[:first] + revised + text[last:]
    first = text.index('static const struct message WmSetScrollRangeHV_NC_Seq[]')
    last = text.index('\n};', first)
    block = text[first:last]
    revised = change(block, '    { EVENT_OBJECT_REORDER, winevent_hook|wparam|lparam|msg_todo, 0, 0 },\n', '')
    return text[:first] + revised + text[last:]


def msg_dialog_creation(text):
    # The opening reorder precedes CREATE for the controls in these
    # dialogs. The foreground WinEvent depends on the previous foreground.
    for name in ('WmCreateDialogParamSeq_1', 'WmCreateDialogParamSeq_3',
                 'WmCreateDialogParamSeq_4', 'create_visible_dialog_seq'):
        first = text.index('struct message ' + name + '[]')
        last = text.index('\n};', first)
        block = text[first:last]
        revised = block.replace('EVENT_SYSTEM_FOREGROUND, winevent_hook|wparam|lparam',
                                'EVENT_SYSTEM_FOREGROUND, winevent_hook|wparam|lparam|optional')
        if name != 'WmCreateDialogParamSeq_1':
            before = 'WM_CREATE' if name.endswith('_4') else 'EVENT_OBJECT_CREATE'
            pos = revised.index('    { ' + before + ',')
            revised = (revised[:pos] + '    { EVENT_OBJECT_REORDER, winevent_hook|wparam|lparam, 0, 0 },\n'
                       + revised[pos:])
        if name.endswith(('_3', '_4')):
            revised = change(revised, 'EM_SETSEL, sent|wparam|lparam, 0, INT_MAX',
                             'EM_SETSEL, sent|wparam|lparam, 0, -2')
        if name == 'create_visible_dialog_seq':
            # Both active and inactive captions occur at creation on SE.
            revised = change(revised, 'WM_NCACTIVATE, sent|wparam, 0 }',
                             'WM_NCACTIVATE, sent|wparam, 0, 0, 1 }')
            pos = revised.index('    { WM_WINDOWPOSCHANGING,')
            revised = revised[:pos] + '    { WM_QUERYNEWPALETTE, sent },\n' + revised[pos:]
        text = text[:first] + revised + text[last:]
    return text


def msg_dialog(text):
    text = msg_dialog_creation(text)
    # Subclass the EDIT in both creation paths. DefWindowProcW returns
    # zero for WM_NCCREATE on SE, so the fourth dialog otherwise fails.
    first = text.index('static LRESULT WINAPI dlg_creation_edit_proc(')
    last = text.index('\n}', text.index('static LRESULT WINAPI test_dlg_proc4(', first))
    block = text[first:last]
    revised = change(block, 'CallWindowProcW(orig_edit_proc,', 'CallWindowProcA(orig_edit_proc,')
    revised = change(revised, 'DefWindowProcW(', 'DefWindowProcA(')
    if revised.count('SetWindowLongPtrW(GetDlgItem(hwnd, 200)') != 2:
        raise SystemExit('Wine SE check: expected both edit subclasses')
    revised = revised.replace('SetWindowLongPtrW(GetDlgItem(hwnd, 200)', 'SetWindowLongPtrA(GetDlgItem(hwnd, 200)')
    text = text[:first] + revised + text[last:]
    text = change(text, 'SetWindowLongW(hchild, GWL_STYLE, GetWindowLongW(hchild, GWL_STYLE) | WS_CHILD);',
                  r'''SetWindowLongA(hchild, GWL_STYLE, GetWindowLongA(hchild, GWL_STYLE) | WS_CHILD);
    ok(GetWindowLongA(hchild, GWL_STYLE) & WS_CHILD, "failed to set WS_CHILD\n");''')
    first = text.index('static void test_enddialog_seq(')
    last = text.index('\n}', first)
    block = text[first:last]
    a = block.index('        /* FIXME: Following two')
    b = block.index('        { WM_NCACTIVATE,', a)
    revised = block[:a] + '''        { WM_QUERYNEWPALETTE, sent },
        { WM_WINDOWPOSCHANGING, sent|wparam, SWP_NOSIZE|SWP_NOMOVE },
''' + block[b:]
    return text[:first] + revised + text[last:]


def msg_callback(text):
    first = text.index('static void test_nullCallback(void)')
    last = text.index('\n}', first)
    block = text[first:last]
    call = 'ret = SendMessageCallbackW('
    check = 'ok(ret, "SendMessageCallbackW failed, error %ld.", GetLastError());'
    if block.count(call) != 3 or block.count(check) != 3:
        raise SystemExit('Wine SE check: expected three Unicode null callback cases')
    revised = block.replace(call, 'SetLastError(0xdeadbeef);\n    ' + call)
    revised = revised.replace(check, r'''ok(!ret && GetLastError() == ERROR_CALL_NOT_IMPLEMENTED,
       "SendMessageCallbackW returned %d, error %ld\n", ret, GetLastError());''')
    revised, count = re.subn(r'(SendMessageCallbackW returned.*?GetLastError\(\)\);'
                             r'(?:\n    ok_sequence\(WmEmptySeq, [^\n]+\n    flush_events\(\);)?'
                             r'\n    ok_sequence\()WmUserSeq', r'\1WmEmptySeq', revised)
    if count != 3:
        raise SystemExit('Wine SE check: expected three missing Unicode deliveries')
    return text[:first] + revised + text[last:]


def msg_abort_menu(text):
    # EndMenu inside WM_ENTERMENULOOP closes the provisional popup before
    # capture. The outer call still tries to initialize it, then fails.
    first = text.index('struct message WmTrackPopupMenuAbort[]')
    last = text.index('\n};', first)
    block = text[first:last]
    a = block.index('    { WM_ENTERMENULOOP,')
    b = block.index('    { EVENT_SYSTEM_MENUPOPUPEND,')
    revised = block[:a] + block[b:]
    revised = change(revised, '    { WM_UNINITMENUPOPUP, sent|lparam, 0, 0 },\n', '')
    revised = change(revised, '    { EVENT_OBJECT_HIDE, winevent_hook|wparam|lparam, 0, 0 },\n', '')
    revised = change(revised, '    { 0 }', '''    { WM_ENTERMENULOOP, sent|wparam|lparam, 1, 0 },
    { WM_INITMENUPOPUP, sent|lparam, 0, 0 },
    { EVENT_SYSTEM_MENUEND, winevent_hook|wparam|lparam, 0, 0 },
    { WM_EXITMENULOOP, sent|wparam|lparam, 1, 0 },
    { 0 }''')
    text = text[:first] + revised.replace('|msg_todo', '') + text[last:]
    first = text.index(' cancel_init_proc(')
    last = text.index('\n}', first)
    block = text[first:last]
    revised = change(block, 'EndMenu() == TRUE, "EndMenu() failed', 'EndMenu() == FALSE, "EndMenu() succeeded')
    text = text[:first] + revised + text[last:]
    return change(text, 'ok_sequence(WmTrackPopupMenuAbort, "WmTrackPopupMenuAbort", TRUE);\n'
                  '    ok(ret == TRUE, "TrackPopupMenu failed',
                  'ok_sequence(WmTrackPopupMenuAbort, "WmTrackPopupMenuAbort", FALSE);\n'
                  '    ok(ret == FALSE, "TrackPopupMenu succeeded')


def msg_menus(text):
    text = msg_abort_menu(text)
    # SE reuses the first popup window. Only the nested popup has a
    # create/destroy pair. Queued keys can defer SHOW until it opens.
    parent = '    { EVENT_OBJECT_PARENTCHANGE, winevent_hook|wparam|lparam, 0, 0 },\n'
    location = '    { EVENT_OBJECT_LOCATIONCHANGE, winevent_hook|wparam|lparam, 0, 0 },\n'
    show = '    { EVENT_OBJECT_SHOW, winevent_hook|wparam|lparam, 0, 0 },\n'
    hide = '    { EVENT_OBJECT_HIDE, winevent_hook|wparam|lparam, 0, 0 },\n'
    for index in (1, 2, 3):
        first = text.index(f'struct message wm_popup_menu_{index}[]')
        last = text.index('\n};', first)
        block = text[first:last]
        a = block.index('    { HCBT_CREATEWND,')
        b = block.index('    { EVENT_SYSTEM_MENUPOPUPSTART,', a)
        block = block[:a] + parent + (location * 2 if index != 3 else '') + block[b:]
        if index != 1:
            a = block.index('    { EVENT_OBJECT_SHOW,')
            block = block[:a] + block[a + len(show):]
            b = block.index('    { EVENT_OBJECT_INVOKED,')
            block = block[:b] + show + block[b:]
            a = block.index('    { EVENT_OBJECT_HIDE,')
            block = block[:a] + block[a + len(hide):]
        a = block.index('    { EVENT_OBJECT_INVOKED,')
        b = block.index('    { EVENT_SYSTEM_MENUPOPUPEND,', a)
        block = block[:a] + block[b:]
        a = block.rindex('    { HCBT_DESTROYWND,')
        b = block.index('    { WM_UNINITMENUPOPUP,', a)
        block = block[:a] + (hide if index != 1 else '') + parent + block[b:]
        if index != 3:
            block = change(block, '{ WM_MENUCOMMAND, sent },',
                           '{ WM_MENUCOMMAND, sent|wparam, %d },' % (200 if index == 1 else 100))
        text = text[:first] + block.replace('|msg_todo', '') + text[last:]
    first = text.index('struct message wm_single_menu_item[]')
    last = text.index('\n};', first)
    block = text[first:last]
    text = text[:first] + change(block, '{ WM_MENUCOMMAND, sent },',
                                 '{ WM_MENUCOMMAND, sent|wparam, MAKEWPARAM(300, 2) },') + text[last:]

    # EndMenu from WM_ENTERIDLE closes the popup before the message is logged.
    for suffix in ('', 'Capture', 'Empty'):
        first = text.index('struct message WmTrackPopupMenu' + suffix + '[]')
        last = text.index('\n};', first)
        block = text[first:last]
        msg = ('WM_EXITMENULOOP, sent|wparam|lparam, 1, 0' if suffix == 'Empty'
               else 'WM_ENTERIDLE, sent|wparam, 2')
        line = '    { ' + msg + ' },'
        revised = change(block, line + '\n', '')
        revised = change(revised, '    { 0 }', line + '\n    { 0 }')
        text = text[:first] + revised + text[last:]
    first = text.index('static void test_sys_menu(void)')
    last = text.index('\n}', first)
    block = text[first:last]
    revised = change(block, 'SetWindowLongW(hwnd, GWL_STYLE, WS_POPUP);',
                     r'''SetWindowLongA(hwnd, GWL_STYLE, WS_POPUP);
    ok(!(GetWindowLongA(hwnd, GWL_STYLE) & WS_SYSMENU), "WS_SYSMENU still set\n");''')
    revised = change(revised, '    ok(state == 0xffffffff,', r'''    ok(GetMenuItemCount(hmenu) == 5, "expected five entries without Close\n");
    ok(state == 0xffffffff,''')
    return text[:first] + revised + text[last:]


def msg_combo(text):
    # Superclassed dropdown on English SE. The edit selects to the end
    # with -1 and sends two messages to its combo when focus leaves.
    for name in ('SetCurSelComboSeq_edit', 'WMSetFocusComboBoxSeq',
                 'SetFocusComboBoxSeq', 'SetFocusButtonSeq', 'SetFocusButtonSeq2'):
        first = text.index('static const struct message ' + name + '[]')
        last = text.index('\n};', first)
        block = text[first:last]
        if 'Button' in name:
            start = block.index('    { CB_GETCOMBOBOXINFO,')
            end = block.index('    { WM_COMMAND,', start)
            block = block[:start] + '''    { CB_GETTOPINDEX, sent|wparam|lparam, 0, 0 },
    { WM_USER + 36, sent|wparam|lparam, 0, 0 },
    { WM_LBUTTONUP, sent|defwinproc|wparam|lparam, 0, -1 },
''' + block[end:]
        else:
            block = change(block, ', 0, INT_MAX }', ', 0, -1 }')
        block = re.sub(r'^    \{ (?:WM_CTLCOLOREDIT|EM_GETPASSWORDCHAR), .*?\|optional \}.*\n',
                       '', block, flags=re.M)
        text = text[:first] + block + text[last:]
    first = text.index('static void test_combobox_messages(')
    last = text.index('\n}', first)
    block, count = re.subn(r'(ok_sequence\((?:WM)?SetFocus(?:Button|ComboBox)Seq2?, "[^"]+", )TRUE',
                           r'\1FALSE', text[first:last])
    if count != 4:
        raise SystemExit('Wine SE check: expected four combo focus sequences')
    marker = '    ShowWindow(combo, SW_HIDE);'
    block = change(block, marker, r'''    {
        static const int choice[] = {4, 13, 1, 42, -2, -1};
        static const int current[] = {4, 13, 1, 1, 1, -1};
        unsigned int i;

        for (i = 1; i < 16; i++)
            ok(SendMessageA(combo, CB_ADDSTRING, 0, (LPARAM)"extra") == i, "add %u failed\n", i);
        for (i = 0; i < ARRAY_SIZE(choice); i++)
        {
            ret = SendMessageA(combo, CB_SETCURSEL, choice[i], 0);
            ok(ret == (i < 3 ? choice[i] : CB_ERR), "selection %d returned %ld\n", choice[i], (long)ret);
            ret = SendMessageA(combo, CB_GETCURSEL, 0, 0);
            ok(ret == current[i], "selection %d left %ld\n", choice[i], (long)ret);
            ret = SendMessageA(combo, CB_GETTOPINDEX, 0, 0);
            if (i == 1)
                ok(ret > 4 && ret <= 13, "unexpected last page %ld\n", (long)ret);
            else
                ok(ret == (i ? 1 : 4), "selection %d scrolled to %ld\n", choice[i], (long)ret);
        }
    }
''' + marker)
    return text[:first] + block + text[last:]


def msg_regions(text):
    # English SE: an inverted RECT is empty.
    first = text.index('    /* Left and right are swapped */')
    last = text.index('    /* flush pending messages */', first)
    before = '''    SetRectRgn( hrgn, 7, 12, 21, 30 );
    check_update_rgn( hwnd, hrgn );'''
    if text[first:last].count(before) != 3:
        raise SystemExit('Wine SE check: expected three inverted rectangles')
    text = text[:first] + text[first:last].replace(before, '    check_update_rgn( hwnd, 0 );') + text[last:]
    # A bounded desktop redraw on SE either leaves the top-level window
    # valid or invalidates the entire client. Check the full sequence and
    # require the subsequent region and frame cases to use the same mode.
    text = change(text, 'static void test_paint_messages(void)\n{',
                  'static void test_paint_messages(void)\n{\n    BOOL desktop_paint;')
    for area in ('&rect, 0', 'NULL, hrgn2'):
        first = text.index(f'    ok(RedrawWindow(0, {area}, RDW_ALLCHILDREN | RDW_INVALIDATE | RDW_FRAME', first)
        if area == '&rect, 0':
            first = text.index('    GetWindowRect( hwnd, &rect );', first)
            first = text.index('    ok(RedrawWindow(0, &rect, 0, RDW_ALLCHILDREN', first)
        last = text.index('    RedrawWindow( hwnd, NULL, NULL, RDW_VALIDATE );', first)
        mode = 'desktop_paint = GetUpdateRect(hwnd, NULL, FALSE);\n    ' if area == '&rect, 0' else ''
        block = change(text[first:last], 'check_update_rgn( hwnd, hrgn );',
                       mode + 'check_update_rgn( hwnd, desktop_paint ? hrgn : 0 );')
        block = change(block, 'WmInvalidateErase, "InvalidateErase"',
                       'desktop_paint ? WmInvalidateErase : WmEmptySeq, "bounded desktop erase"')
        block = change(block, 'WmPaint, "Paint"', 'desktop_paint ? WmPaint : WmEmptySeq, "bounded desktop paint"')
        text = text[:first] + block + text[last:]

    for suffix in ('_clip', 'DeferErase', '_noclip'):
        name = 'WmSWP_FrameChanged' + suffix
        first = text.index('static const struct message ' + name + '[]')
        last = text.index('\n};', first) + 3
        block, count = re.subn(r'^    \{ WM_(?:NCPAINT|ERASE|GETTEXT|PAINT).*?\|parent.*\n',
                               '', text[first:last], flags=re.M)
        if count != 3:
            raise SystemExit('Wine SE check: expected parent frame, text and paint or erase')
        text = text[:last] + '\n' + change(block, name + '[]', name + '_child[]') + text[last:]
        call = 'ok_sequence(' + name + ','
        if text.count(call) != (2 if suffix == 'DeferErase' else 1):
            raise SystemExit('Wine SE check: missing frame check')
        text = text.replace(call, 'ok_sequence(desktop_paint ? ' + name + ' : ' + name + '_child,')
    return text


def msg_timers(text):
    first = text.index('static void test_timers_no_wnd(')
    last = text.index('    if (pSetCoalescableTimer)', first)
    block = text[first:last]
    block = change(block, '''    ok(abs(timer_duration-TIMER_DURATION_EXPECTED)''',
                   '''    /* The SE guest also runs USER timers on the 54.9 ms system tick. */
    ok(abs(timer_duration - 54925) < TIMER_DURATION_TOLERANCE ||
       abs(timer_duration-TIMER_DURATION_EXPECTED)''')
    # A timer already seen without removal survives KillTimer.
    block = change(block, '    /* Check the minimum allowed timeout', r'''    id = SetTimer(NULL, 0, 50, NULL);
    ok(id != 0, "no timer id\n");
    msg.message = 0;
    start = GetTickCount();
    while (!PeekMessageA(&msg, NULL, WM_TIMER, WM_TIMER, PM_NOREMOVE)
           && GetTickCount() - start < 2000) Sleep(1);
    ok(msg.message == WM_TIMER && msg.wParam == id, "missing timer %u\n", (unsigned)id);
    ok(KillTimer(NULL, id), "kill timer failed\n");
    ok(PeekMessageA(&msg, NULL, WM_TIMER, WM_TIMER, PM_REMOVE) && !msg.hwnd && msg.wParam == id,
       "lost peeked timer %u\n", (unsigned)id);
    ok(!PeekMessageA(&msg, NULL, WM_TIMER, WM_TIMER, PM_REMOVE), "duplicate timer\n");

    /* Check the minimum allowed timeout''')
    return text[:first] + block + text[last:]


def msg_notify(text):
    # SE rejects WM_NOTIFY on the asynchronous paths, including a post
    # to the calling thread. Only the W entries set last error.
    first = text.index('static void test_notify_message(')
    last = text.index('\n}', first)
    block = text[first:last]
    for base in ('SendNotifyMessage', 'SendMessageCallback', 'PostMessage', 'PostThreadMessage'):
        for kind in ('A', 'W'):
            api = base + kind
            call = '    ret = ' + api + '('
            block = change(block, call, '    SetLastError(0xface);\n' + call)
            error = '0xface' if kind == 'A' else 'ERROR_CALL_NOT_IMPLEMENTED'
            block = change(block, f'    ok(ret == TRUE, "{api} failed with error %lu\\n", GetLastError());',
                           f'    ok(!ret && GetLastError() == {error}, "{api} returned %d, error %lu\\n", ret, GetLastError());')
    check = '    ok_sequence(WmNotifySeq, "WmNotifySeq", FALSE);'
    if block.count(check) != 8:
        raise SystemExit('Wine SE check: expected eight asynchronous notifications')
    block = block.replace(check, '    ok_sequence(WmEmptySeq, "no asynchronous WM_NOTIFY", FALSE);')
    block = change(block, '    flush_sequence();', '''    flush_sequence();
    SendMessageA(hwnd, WM_NOTIFY, 0x1234, 0xdeadbeef);
    ok_sequence(WmNotifySeq, "synchronous WM_NOTIFY", FALSE);''')
    return text[:first] + block + text[last:]


def msg_names(text):
    # A failed W registration never called either creation procedure
    # on SE. Check the failures, then exercise the original ANSI bytes.
    first = text.index('static LRESULT WINAPI test_create_name_procW(')
    last = text.index('static LRESULT WINAPI changed_window_proc(', first)
    block = text[first:last]
    block = change(block, '    WCHAR name_buf[3];', '''    WCHAR name_buf[3] = {0};
    WNDCLASSA clsA = { 0 };''')
    block = change(block, '    RegisterClassW( &clsW );', r'''    SetLastError(0xface);
    ok(!RegisterClassW(&clsW) && GetLastError() == ERROR_CALL_NOT_IMPLEMENTED,
       "RegisterClassW error %lu\n", GetLastError());''')
    for kind, error in (('W', 'ERROR_CALL_NOT_IMPLEMENTED'), ('A', '0xface')):
        start = block.index('    hwnd = CreateWindowEx' + kind)
        end = block.index('    DestroyWindow( hwnd );', start) + len('    DestroyWindow( hwnd );')
        call = block[start:block.index('    ok(', start)]
        block = block[:start] + '    SetLastError(0xface);\n' + call + f'''    ok(!hwnd && GetLastError() == {error}, "CreateWindowEx{kind} returned %p, error %lu\\n", hwnd, GetLastError());
    ok(!name_buf[0] && !name_buf[1], "unexpected creation callback\\n");''' + block[end:]
    block = r'''static LRESULT WINAPI capture_name_a(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_NCCREATE || msg == WM_CREATE)
    {
        CREATESTRUCTA *cs = (CREATESTRUCTA *)lp;
        ok(!memcmp(cs->lpszName, "\xff\0\x61\x60", 4), "unexpected name at %#x\n", msg);
        *(unsigned *)cs->lpCreateParams |= msg == WM_NCCREATE ? 1 : 2;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

''' + block
    block = change(block, '    UnregisterClassW( L"TestCreateNameClassW", NULL );', r'''    {
        unsigned seen = 0;
        clsA.lpfnWndProc = capture_name_a;
        clsA.lpszClassName = "TestCreateNameClassA";
        ok(RegisterClassA(&clsA) != 0, "RegisterClassA failed\n");
        hwnd = CreateWindowExA(0, clsA.lpszClassName, "\xff\0\x61\x60", WS_POPUP, 0,0,0,0,0,0,0, &seen);
        ok(hwnd && seen == 3, "missing name callbacks %u\n", seen);
        DestroyWindow(hwnd);
        ok(UnregisterClassA(clsA.lpszClassName, NULL), "UnregisterClassA failed\n");
    }''')
    end = text.index('\n}', text.index('static void test_hook_changing_window_proc(', last))
    hook = text[last:end]
    for api in ('DefWindowProc', 'SetWindowLongPtr', 'SetWindowsHookEx', 'SendMessage', 'CreateWindowEx'):
        hook = hook.replace(api + 'W', api + 'A')
    # SE routes WM_USER on its own Static without entering this hook.
    # A registered ANSI class delivers the original message to the hook.
    hook = change(hook, 'L"static"', '"TestWindowClass"')
    hook = change(hook, '    hook = SetWindowsHookExA(', r'''    ok(!!hwnd, "test window creation failed\n");
    hook = SetWindowsHookExA(''')
    return text[:first] + block + hook + text[end:]


def msg_quit(text):
    # The high-word queue mask is ignored on SE. A modal loop with
    # WM_QUIT already waiting ends before reporting DIALOGSTART.
    first = text.index('static const struct message WmQuitDialogSeq[]')
    last = text.index('static const struct message WmNotifySeq[]', first)
    block = text[first:last]
    block = change(block, '    { HCBT_CREATEWND, hook },', '''    { HCBT_CREATEWND, hook },
    { EVENT_OBJECT_REORDER, winevent_hook|wparam|lparam, 0, 0 },''')
    block = change(block, '    { WM_CLOSE, posted },', '''    { WM_CLOSE, posted },
    { WM_QUIT, posted|wparam|lparam, 0x4321, 0x8765 },''')
    block = change(block, '    ok(!ret, "got %x message\\n", msg.message);',
                   r'''    ok(ret && msg.message == WM_QUIT && msg.wParam == 0xbeef,
       "expected the pending quit, got %x\n", msg.message);''')
    block = change(block, '    CreateWindowExA(0, "StopQuitClass",',
                   '    HWND stopped = CreateWindowExA(0, "StopQuitClass",')
    block = change(block, 'ok(!msg.hwnd, "The WM_QUIT hwnd was %p instead of NULL\\n", msg.hwnd);',
                   r'''ok(msg.hwnd == (msg.wParam == 0x4321 ? stopped : NULL),
               "unexpected quit window %p\n", msg.hwnd);''')
    return text[:first] + block + text[last:]


def msg_set_region(text):
    # On SE clearing a region recalculates the frame once, like replacing
    # it. The paint messages depend on whether the window is exposed.
    first = text.index('static const struct message WmSetWindowRgn_clear[]')
    last = text.index('\n};', first) + 3
    text = text[:first] + text[last:]
    return change(text, 'ok_sequence( WmSetWindowRgn_clear,', 'ok_sequence( WmSetWindowRgn,')


def msg_key_menu(text):
    # Both accelerator tables consume Ctrl+N on SE. Only the command
    # follows the queued N press, with no intervening character.
    first = text.index('static const struct message WmCtrlVkN[]')
    last = text.index('\n};', first) + 3
    text = text[:first] + text[last:]
    text = change(text, 'ok_sequence(WmCtrlVkN,', 'ok_sequence(WmCtrlVkN_2,')
    first = text.index('static void test_defwinproc(')
    last = text.index('\n}', first)
    block = text[first:last]
    first_set = block.index('    /* Zero high word')
    check = 'ok(!strcmp(buffA, "test_defwndproc"),'
    if block[first_set:].count(check) != 2:
        raise SystemExit('Wine SE check: expected two title checks')
    block = block[:first_set] + block[first_set:].replace(check, 'ok(!buffA[0],')
    block = change(block, '    DefWindowProcA(child[2], WM_CONTEXTMENU, 0xcafe, 0);',
                   '''    DefWindowProcA(child[2], WM_CONTEXTMENU, 0xcafe, 0);
    ok_sequence(WmEmptySeq, "invalid context source", FALSE);
    DefWindowProcA(child[2], WM_CONTEXTMENU, 0, 0);
    ok_sequence(WmEmptySeq, "null context source", FALSE);
    DefWindowProcA(child[2], WM_CONTEXTMENU, (WPARAM)child[2], 0);''')
    for n in ('1', '2'):
        block = change(block, 'ok_sequence(NCXBUTTONUPSeq' + n + ',', 'ok_sequence(WmEmptySeq,')
    text = text[:first] + block + text[last:]
    for n in ('1', '2'):
        first = text.index('static const struct message NCXBUTTONUPSeq' + n + '[]')
        last = text.index('\n};', first) + 3
        text = text[:first] + text[last:]
    return text


def msg_placement(text):
    # Both resize attempts operate on the minimized icon. Even after
    # switching to WS_POPUP, SE keeps its rectangle. Only the overlapped
    # window gets WM_GETMINMAXINFO.
    for name in ('WmSWP_ResizeSeq', 'WmSWP_ResizePopupSeq'):
        start = text.index('static const struct message ' + name + '[]')
        first = text.index('    { WM_GETMINMAXINFO,', start)
        last = text.index('    { 0 }', first)
        limits = '    { WM_GETMINMAXINFO, sent|defwinproc },\n' if name == 'WmSWP_ResizeSeq' else ''
        text = text[:first] + limits + text[last:]
        check = '    ok_sequence(' + name + ','
        pos = text.rindex('    SetWindowPos(', 0, text.index(check))
        text = text[:pos] + '''    {
        RECT before = {0}, after;
        ok(IsIconic(hwnd) && GetWindowRect(hwnd, &before), "expected minimized window\\n");
''' + '    ' + text[pos:]
        text = change(text, check, '''        ok(GetWindowRect(hwnd, &after) && EqualRect(&before, &after), "icon moved or resized\\n");
    }
''' + check)
    text = change(text, '''    /* popups don't get WM_GETMINMAXINFO */
    SetWindowLongW( hwnd, GWL_STYLE, WS_VISIBLE|WS_POPUP );''',
                  '''    SetWindowLongA( hwnd, GWL_STYLE, WS_VISIBLE|WS_POPUP );
    ok(GetWindowLongA(hwnd, GWL_STYLE) & WS_POPUP, "expected popup style\\n");''')
    first = text.index('static const struct message WmCreateVisibleChildSeq[]')
    last = text.index('\n};', first)
    text = text[:first] + change(text[first:last],
        '    { EVENT_OBJECT_LOCATIONCHANGE, winevent_hook|wparam|lparam|msg_todo, 0, 0 },\n', '') + text[last:]
    first = text.index('    ok(!DrawMenuBar(hwnd),')
    last = text.index('    ok_sequence(', first)
    text = text[:first] + '    SetLastError(0xface);\n' + change(
        text[first:last], 'ERROR_INVALID_WINDOW_HANDLE', '0xface') + text[last:]

    # The shell's topmost windows can cause a second positioning pass,
    # after the palette query. The two client flags do not suppress it.
    for name in ('WmShowPopupExtremeLocationSeq', 'WmShowPopupFirstDrawSeq_1',
                 'WmShowPopupFirstDrawSeq_2', 'WmFirstDrawSetWindowPosSeq1',
                 'WmFirstDrawSetWindowPosSeq4', 'WmFirstDrawSetWindowPosSeq5'):
        start = text.index('static const struct message ' + name + '[]')
        pos = text.index('    { WM_WINDOWPOSCHANGING, sent|optional },', start)
        palette = text.index('    { WM_QUERYNEWPALETTE, sent|optional },', pos)
        end = text.index('\n', palette) + 1
        text = text[:pos] + text[palette:end] + text[pos:palette] + text[end:]
    for n in ('3', '6'):
        name = 'WmFirstDrawSetWindowPosSeq' + n
        start = text.index('static const struct message ' + name + '[]')
        end = text.index('\n};', start) + 3
        text = text[:start] + text[end:]
        for line in text.splitlines():
            if 'test_msg_setpos(' + name in line:
                seq = '4' if n == '6' else '2' if 'SWP_DEFERERASE' in line or 'SWP_NOREDRAW' in line else '1'
                text = change(text, line, line.replace(name, 'WmFirstDrawSetWindowPosSeq' + seq))
    return change(text, 'SendMessageW(hwnd, WM_PAINT, 0, 0);', 'SendMessageA(hwnd, WM_PAINT, 0, 0);')


def msg_scroll_children(text):
    first = text.index('static void test_scrollwindowex(')
    last = text.index('\n}', first)
    block = text[first:last]
    block = change(block, '    RECT rect=', '    RECT child;\n    RECT rect=')
    block = change(block, '''    ShowWindow(hwnd, SW_HIDE);
    flush_sequence();
    flush_events();''', '''    ShowWindow(hwnd, SW_HIDE);
    flush_events();
    flush_sequence();''')
    # Check the displacement independently of WM_MOVE, including the
    # difference between a bounded and an unbounded scroll while hidden.
    pos = block.index('    /* now scroll the child window')
    for x in (20, 30, 35, 45):
        pos = block.index('    ok_sequence(', pos)
        pos = block.index('\n', pos) + 1
        check = '''    ok(GetWindowRect(hchild, &child), "missing child rectangle\\n");
    MapWindowPoints(NULL, hwnd, (POINT *)&child, 2);
    ok(child.left == %d && child.top == %d, "child at %%ld,%%ld\\n", child.left, child.top);
''' % (x, x)
        block = block[:pos] + check + block[pos:]
        if x == 30:
            pos = block.index('    ShowWindow(hwnd, SW_HIDE);', pos)
        elif x != 45:
            pos = block.index('    ret = ScrollWindowEx(', pos)
    return text[:first] + block + text[last:]


def msg_copydata(text):
    # The 64 MiB send fails on a 64 MiB SE guest. Both ends use the
    # same 1 MiB payload, checked byte for byte by the receiving process.
    for decl in ('expected_data_sizes[3] = {0, 64, ', 'LARGE_DATA_SIZE = '):
        text = change(text, decl + '64 * 1024 * 1024', decl + '1024 * 1024')
    return text


def msg_palette(text):
    # SE sometimes omits the foreground event for the current thread.
    # The palette query is visible even then, and precedes any move in Z.
    for name in ('WmSWP_ShowOverlappedSeq', 'WmShowMaxPopupResizedSeq', 'WmShowMaxPopupSeq',
                 'WmCreateMaxPopupSeq', 'WmCreatePopupSeq', 'WmRestoreMinimizedOverlappedSeq',
                 'WmShowRestoreMinimizedOverlappedSeq', 'WmShowVisiblePopupSeq_3', 'WmCreateCustomDialogSeq',
                 'WmShowCustomDialogSeq', 'WmModalDialogSeq', 'WmZOrder',
                 'WmShowPopupExtremeLocationSeq', 'WmShowPopupFirstDrawSeq_1', 'WmShowPopupFirstDrawSeq_2',
                 'WmFirstDrawSetWindowPosSeq1', 'WmFirstDrawSetWindowPosSeq2',
                 'WmFirstDrawSetWindowPosSeq4', 'WmFirstDrawSetWindowPosSeq5'):
        first = text.index('static const struct message ' + name + '[]')
        last = text.index('\n};', first)
        block = text[first:last]
        event = 'EVENT_SYSTEM_FOREGROUND, winevent_hook|wparam|lparam'
        todo = name in ('WmCreateCustomDialogSeq', 'WmShowCustomDialogSeq', 'WmModalDialogSeq', 'WmZOrder',
                        'WmShowRestoreMinimizedOverlappedSeq', 'WmRestoreMinimizedOverlappedSeq')
        before = event + ('|msg_todo,' if todo else ',')
        if block.count(before) != (2 if name == 'WmModalDialogSeq' else 1):
            raise SystemExit('Wine SE check: unexpected foreground events in ' + name)
        block = block.replace(before, event + (',' if name == 'WmRestoreMinimizedOverlappedSeq' else '|optional,'))
        if name == 'WmShowRestoreMinimizedOverlappedSeq':
            block = change(block, event + '|optional, 0, 0 },',
                           '''EVENT_SYSTEM_FOREGROUND, winevent_hook|wparam|lparam|optional, 0, 0 },
    { WM_QUERYNEWPALETTE, sent|wparam|lparam, 0, 0 },''')
        elif name != 'WmRestoreMinimizedOverlappedSeq':
            palette = 'WM_QUERYNEWPALETTE, sent'
            if palette + '|optional }' in block:
                block = change(block, palette + '|optional }', palette + '|wparam|lparam, 0, 0 }')
            else:
                block = change(block, palette + '|wparam|lparam|optional,', palette + '|wparam|lparam,')
        else:
            block = change(block, '    { WM_WINDOWPOSCHANGING, sent|wparam, SWP_NOSIZE|SWP_NOMOVE },',
                           '''    { WM_QUERYNEWPALETTE, sent|wparam|lparam, 0, 0 },
    { WM_WINDOWPOSCHANGING, sent|wparam|optional, SWP_NOSIZE|SWP_NOMOVE },''')
        text = text[:first] + block + text[last:]
    return text


def msg_radio_keys(text):
    # The hook logs a packed key code instead of an MSG pointer. Passing
    # that value to the original procedure stops SE during VK_DOWN.
    first = text.index('static LRESULT CALLBACK button_hook_proc(')
    last = text.index('\n}', first)
    block = change(text[first:last], '    LRESULT ret;', '''    WPARAM original_wp = wParam;
    LPARAM original_lp = lParam;
    LRESULT ret;''')
    block = change(block, 'old_button_proc, hwnd, message, wParam, lParam',
                   'old_button_proc, hwnd, message, original_wp, original_lp')
    text = text[:first] + block + text[last:]
    # VK_DOWN addressed to the dialog moves focus without a synthetic
    # BM_CLICK. No previous group item means VK_UP reaches the dialog.
    first = text.index('static const struct message auto_radio_button_VK_DOWN_dialog[]')
    pos = text.index('    { BM_GETCHECK,', first)
    last = text.index('    { WM_NCHITTEST,', pos)
    text = text[:pos] + text[last:]
    first = text.index('static const struct message auto_radio_button_VK_DOWN_radio3[]')
    last = text.index('\n};', first)
    text = text[:first] + change(text[first:last], '''    { WM_USER, sent|parent, 0, 0 },
    { BM_GETCHECK, sent|wparam|lparam, 0, ID_RADIO1 },''', '    { DM_GETDEFID, sent|parent, 0, 0 },') + text[last:]
    first = text.index('static const struct message auto_radio_button_VK_UP_radio1[]')
    pos = text.index('    { 0 }', first)
    text = text[:pos] + '    { WM_KEYDOWN, sent|parent|wparam, VK_UP, 0 },\n' + text[pos:]
    first = text.index('static void test_autoradio_kbd_move(')
    last = text.index('\n}', first)
    check = 'test_radio(radio1, 1, radio2, 0, radio3, 0);'
    if text[first:last].count(check) != 4:
        raise SystemExit('Wine SE check: expected four radio state checks')
    return text[:first] + text[first:last].replace(check, 'test_radio(radio1, 0, radio2, 1, radio3, 1);') + text[last:]


def msg_restore_events(text):
    # SE reports focus after MINIMIZEEND, even for SW_SHOWNOACTIVATE.
    for active in ('', 'Active'):
        first = text.index('static const struct message WmShowNoActivate' + active + 'MinimizedOverlappedSeq[]')
        start = text.index('    { HCBT_SETFOCUS,', first)
        last = text.index('    { WM_SYNCPAINT,', start)
        events = '''    { HCBT_SETFOCUS, hook },
'''
        if not active:
            events += '''    { HCBT_ACTIVATE, hook },
    { EVENT_SYSTEM_FOREGROUND, winevent_hook|wparam|lparam, 0, 0 },
    { WM_QUERYNEWPALETTE, sent|wparam|lparam, 0, 0 },
    { WM_WINDOWPOSCHANGING, sent|wparam|optional, SWP_NOSIZE|SWP_NOMOVE },
    { WM_NCACTIVATE, sent },
    { WM_GETTEXT, sent|defwinproc|optional },
    { WM_ACTIVATE, sent|wparam, WA_ACTIVE },
    { HCBT_SETFOCUS, hook },
    { EVENT_OBJECT_FOCUS, winevent_hook|wparam|lparam, OBJID_CLIENT, 0 },
    { WM_SETFOCUS, sent|defwinproc },
    { WM_KILLFOCUS, sent },
'''
        text = text[:start] + events + '''    { EVENT_OBJECT_FOCUS, winevent_hook|wparam|lparam, OBJID_CLIENT, 0 },
    { WM_SETFOCUS, sent },
    { WM_ACTIVATE, sent|wparam|lparam, WA_ACTIVE, 0 },
''' + text[last:]
    return text


def msg_events(text):
    # SE lacks CreateEventW. All four events are unnamed and have no
    # text parameter to convert.
    text, count = re.subn(r'CreateEventW\(([^()\n]*,\s*NULL\s*)\)', r'CreateEventA(\1)', text)
    if count != 4:
        raise SystemExit('Wine SE check: expected four unnamed events')
    return text


def msg_timer_tick(text):
    # The SE median for SetTimer(..., 0, ...) is one BIOS tick. Keep
    # the original tolerance around each supported timer resolution.
    first = text.index('static void test_timers(void)')
    last = text.index('    /* Perform the same check on SetSystemTimer', first)
    block = change(text[first:last], '    ok(abs(timer_duration-TIMER_DURATION_EXPECTED)',
                   '''    ok(abs(timer_duration - 54925) < TIMER_DURATION_TOLERANCE ||
       abs(timer_duration-TIMER_DURATION_EXPECTED)''')
    block = change(block, '(%d != ~%d).\\n",', '(%d, expected 54925, 15600 or %d us).\\n",')
    return text[:first] + block + text[last:]


def msg_show_activation(text):
    # On SE the helper thread can still own the foreground when the
    # test starts. A CBT activation may then bring foreground and focus
    # events, in the same order as a change to a different application.
    event = '    { EVENT_SYSTEM_FOREGROUND, winevent_hook|wparam|lparam|optional, 0, 0 },\n'
    focus = '    { EVENT_OBJECT_FOCUS, winevent_hook|wparam|lparam|optional, OBJID_CLIENT, 0 },\n'
    for name in ('WmShowNormal', 'WmShow', 'WmShowMinimized_1', 'WmShowMaximized_1',
                 'WmRestore_1', 'WmShowNoActivate_2', 'WmSWP_HideOverlappedSeq', 'WmEndCustomDialogSeq'):
        first = text.index('static const struct message ' + name + '[]')
        last = text.index('\n};', first)
        block = text[first:last]
        if name in ('WmShowNormal', 'WmEndCustomDialogSeq'):
            block = change(block, event.replace('|optional', ''), event)
        elif name == 'WmShowNoActivate_2':
            # SE sends a complete activation either before or after
            # WM_WINDOWPOSCHANGED, according to SWP_NOACTIVATE.
            pos = block.index('    { HCBT_ACTIVATE,')
            initial = block[:pos].replace(', 0, SWP_NOACTIVATE }', ' }')
            finish = '''    { WM_WINDOWPOSCHANGED, sent|wparam, SWP_SHOWWINDOW|SWP_NOACTIVATE|SWP_FRAMECHANGED|SWP_NOCOPYBITS|SWP_STATECHANGED },
    { WM_MOVE, sent|defwinproc },
    { WM_SIZE, sent|wparam|defwinproc, SIZE_RESTORED },
    { EVENT_OBJECT_LOCATIONCHANGE, winevent_hook|wparam|lparam, 0, 0 },
    { EVENT_SYSTEM_MINIMIZEEND, winevent_hook|wparam|lparam, 0, 0 },
'''
            activate = '    { HCBT_ACTIVATE, hook },\n' + event + '''    { WM_WINDOWPOSCHANGING, sent|wparam|optional, SWP_NOSIZE|SWP_NOMOVE },
    { HCBT_SETFOCUS, hook },
'''
            required = focus.replace('|optional', '')
            early = (initial + activate + required + finish).replace('|SWP_NOACTIVATE', '')
            late = initial.replace(name, name + '_late') + finish + '    { HCBT_SETFOCUS, hook },\n'
            block = early + '    { 0 }\n};\n' + late + activate + required * 2 + '    { 0 }'
        else:
            if 'EVENT_SYSTEM_FOREGROUND' in block:
                block = change(block, event.replace('|optional', '|wine_only'), event)
            else:
                pos = block.index('\n', block.index('    { HCBT_ACTIVATE,')) + 1
                block = block[:pos] + event + block[pos:]
            if name == 'WmSWP_HideOverlappedSeq':
                block = change(block, event, event + '    { WM_QUERYNEWPALETTE, sent|wparam|lparam|optional, 0, 0 },\n')
            elif name != 'WmShowMinimized_1':
                block = change(block, focus.replace('|optional', '|wine_only'), focus)
        text = text[:first] + block + text[last:]
    call = '        ok_sequence(sw[i].msg, comment, sw[i].todo_msg);'
    return change(text, call, '''        if (sw[i].msg == WmShowNoActivate_2 && sequence_cnt > 1 &&
            sequence[1].message == WM_WINDOWPOSCHANGING && (sequence[1].wParam & SWP_NOACTIVATE))
            ok_sequence(WmShowNoActivate_2_late, comment, sw[i].todo_msg);
        else
    ''' + call)


def msg_timer_dispatch(text):
    # SE puts a thunk in the queued timer message. Fabricating an
    # lParam with the callback address stops the guest before entry.
    # Wine names the chain link Prev and MinGW names it Next. Initialize
    # the frame in ABI order and keep the previous head for restoration.
    first = text.index('static void test_timers_exception(DWORD code)')
    last = text.index('\n}', first)
    block = text[first:last]
    start = block.index('    memset(&msg,')
    end = block.index('    ok(count == 1,', start)
    block = block[:start] + r'''    if (!id) return;
    count = 0;
    if (GetMessageA(&msg, NULL, WM_TIMER, WM_TIMER) > 0)
    {
        NT_TIB *tib = (NT_TIB *)NtCurrentTeb();
        EXCEPTION_REGISTRATION_RECORD *previous = tib->ExceptionList;
#if defined(__MINGW32__) && !defined(__WINESRC__)
        /* MinGW declares Handler as stdcall. The x86 SEH dispatcher uses cdecl. */
        EXCEPTION_REGISTRATION_RECORD record = { { previous }, { (PEXCEPTION_ROUTINE)check_timer_exception } };
#else
        EXCEPTION_REGISTRATION_RECORD record = { previous, check_timer_exception };
#endif
        ok(!msg.hwnd && msg.message == WM_TIMER && msg.wParam == id && msg.lParam,
           "unexpected timer %p %x %lx %lx\n", msg.hwnd, msg.message, (DWORD)msg.wParam, (DWORD)msg.lParam);
        escaped_code = 0;
        tib->ExceptionList = &record;
        DispatchMessageA(&msg);
        tib->ExceptionList = previous;
        ok(escaped_code == (msg.lParam == (LPARAM)callback_exception ? 0 : code),
           "timer exception %lx escaped as %lx\n", code, escaped_code);
    }
''' + block[end:]
    block = change(block, 'SetTimer(NULL, 0, 1000, callback_exception)', 'SetTimer(NULL, 0, 1, callback_exception)')
    return text[:first] + '''static volatile DWORD escaped_code;
static DWORD __cdecl check_timer_exception(EXCEPTION_RECORD *rec, EXCEPTION_REGISTRATION_RECORD *frame,
                                            CONTEXT *ctx, EXCEPTION_REGISTRATION_RECORD **dc)
{
    if (rec->ExceptionCode != exception || rec->ExceptionFlags || escaped_code)
        return ExceptionContinueSearch;
    escaped_code = rec->ExceptionCode;
    return ExceptionContinueExecution;
}

''' + block + text[last:]


def msg_parent_status(text):
    # An invalid self-parent can be rejected immediately or leave
    # QS_SENDMESSAGE pending until the window is destroyed on SE.
    first = text.index('static DWORD WINAPI SetParent_thread(')
    last = text.index('\n}', text.index('static void test_setparent_status(', first))
    block = text[first:last]
    block = change(block, '    SetParent(wnd_event->hwnd, wnd_event->hwnd);',
                   '''    SetLastError(0xface);
    parent_result = SetParent(wnd_event->hwnd, wnd_event->hwnd);
    parent_error = GetLastError();''')
    block = change(block, '    DWORD ret;', '    DWORD ret, status;')
    pos = block.index('    /* background thread')
    end = block.index('    CloseHandle(hthread);', pos)
    block = block[:pos] + r'''    ret = MsgWaitForMultipleObjects(1, &hthread, FALSE, 1000, QS_SENDMESSAGE);
    status = GetQueueStatus(QS_SENDMESSAGE);
    ok(ret == WAIT_OBJECT_0 || ret == WAIT_OBJECT_0 + 1, "unexpected wait %lx\n", ret);
    ok(status == (ret == WAIT_OBJECT_0 ? 0 : MAKELONG(QS_SENDMESSAGE, QS_SENDMESSAGE)),
       "wait %lx, status %08lx\n", ret, status);
    ok(DestroyWindow(wnd_event.hwnd), "failed to destroy window\n");
    ok(WaitForSingleObject(hthread, INFINITE) == WAIT_OBJECT_0, "thread did not finish\n");
    if (ret == WAIT_OBJECT_0)
        ok(!parent_result && parent_error == ERROR_INVALID_PARAMETER,
           "immediate result %p, error %lu\n", parent_result, parent_error);
    else
        ok(parent_result == GetDesktopWindow() && !parent_error,
           "delayed result %p, error %lu\n", parent_result, parent_error);
''' + block[end:]
    return text[:first] + 'static HWND parent_result;\nstatic DWORD parent_error;\n\n' + block + text[last:]


def msg_ansi_checks(text):
    # Use ANSI for the hook module and both window-procedure calls.
    text = change(text, 'GetModuleHandleW( NULL ), test_hook_cleanup_hook_proc,',
                  'GetModuleHandleA( NULL ), test_hook_cleanup_hook_proc,')
    text = change(text, 'DefWindowProcW(hwnd, WM_NCCALCSIZE, FALSE, (LPARAM)&default_rect);',
                  'DefWindowProcA(hwnd, WM_NCCALCSIZE, FALSE, (LPARAM)&default_rect);')
    first = text.index('static void test_desktop_winproc(')
    last = text.index('\n}', first)
    block = change(text[first:last], 'ok(res == TRUE, "Failed to set text,',
                   'ok(!res, "Unexpected desktop WM_SETTEXT result,')
    text = text[:first] + block + text[last:]
    first = text.index('static void test_invalid_window(')
    last = text.index('\n}', first)
    if text[first:last].count('ERROR_INVALID_WINDOW_HANDLE') != 2:
        raise SystemExit('Wine SE check: expected both queue filter checks')
    return text[:first] + text[first:last].replace('ERROR_INVALID_WINDOW_HANDLE', '0xdeadbeef') + text[last:]


def msg_hook_focus(text):
    # SetForegroundWindow can return zero on SE even when the target
    # has the keyboard. Verify the target before injecting test input.
    first = text.index('    b = SetForegroundWindow(hook_hwnd);')
    last = text.index('    /* Test a possible recursive WH_KEYBOARD', first)
    block = r'''    b = SetForegroundWindow(hook_hwnd);
    if (!b && GetForegroundWindow() != hook_hwnd)
    {
        simulate_click(TRUE, 50, 50);
        flush_events();
        SetForegroundWindow(hook_hwnd);
    }
    SetFocus(hook_hwnd);
    ok(GetForegroundWindow() == hook_hwnd && GetFocus() == hook_hwnd,
       "hook input target %p, foreground %p, focus %p\n", hook_hwnd, GetForegroundWindow(), GetFocus());

'''
    text = text[:first] + block + text[last:]
    # Release F3 after the two synthetic keydowns, outside the hook checks.
    marker = '    /* Test a recursive WH_MOUSE hook condition */'
    first = text.index(marker, text.index('static void test_recursive_hook('))
    text = text[:first] + '''    keybd_event(VK_F3, 0, KEYEVENTF_KEYUP, 0);
    flush_events();

''' + text[first:]
    # On SE the global hook tests interfere with later synthetic input.
    # Keep them after all the key, mouse and recursion checks.
    text = change(text, '    test_winevents();\n', '')
    text = change(text, '    test_SetForegroundWindow();', '''    test_SetForegroundWindow();
    test_winevents();''')
    # Each retry must inject a press before its two releases.
    text = change(text, '''        ip.type = INPUT_KEYBOARD;
        ip.ki.wVk = VK_MENU;''', '''        ip.type = INPUT_KEYBOARD;
        ip.ki.dwFlags = 0;
        ip.ki.wVk = VK_MENU;''')
    marker = '    /* Alt+E, Enter */'
    first = text.index(marker, text.index('static void test_menu_messages('))
    return text[:first] + '''    keybd_event(VK_MENU, 0, KEYEVENTF_KEYUP, 0);
    flush_events();
''' + text[first:]


def msg_active_restore(text):
    # Restoring an inactive window: without a foreground WinEvent, SE
    # sends WM_NCACTIVATE(FALSE) but still follows it with WM_ACTIVATE.
    name = 'WmRestoreMinimizedOverlappedSeq'
    first = text.index('static const struct message ' + name + '[]')
    last = text.index('\n};', first) + 3
    quiet = change(text[first:last], name, name + 'NoEvent')
    quiet = change(quiet, '    { EVENT_SYSTEM_FOREGROUND, winevent_hook|wparam|lparam, 0, 0 },\n', '')
    quiet = change(quiet, 'WM_NCACTIVATE, sent|wparam, TRUE', 'WM_NCACTIVATE, sent|wparam, FALSE')
    text = text[:last] + '\n\n' + quiet + text[last:]
    # SE can restore directly or reactivate the minimized window first.
    # Check the entire selected sequence, including the paired position change.
    name = 'WmRestoreActiveMinimizedOverlappedSeq'
    first = text.index('static const struct message ' + name + '[]')
    last = text.index('\n};', first) + 3
    seq = text[first:last]
    start = seq.index('    { WM_NCACTIVATE, sent },')
    end = seq.index('    { WM_WINDOWPOSCHANGING, sent|wparam, SWP_FRAMECHANGED')
    direct = change(seq[:start] + seq[end:], name, name + 'Direct')
    text = text[:last] + '\n\n' + direct + text[last:]

    # In isolation SW_MINIMIZE can leave this thread's window active
    # even though another thread owns the foreground. Record it before
    # restoring. The second case still explicitly requires activation.
    marker = 'static void test_defwinproc(void)\n{'
    text = change(text, marker, '''static const struct message *restore_sequence(BOOL active)
{
    int i;
    if (active)
    {
        i = sequence_cnt > 3 && sequence[3].message == WM_GETTEXT ? 4 : 3;
        return sequence_cnt > i && sequence[i].message == WM_WINDOWPOSCHANGING ?
               WmRestoreActiveMinimizedOverlappedSeqDirect : WmRestoreActiveMinimizedOverlappedSeq;
    }
    for (i = 0; i < sequence_cnt; i++)
        if ((sequence[i].flags & winevent_hook) && sequence[i].message == EVENT_SYSTEM_FOREGROUND)
            return WmRestoreMinimizedOverlappedSeq;
    return WmRestoreMinimizedOverlappedSeqNoEvent;
}

''' + marker + '\n    BOOL was_active;')
    call = '''    ShowWindow(hwnd, SW_MINIMIZE);
    flush_events();
    flush_sequence();

    DefWindowProcA(hwnd, WM_SYSCOMMAND, SC_RESTORE, 0);'''
    text = change(text, call, call.replace('    flush_sequence();',
                                           '    was_active = GetActiveWindow() == hwnd;\n    flush_sequence();'))
    text = change(text, 'ok_sequence(WmRestoreMinimizedOverlappedSeq,', 'ok_sequence(restore_sequence(was_active),')
    return change(text, 'ok_sequence(WmRestoreActiveMinimizedOverlappedSeq,', 'ok_sequence(restore_sequence(TRUE),')


def msg(text):
    text = msg_hook_focus(text)
    text = msg_ansi_checks(text)
    text = msg_parent_status(text)
    text = msg_timer_dispatch(text)
    text = msg_show_activation(text)
    text = msg_timer_tick(text)
    text = msg_restore_events(text)
    text = msg_radio_keys(text)
    text = msg_copydata(text)
    text = msg_scroll_children(text)
    text = msg_placement(text)
    text = msg_palette(text)
    text = msg_active_restore(text)
    text = msg_key_menu(text)
    text = msg_set_region(text)
    text = msg_quit(text)
    text = msg_names(text)
    text = msg_notify(text)
    text = msg_timers(text)
    text = msg_regions(text)
    text = msg_combo(text)
    text = msg_menus(text)
    text = msg_callback(msg_dialog(text))
    text = msg_scroll(text)
    text = msg_device(text)
    text = msg_button_paint(text)
    text = msg_edit(text)
    # Destruction of a captured popup on SE includes the capture-end event.
    text = change(text, 'EVENT_SYSTEM_CAPTUREEND, winevent_hook|wparam|lparam|wine_only, 0, 0 }, /* popup */',
                  'EVENT_SYSTEM_CAPTUREEND, winevent_hook|wparam|lparam, 0, 0 }, /* popup */')
    text = msg_dispatch(text)
    text = msg_hover(text)
    text = msg_hooks(text)
    text = msg_interthread(text)
    text = msg_events(text)
    text = msg_desktop(text)
    text = msg_listbox(text)
    # A failed CreateWindowW otherwise leaves the foreground thread
    # with no window. Exercise its creation, subclass and loop on SE.
    start = text.index('static HWND create_foreground_window_(')
    stop = text.index('static void start_foreground_window_thread(', start)
    block = text[start:stop]
    for name in ('CreateWindow', 'GetMonitorInfo', 'DefWindowProc', 'SetWindowLongPtr',
                 'GetMessage', 'DispatchMessage'):
        block = change(block, name + 'W(', name + 'A(')
    block = change(block, 'L"static"', '"static"')
    for name in ('CreateWindow', 'GetMonitorInfo'):
        block = change(block, name + 'W failed', name + 'A failed')
    text = text[:start] + block + text[stop:]

    # All 16 button types can be read with the ANSI call. The W call
    # returns zero even after a successful change to a nonzero type.
    start = text.index('static void test_button_style(void)')
    body = text[start:text.index('\n}', start)]
    query = 'GetWindowLongW(button, GWL_STYLE)'
    if body.count(query) != 2:
        raise SystemExit('Wine SE check: expected both button style queries')
    ansi = body.replace(query, 'GetWindowLongA(button, GWL_STYLE)')
    created = '        ok(button != NULL, "Expected button not null.\\n");'
    ansi = change(ansi, created, created + r'''
        SetLastError(0xdeadbeef);
        ret = GetWindowLongW(button, GWL_STYLE);
        ok(!ret && GetLastError() == ERROR_CALL_NOT_IMPLEMENTED,
           "unexpected wide style %ld, error %lu\n", (LONG)ret, GetLastError());''')
    text = change(text, body, ansi)

    # GetObjectW fails even for a BITMAP on SE. Read all five sizes
    # through GetObjectA, including the images returned by BM_GETIMAGE.
    start = text.index('static void test_button_bm_get_set_image(void)')
    body = text[start:text.index('\n}', start)]
    if body.count('ok(GetObjectW(') != 5:
        raise SystemExit('Wine SE check: expected five button bitmap queries')
    text = change(text, body, body.replace('GetObjectW(', 'GetObjectA('))

    # No WH_KEYBOARD_LL callbacks on SE. Keep the ordinary key, CBT
    # and hot key messages and require the hook installation to fail.
    start = text.index('static const struct message WmHotkeyPressLWIN[]')
    seq = text[start:text.index('static int hotkey_letter;', start)]
    expected, n = re.subn(r'^    \{ WM_(?:SYS)?KEY(?:DOWN|UP), kbd_hook[^\n]*\n', '', seq, flags=re.M)
    if n != 18:
        raise SystemExit(f'Wine SE check: expected 18 low-level keyboard events, got {n}')
    text = change(text, seq, expected)
    install = '    hKBD_hook = SetWindowsHookExA(WH_KEYBOARD_LL, KeyboardHookProc, GetModuleHandleA(NULL), 0);'
    text = change(text, install + '\n    if (!hKBD_hook) win_skip("WH_KEYBOARD_LL is not supported\\n");',
                  '    SetLastError(0xdeadbeef);\n' + install +
                  '\n    ok(!hKBD_hook && GetLastError() == 0xdeadbeef, "unexpected hook %p, error %lu\\n", hKBD_hook, GetLastError());')
    # WM_HOTKEY counts as posted, also in the WM_APP handler.
    query = '    queue_status = GetQueueStatus(QS_HOTKEY);\n'
    check = '    ok((queue_status & (QS_HOTKEY << 16)) == QS_HOTKEY << 16, "expected QS_HOTKEY << 16 set, got %lx\\n", queue_status);'
    if text.count(check) != 3:
        raise SystemExit('Wine SE check: expected three QS_HOTKEY checks')
    cleared = '    ok(!queue_status, "unexpected QS_HOTKEY status %lx\\n", queue_status);'
    text = text.replace(check, cleared)
    text = change(text, 'normal posted WM_HOTKEY messages set QS_HOTKEY',
                  'posted WM_HOTKEY sets QS_POSTMESSAGE only')
    press = '    keybd_event(hotkey_letter, 0, 0, 0);\n' + query + cleared
    text = change(text, press, press + '''
    queue_status = GetQueueStatus(QS_POSTMESSAGE);
    ok(queue_status & (QS_POSTMESSAGE << 16), "missing posted hot key, status %lx\\n", queue_status);''')

    # VK_LMENU alone gives ordinary key messages on SE.
    start = text.index('static void test_hotkey(void)')
    body = text[start:text.index('\n}', start)]
    for flags in ('0', 'KEYEVENTF_KEYUP'):
        key = f'keybd_event(VK_LMENU, 0, {flags}, 0);'
        body = change(body, key, key.replace('VK_LMENU', 'VK_MENU'))
    return text[:start] + body + text[text.index('\n}', start):]


def input_hooks(text):
    # The wide entry point reports ERROR_CALL_NOT_IMPLEMENTED. Keep
    # both input sequences, including all the ordinary key checks.
    for proc in ('ll_hook_kbd_proc', 'll_keyboard_event_wait'):
        call = f'    hook = SetWindowsHookExW( WH_KEYBOARD_LL, {proc}, GetModuleHandleW( NULL ), 0 );'
        start = text.index(call)
        end = text.index('\n}', start)
        block = change(text[start:end], call + '\n    ok_ne( NULL, hook, HHOOK, "%p" );',
                       '    SetLastError( 0xdeadbeef );\n' + call +
                       '\n    ok( !hook && GetLastError() == ERROR_CALL_NOT_IMPLEMENTED, "unexpected hook %p, error %lu\\n", hook, GetLastError() );')
        unhook = 'ok_ret( 1, UnhookWindowsHookEx( hook ) );'
        text = text[:start] + change(block, unhook, 'if (hook) ' + unhook) + text[end:]
    return text


def dce(text):
    text = change(text, 'INT i, rop, def_rop, caps;',
                  'INT i, rop, def_rop, caps, screen_x, screen_y, screen_colors;')
    for cap, saved in [('HORZRES', 'screen_x'), ('VERTRES', 'screen_y'), ('NUMCOLORS', 'screen_colors')]:
        query = f'caps = GetDeviceCaps( hdc, {cap} );'
        before = query + '\n    ok( caps != 0,'
        text = change(text, before, f'{saved} = ' + before)
        text = change(text, query + '\n    ok( caps == 0,',
                      query + f'\n    ok( caps == {saved},')
    return text


def monitor(text):
    for cap, field in [('DESKTOPHORZRES', 'dmPelsWidth'), ('DESKTOPVERTRES', 'dmPelsHeight'),
                       ('VREFRESH', 'dmDisplayFrequency')]:
        text = change(text, f'value == dm->{field}, "Expected {cap} %ld, got %d.\\n",\n'
                      f'            dm->{field}, value);',
                      f'value == 0, "Expected {cap} 0, got %d.\\n", value);')
    return text


def bitmap(text):
    # Only the RGB loop on the monochrome DDB. The palette cases use get_nearest too.
    rgb = 'RGB(r,g,b)'
    before = '    res = SetPixel( hdc, 0, 0, RGB(r,g,b) );'
    text = change(text, before, '''    COLORREF pixel = r + 2 * g + b >= 508 ? 0xffffff : 0;
    COLORREF reply = b == 255 ? RGB(r,g,b) : pixel | ((DWORD)b << 24);

''' + before)
    for call, expected in [(f'SetPixel( hdc, 0, 0, {rgb} )', 'reply'),
                           ('GetPixel( hdc, 0, 0 )', 'pixel'),
                           (f'GetNearestColor( hdc, {rgb} )', 'reply')]:
        prefix = f'res = {call};\n    ok( res == '
        text = change(text, prefix + 'get_nearest( r, g, b )', prefix + expected)
    return text


def dib(text):
    # Each unsupported source accounts for one compare_hash (one image
    # and one bounds entry). Other formats must keep their own references.
    for label, following in [('32-bpp r10g10b10', '32-bpp b6g6r6'),
                             ('32-bpp b6g6r6', '24-bpp'), ('16-bpp b4g4r4', '8-bpp')]:
        start = text.index(f'    /* blitting with {label} source */')
        end = text.index(f'    /* blitting with {following} source */', start)
        call = '    bmp = CreateDIBSection(0, src_bi, DIB_RGB_COLORS, (void**)&src_bits, NULL, 0);'
        old = text[text.index(call, start, end):end]
        if old.count('compare_hash(') != 1 or old.count('CreateDIBSection(') != 1:
            raise SystemExit(f'Wine SE check: unexpected source block {label}')
        text = change(text, old, f'''    src_bits = (BYTE *)1;
{call}
    ok(!bmp && !src_bits, "{label} should be rejected, got %p, %p\\n", bmp, src_bits);
    if (bmp) DeleteObject(bmp);
    current_sha1++;
    current_bounds++;

''')
    for label, following in [('a8b8g8r8', 'r10g10b10'), ('r10g10b10', 'r6g6b6'),
                             ('r6g6b6', '24'), ('444', '8 color')]:
        start = text.index(f'    trace("{label}\\n");')
        end = text.index(f'    trace("{following}\\n");', start)
        call = text.index('    dib = CreateDIBSection(', start, end)
        old = text[call:text.index('    DeleteObject(dib);', call, end) + len('    DeleteObject(dib);')]
        create = old.splitlines()[0]
        text = change(text, old, f'''    bits = (BYTE *)1;
{create}
    ok(!dib && !bits, "{label} should be rejected, got %p, %p\\n", dib, bits);
    if (dib) DeleteObject(dib);''')
    # The last two destinations are monochrome DDBs. Only plain RGB
    # requests carry the blue byte in the reply, never a palette index.
    text = change(text, '        COLORREF s, g;', '''        COLORREF s, g;
        COLORREF blue = i & 0xc0;
        COLORREF pixel = ((i & 7) << 5) + ((i & 0x38) << 3) + blue >= 508 ? 0xffffff : 0;
        COLORREF reply = pixel | (blue << 24);''')
    for row, condition in [('40 + 0', 'is_ddb'), ('80 + j', 'is_ddb && !j')]:
        query = f'g = GetPixel( hdc, i * 2, {row} );'
        if row == '40 + 0':
            query += ' /* retrieve value set with R2_COPYPEN */'
        text = change(text, query + '\n            ok( s == g,',
                      query + f'\n            ok( ({condition}) ? (s == reply && g == pixel) : s == g,')
    return text


def pager(text):
    # Creation has its own assertion. Without a window, there is no size
    # to compare. A failed query on an existing window is still a failure.
    text = change(text, '    RECT rect, rect2;', '    RECT rect = {0}, rect2 = {0};\n    BOOL measured;')
    # The resize checks need both rectangles, the first four only one.
    for rect, expected in [('rect', 6), ('rect2', 2)]:
        query = rf'    GetWindowRect\(\s*pager, &{rect}\s*\);'
        replacement = f'    measured = pager && GetWindowRect(pager, &{rect});'
        if rect == 'rect2':
            replacement = '    measured = measured && GetWindowRect(pager, &rect2);'
        text, n = re.subn(query, replacement, text)
        if n != expected:
            raise SystemExit(f'Wine SE check: expected {expected} queries for {rect}, got {n}')
    text, n = re.subn(r'^    ok\(\s*(?=rect2?\.(?:right|bottom) - rect2?\.)',
                      '    if (!pager) skip("No pager window to measure\\\\n");\n'
                      '    else ok(measured && ', text, flags=re.M)
    if n != 6:
        raise SystemExit(f'Wine SE check: expected six pager measurements, got {n}')
    # SE exports the W entry points but rejects both calls. Check them
    # independently, then exercise both notification formats on real HWNDs.
    begin = text.index('static LRESULT WINAPI test_notifyformat_proc(')
    end = text.index('static void notify_generic_text_handler(', begin)
    block = text[begin:end]
    ansi = change(block, '''return notify_format == NFR_UNICODE ? DefWindowProcW(hwnd, message, wParam, lParam)
                                            : DefWindowProcA(hwnd, message, wParam, lParam);''',
                  'return DefWindowProcA(hwnd, message, wParam, lParam);')
    for wide, narrow, count in [
            ('WNDCLASSW', 'WNDCLASSA', 1), ('RegisterClassW(', 'RegisterClassA(', 1),
            ('CreateWindowW(', 'CreateWindowA(', 3), ('UnregisterClassW(', 'UnregisterClassA(', 1),
            ('GetModuleHandleW(', 'GetModuleHandleA(', 5), ('WC_PAGESCROLLERW', 'WC_PAGESCROLLERA', 1),
            ('L"', '"', 7), ('SendMessageW(', 'SendMessageA(', 6)]:
        if ansi.count(wide) != count:
            raise SystemExit(f'Wine SE check: expected {count} occurrences of {wide} in pager notifyformat')
        ansi = ansi.replace(wide, narrow)
    call = '    bret = register_notifyformat_class();'
    ansi = change(ansi, call, r'''    WNDCLASSW cls = {0};
    DWORD error;

    cls.lpfnWndProc = test_notifyformat_proc;
    cls.hInstance = GetModuleHandleA(NULL);
    cls.lpszClassName = L"Pager notifyformat class";
    SetLastError(0xdeadbeef);
    bret = RegisterClassW(&cls);
    error = GetLastError();
    ok(!bret && error == ERROR_CALL_NOT_IMPLEMENTED, "RegisterClassW returned %d, error %lu\n", bret, error);

    SetLastError(0xdeadbeef);
    child = CreateWindowW(L"STATIC", L"", WS_POPUP, 0, 0, 100, 100, NULL, NULL, cls.hInstance, NULL);
    error = GetLastError();
    ok(!child && error == ERROR_CALL_NOT_IMPLEMENTED, "CreateWindowW returned %p, error %lu\n", child, error);
    if (child) DestroyWindow(child);

''' + call)
    text = change(text, block, ansi)
    # The W notification codes and wide buffers travel through SendMessageA
    # on SE. Keep all the original conversion and reply checks.
    for args in ['PGM_SETCHILD, 0, (LPARAM)child1_wnd', 'WM_NOTIFY, hdr->idFrom, lParam']:
        text = change(text, f'SendMessageW(pager, {args});', f'SendMessageA(pager, {args});')
    return text


checks = {('user32', 'scroll'): scroll, ('user32', 'msg'): msg, ('user32', 'input'): input_hooks,
          ('user32', 'dce'): dce, ('user32', 'monitor'): monitor,
          ('gdi32', 'bitmap'): bitmap, ('gdi32', 'dib'): dib, ('comctl32', 'pager'): pager}
