import os, subprocess, sys, threading, time
sys.path[:0] = ['tests/host', 'scripts']
import serial, w98link
from test_w98link import Agent
class Sock:
    """a COM port as the test agent's socket"""
    def __init__(s, name): s.p = serial.Serial(name, 115200, timeout=.02); s.p.rts = s.p.dtr = True
    def settimeout(s, t): pass
    def recv(s, n):
        d = s.p.read(max(1, s.p.in_waiting))
        if not d: raise __import__('socket').timeout()
        return d
    def sendall(s, b): s.p.write(b)
    def __enter__(s): return s
    def __exit__(s, *a): s.p.close()
files = {}
data = os.urandom(20000); open('a.bin', 'wb').write(data)
def go(exe, port, *a, limit=40):
    t = time.time()
    try:
        r = subprocess.run([*exe, port, *a], capture_output=True, text=True, timeout=limit)
        out = (r.returncode, (r.stdout + r.stderr).replace('\r', '\n').splitlines()[-1:])
    except subprocess.TimeoutExpired: out = 'HANGS'
    print(exe[0] if len(exe) == 1 else 'w98link.py', port, a, out, '%.1f s' % (time.time() - t), flush=True)
new, old, py = ['new.exe'], ['old.exe'], [sys.executable, 'scripts/w98link.py']
for near, far, what in ('COM21', 'COM22', 'all wires'), ('COM23', 'COM24', 'CTS never up'):
    print('---', what, flush=True)
    Agent(Sock(far), files, None).start(); time.sleep(.5)
    for exe in new, py, old:
        go(exe, near, 'hello'); go(exe, near, 'put', 'a.bin', 'C:\\A.BIN'); go(exe, near, 'get', 'C:\\A.BIN', 'b.bin')
        print('same', os.path.exists('b.bin') and open('b.bin', 'rb').read() == data)
        if os.path.exists('b.bin'): os.unlink('b.bin')
    go(new, near, 'hello', '/noflow'); go(new, near, 'reset')
os._exit(0)
