"""Expect Windows 98 SE results at specific Wine 11.0 checks.

Run on Wine's committed sources, like skip.lst. See docs/directx/winetest.md.
SPDX-License-Identifier: GPL-2.0-or-later
"""

import re


def change(text, old, new):
    if text.count(old) != 1:
        raise SystemExit(f'Wine SE check: expected one occurrence of {old!r}')
    return text.replace(old, new)


def msg(text):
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
    loop = '        if (i == WH_JOURNALRECORD || i == WH_JOURNALPLAYBACK)\n'
    text = change(text, loop, '''        if (i == WH_KEYBOARD_LL)
            ok(!hhook && error == 0xdeadbeef, "unexpected hook %p, error %lu\\n", hhook, error);
        else if (i == WH_JOURNALRECORD || i == WH_JOURNALPLAYBACK)
''')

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


checks = {('user32', 'msg'): msg, ('user32', 'input'): input_hooks,
          ('user32', 'dce'): dce, ('user32', 'monitor'): monitor,
          ('gdi32', 'bitmap'): bitmap, ('gdi32', 'dib'): dib, ('comctl32', 'pager'): pager}
