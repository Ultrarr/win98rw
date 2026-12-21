#!/usr/bin/env python3
"""Types keys and moves the mouse in QEMU for DITEST, DOSPRMPT /T /K
(Alt+Enter), SHELL /T (Ctrl+Esc) and USBTEST (which also has its flash
drive pulled and put back).

Usage: qemu-input.py LOG SOCKET
Follows the debug console log LOG. When a test prints "<name>: input <step>"
it sends that step's commands to the QEMU monitor at the Unix
socket SOCKET (-monitor unix:SOCKET,server,nowait). Ends when QEMU closes
the monitor. SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
import socket
import sys
import time

STEPS = {
    # MOUSTEST in a DOS window. Stay full screen past the keyboard
    # repeat delay before asking the VM to set mode 03h again.
    'dosfull': [('sendkey alt-ret 55', 1.2)],
    'dosmode': [('sendkey f 55', 0.3)],
    'dosback': [('sendkey alt-ret 55', 0.3)],
    'dosread': [('sendkey r 55', 0.3)],
    # A held for a second, Shift+B, the grey Right arrow (E0h 4Dh)
    'keys': [('sendkey a 1000', 1.6), ('sendkey shift-b', 0.6), ('sendkey right', 0.4)],
    # 10 right and 20 down, 5 left, the left button, one wheel notch away
    'mouse': [('mouse_move 10 20', 0.3), ('mouse_move -5 0', 0.3), ('mouse_button 1', 0.3),
              ('mouse_button 0', 0.3), ('mouse_move 0 0 1', 0.3)],
    # USER32's cursor: 10 right and 20 down, then 5 left
    'cursor': [('mouse_move 10 20', 0.3), ('mouse_move -5 0', 0.3)],
    # moving and sizing a window: the left button held over two small
    # moves (each under 7 counts: no acceleration)
    'drag': [('mouse_button 1', 0.3), ('mouse_move 5 3', 0.3), ('mouse_move 5 3', 0.3), ('mouse_button 0', 0.3)],
    'size': [('mouse_button 1', 0.3), ('mouse_move 6 4', 0.3), ('mouse_move 6 4', 0.3), ('mouse_button 0', 0.3)],
    # USBTEST: the same on the USB mouse (the last one plugged in gets
    # the monitor's movements), U, S, B on the USB keyboard
    'usbmouse': [('mouse_move 10 20', 0.3), ('mouse_move -5 0', 0.3), ('mouse_move 0 0 1', 0.3)],
    # SHELL /T: Ctrl+Esc opens the Start menu
    'ctrlesc': [('sendkey ctrl-esc', 0.4)],
    # SHELL /T: Ctrl+Esc again, with another program's window in front
    'ctrlesc2': [('sendkey ctrl-esc', 0.4)],
    'usbkeys': [('sendkey u', 0.4), ('sendkey s', 0.4), ('sendkey b', 0.4)],
    # the flash drive pulled out and, two seconds later, put back
    'usbunplug': [('device_del stick', 2.0), ('device_add usb-storage,drive=st,id=stick2', 0.5)],
}


def connect(path, deadline):
    while time.time() < deadline:
        try:
            s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            s.connect(path)
            s.setblocking(False)
            return s
        except OSError:
            time.sleep(0.1)
    return None


def main():
    log, sock = sys.argv[1], sys.argv[2]
    mon = connect(sock, time.time() + 30)
    if not mon:
        print('qemu-input: no monitor at', sock, file=sys.stderr)
        return 1
    pos, buf, done = 0, '', set()
    while True:
        try:                                # QEMU still there? (drain its output)
            if mon.recv(4096) == b'':
                return 0
        except BlockingIOError:
            pass
        except OSError:
            return 0
        try:
            with open(log, 'rb') as f:
                f.seek(pos)
                data = f.read()
                pos += len(data)
        except FileNotFoundError:
            data = b''
        buf += data.decode('latin-1')
        while '\n' in buf:
            line, buf = buf.split('\n', 1)
            line = line.strip()
            for who in ('DITEST: input ', 'USBTEST: input ', 'SHELL: input ', 'DOSPRMPT: input '):
                if line.startswith(who):
                    break
            else:
                continue
            if True:
                step = line[len(who):]
                if step in STEPS and step not in done:
                    done.add(step)
                    time.sleep(0.3)
                    for cmd, pause in STEPS[step]:
                        try:
                            mon.sendall((cmd + '\n').encode())
                        except OSError:
                            return 0
                        time.sleep(pause)
        time.sleep(0.05)


if __name__ == '__main__':
    sys.exit(main())
