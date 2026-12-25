"""tools/kerninit.py: what the check of the linked kernel lets through and
what it stops, on kernels of a few lines.
SPDX-License-Identifier: GPL-2.0-or-later"""
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]

GOOD = '''
#define INIT __attribute__((section(".init.text"), noinline))
#define INITBSS __attribute__((section(".bss.init")))
int stays, table[2] INITBSS;
int usb_put_(int);
void rest(void);
INIT int boot_only(int i) { table[i] = i; return table[0]; }
__attribute__((section(".boot"))) void _start(void) { stays = boot_only(1); rest(); }
__attribute__((noinline)) void rest(void) { usb_put_(stays); }
'''
USB = '''
int usb_state;
__attribute__((noinline)) int usb_put_(int v) { return usb_state += v; }
__attribute__((noinline)) int usb_inner(void) { return usb_put_(1); }
'''


class KernInit(unittest.TestCase):
    def check(self, extra):
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            flags = ['-m32', '-O1', '-ffreestanding', '-fno-pie', '-fno-stack-protector', '-fno-asynchronous-unwind-tables']
            objects = []
            for name, text in (('main', GOOD + extra), ('usb', USB)):
                (tmp / f'{name}.c').write_text(text)
                subprocess.run(['gcc', *flags, '-c', '-o', tmp / f'{name}.o', tmp / f'{name}.c'], check=True)
                objects.append(tmp / f'{name}.o')
            subprocess.run(['gcc', '-m32', '-nostdlib', '-static', '-no-pie', '-Wl,--build-id=none', '-Wl,--emit-relocs',
                            '-Wl,--no-warn-rwx-segments', f'-Wl,-T,{ROOT}/kernel/kernel.ld', '-o', tmp / 'k.elf', *objects],
                           check=True)
            done = subprocess.run(['python3', ROOT / 'tools/kerninit.py', tmp / 'k.elf'], capture_output=True, text=True)
            return done.returncode, done.stderr

    def test_good(self):
        self.assertEqual(self.check(''), (0, ''))

    def test_call_into_the_start(self):
        code, said = self.check('int late(void) { return boot_only(0); }')
        self.assertEqual(code, 1)
        self.assertIn('late', said)
        self.assertIn('boot_only', said)

    def test_data_of_the_start(self):
        code, said = self.check('int late(int i) { return table[i]; }')
        self.assertEqual(code, 1)
        self.assertIn('late', said)

    def test_address_in_a_table(self):
        code, said = self.check('int (*const calls[1])(int) = { boot_only };')
        self.assertEqual(code, 1)
        self.assertIn('boot_only', said)

    def test_usb_past_its_gate(self):
        code, said = self.check('int usb_inner(void); int late(void) { return usb_inner(); }')
        self.assertEqual(code, 1)
        self.assertIn('usb_inner', said)


if __name__ == '__main__':
    unittest.main()
