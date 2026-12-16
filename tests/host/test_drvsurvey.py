"""Host tests of tools/drvsurvey.py's inventory of the VxD services the
kernel registers. No driver pack and no build needed."""

from pathlib import Path
from tempfile import TemporaryDirectory
import importlib.util
import unittest

ROOT = Path(__file__).resolve().parents[2]
_spec = importlib.util.spec_from_file_location('drvsurvey', ROOT / 'tools' / 'drvsurvey.py')
drvsurvey = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(drvsurvey)

KERNEL_FILES = ('vmm.c', 'vmmpage.c', 'vmmev.c', 'config.c', 'vpicd.c', 'vdmad.c',
                'v86mmgr.c', 'vxdldr.c', 'vdd.c', 'ios.c', 'configmg.c', 'vxdsys.c')


class FakeTree:
    """A minimal win98rw tree: empty kernel sources unless given."""

    def __init__(self, test, **files):
        tmp = TemporaryDirectory()
        test.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        (self.root / 'kernel').mkdir()
        (self.root / 'common' / 'vendor').mkdir(parents=True)
        (self.root / 'ntkern' / 'vxd').mkdir(parents=True)
        (self.root / 'ntkern' / 'vxd' / 'ddb.asm').write_text('')
        for name in KERNEL_FILES:
            (self.root / 'kernel' / name).write_text('')
        for name, text in files.items():
            path = name.replace('__', '/')          # kernel__vmm_c: kernel/vmm.c
            (self.root / (path[:-2] + '.' + path[-1])).write_text(text)

    def services(self):
        return drvsurvey.our_vxd_services(str(self.root))


HEADER = """#ifndef H
#define H
#define VMM_REG_OPEN_KEY   0x148
#define VMM_REG_ALIAS      VMM_REG_OPEN_KEY
#define VMM_REG_PAREN      (0x155u)
#define VMM_REG_UNUSED     0x15F   /* defined, never registered */
#endif
"""


class InventoryTest(unittest.TestCase):
    def test_numbers_and_names(self):
        tree = FakeTree(self, common__vendor__registry_h=HEADER, kernel__config_c="""
#include "../common/vendor/registry.h"
#define LOCAL_SVC 0xAB
    reg(LOCAL_SVC, s_decimal);
    reg(0xAD, s_fixed);
    creg(VMM_REG_OPEN_KEY, c_open);
    creg(VMM_REG_ALIAS, c_open2);
    creg(VMM_REG_PAREN, c_flush);
    creg(334, c_dec);
""")
        self.assertEqual(tree.services()[1], {0xAB, 0xAD, 0x148, 0x155, 334})

    def test_unused_definitions_are_not_services(self):
        tree = FakeTree(self, common__vendor__registry_h=HEADER,
                        kernel__config_c='#include "../common/vendor/registry.h"\n')
        self.assertEqual(tree.services()[1], set())

    def test_comments_are_not_registrations(self):
        tree = FakeTree(self, kernel__vmm_c="""
    /* reg(0x10, s_old); */
    // creg(0x11, c_old);
    reg(0x12, s_new); /* reg(0x13, s_note) */
    puts("reg(0x14, s_text) // not a comment");
""")
        self.assertEqual(tree.services()[1], {0x12})

    def test_unknown_name_is_an_error(self):
        tree = FakeTree(self, kernel__config_c='    creg(VMM_REG_NOWHERE, c_x);\n')
        with self.assertRaises(drvsurvey.SurveyError) as e:
            tree.services()
        self.assertIn('config.c:1', str(e.exception))
        self.assertIn('VMM_REG_NOWHERE', str(e.exception))

    def test_name_that_is_not_a_number_is_an_error(self):
        tree = FakeTree(self, kernel__config_c='#define SVC_X (BASE + 1)\n    creg(SVC_X, c_x);\n')
        with self.assertRaises(drvsurvey.SurveyError):
            tree.services()

    def test_runtime_index_is_not_a_registration(self):
        tree = FakeTree(self, kernel__vmm_c="""
    for (n = 0; n < 0x200; n++)
        svc_tab[n] = thunk(0x10000 | n, svc_unimpl);
    svc_tab[i] = fn;
    svc_tab[0x20] = fn;
""")
        self.assertEqual(tree.services()[1], {0x20})

    def test_device_tables_with_names(self):
        tree = FakeTree(self, kernel__vxdldr_c="""
#define SVC_NOTIFY 15
    static const struct builtin_svc s[] = {
        { 0, s_get_version },
        { SVC_NOTIFY, s_notify },
    };
""", kernel__vxdsys_c="""
#define VTD_GET 2
struct builtin_svc vtd[] = { { 0, a }, { VTD_GET, b } };
TAB_FN(vtd_tab, 0x7, c)
""")
        have = tree.services()
        self.assertEqual(have[0x27], {0, 15})
        self.assertEqual(have[0x05], {0, 2, 7})


class KernelTest(unittest.TestCase):
    """The real tree: specific services, so that new ones can be added."""

    @classmethod
    def setUpClass(cls):
        cls.have = drvsurvey.our_vxd_services(str(ROOT))

    def test_registry_services(self):
        for svc in list(range(0x148, 0x153)) + [0x155, 0x15E, 0x16F, 0x176]:
            self.assertIn(svc, self.have[1], hex(svc))

    def test_profile_services(self):
        for svc in (0xAB, 0xAD, 0xAF, 0xB1, 0xB3, 0xB4):
            self.assertIn(svc, self.have[1], hex(svc))

    def test_vxdldr_notify(self):
        self.assertIn(15, self.have[0x27])

    def test_vmm_floor(self):
        # 225 VMM services at d973a3e (#448); may grow, must not shrink
        self.assertGreaterEqual(len(self.have[1]), 225)


if __name__ == '__main__':
    unittest.main()
