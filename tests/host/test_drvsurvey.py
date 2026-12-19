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

    def test_vmm_registrations_only(self):
        tree = FakeTree(self, kernel__vmm_c="""
    reg (010, s_octal);
    creg (0x11U, c_real);
    reg(0x12, svc_unimpl);
    if (svc_tab[0x13] == fn) return;
    svc_tab [0x14] = fn;
""")
        self.assertEqual(tree.services()[1], {8, 0x11, 0x14})

    def test_invalid_octal_is_a_survey_error(self):
        tree = FakeTree(self, kernel__vmm_c='reg(08, handler);')
        with self.assertRaisesRegex(drvsurvey.SurveyError, 'vmm.c:1: invalid service number 08'):
            tree.services()

    def test_registration_errors_use_source_lines(self):
        tree = FakeTree(self, kernel__newdev_c="""struct ddb dev = { .req_device = 0x40 };
static const struct builtin_svc s[] = {
    { UNKNOWN_BUILTIN, fn },
};
vmm_builtin(&dev, tab, 8, s, 1);
#define C(n, f) tab[n] = (u32)(f)
C(UNKNOWN_MACRO, fn);
static const struct pair a[] = {
    { UNKNOWN_LOOP, fn },
};
tab[a[i].n] = a[i].fn;
""")
        with self.assertRaises(drvsurvey.SurveyError) as e:
            tree.services()
        for line, name in [(3, 'BUILTIN'), (7, 'MACRO'), (9, 'LOOP')]:
            self.assertIn(f'newdev.c:{line}: unknown service name UNKNOWN_{name}', str(e.exception))

    def test_device_tables_with_names(self):
        tree = FakeTree(self, kernel__vxdldr_c="""
#define SVC_NOTIFY 15
struct ddb vxdldr_ddb = { .req_device = 0x27, .name = "VXDLDR  " };
void vxdldr_services(void)
{
    static const struct builtin_svc s[] = {
        { 0, s_get_version },
        { SVC_NOTIFY, s_notify },
    };
    vmm_builtin(&vxdldr_ddb, vxdldr_tab, NSVC, s, sizeof s / sizeof s[0]);
}
""", kernel__vxdsys_c="""
#define TAB_FN(tab, n, fn) ((tab)[n] = (u32)(fn))
#define VTD_GET 2
struct ddb vtd_ddb = { .req_device = 0x05, .name = "VTD     " };
    static const struct builtin_svc vtd[] = { { 0, a }, { VTD_GET, b } };
    vmm_builtin(&vtd_ddb, vtd_tab, sizeof vtd_tab / 4, vtd, 2);
    TAB_FN (vtd_tab, 0x7, c);
    TAB_FN(vtd_tab, 0x8, vtd_unimpl);
""")
        have = tree.services()
        self.assertEqual(have[0x27], {0, 15})
        self.assertEqual(have[0x05], {0, 2, 7})

    def test_any_builtin_device(self):
        # a device in a file the survey has no list for, with two
        # builtin_svc arrays of the same name, a C(n, f) macro, direct
        # stores, a { n, fn } array stored in a loop and unimpl thunks
        tree = FakeTree(self, kernel__newdev_c="""
#define NSVC 0x80
#define DEV_ID 0x40
#define SVC_OPEN 0x32
struct ddb a_ddb = { .req_device = DEV_ID, .name = "A       " };
struct ddb b_ddb = { .req_device = 0x41, .name = "B       " };
static u32 a_tab[NSVC], b_tab[8];
void a_services(void)
{
    static const struct builtin_svc s[] = { { 0x00, a0 }, { SVC_OPEN, a1 } };
    vmm_builtin(&a_ddb, a_tab, NSVC, s, 2);
    for (u32 i = 0; i < NSVC; i++)
        a_tab[i] = vmm_thunk(0x400000 | i, a_unimpl);
#define C(n, f) a_tab[n] = (u32)(f)
    C(0x01, c_mount);
    C(0x02, a_unimpl);
    a_tab[0x10] = (u32)c_x;
    if (a_tab[0x11] == 0) a_tab[0x12] = (u32)a_unimpl;
    static const struct { u32 n; const void *fn; } c[] = { { 0x20, c_y }, { 0x21, c_z } };
    for (u32 i = 0; i < 2; i++)
        a_tab[c[i].n] = (u32)c[i].fn;
}
void b_services(void)
{
    static const struct builtin_svc s[] = { { 0, b0 }, { 3, b3 } };
    vmm_builtin(&b_ddb, b_tab, 8, s, 2);
}
""")
        have = tree.services()
        self.assertEqual(have[0x40], {0x00, 0x32, 0x01, 0x10, 0x20, 0x21})
        self.assertEqual(have[0x41], {0, 3})

    def test_builtin_without_its_array_is_an_error(self):
        tree = FakeTree(self, kernel__newdev_c="""
struct ddb a_ddb = { .req_device = 0x40 };
    vmm_builtin(&a_ddb, a_tab, 8, missing, 1);
""")
        with self.assertRaises(drvsurvey.SurveyError):
            tree.services()


class KernelTest(unittest.TestCase):
    """The real tree: specific services, so that new ones can be added."""

    @classmethod
    def setUpClass(cls):
        cls.have = drvsurvey.our_vxd_services(str(ROOT))

    def test_vfat_services(self):
        self.assertTrue({0x45, 0x46, 0x47, 0x48, 0x49, 0x51, 0x6E, 0x78} <= self.have[0x40])
        self.assertIn(0x5C, self.have[1])
        self.assertIn(0, self.have[7])
        self.assertIn(0, self.have[0x48])

    def test_registry_services(self):
        for svc in list(range(0x148, 0x153)) + [0x155, 0x15E, 0x16F, 0x176]:
            self.assertIn(svc, self.have[1], hex(svc))

    def test_profile_services(self):
        for svc in (0xAB, 0xAD, 0xAF, 0xB1, 0xB3, 0xB4):
            self.assertIn(svc, self.have[1], hex(svc))

    def test_vxdldr_notify(self):
        self.assertIn(15, self.have[0x27])

    def test_builtin_file_system_devices(self):
        # IFSMGR, VCDFSD and VCACHE (kernel/ifsmgr.c, vcache.c)
        for dev, svcs in ((0x40, (0x00, 0x01, 0x32, 0x35)), (0x41, (0,)), (0x48B, (0, 1, 4))):
            for svc in svcs:
                self.assertIn(svc, self.have[dev], '%xh.%x' % (dev, svc))

    def test_vcdfsd_logging_stubs_do_not_count(self):
        self.assertFalse(self.have[0x41] & set(range(1, 8)))

    def test_directsound(self):
        self.assertTrue({0, 1, 2} <= self.have[0x357E])

    def test_vmm_floor(self):
        # 225 VMM services at d973a3e (#448); may grow, must not shrink
        self.assertGreaterEqual(len(self.have[1]), 225)


if __name__ == '__main__':
    unittest.main()
