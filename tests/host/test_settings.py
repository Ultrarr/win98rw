"""Check the Control Panel's switches against both translations and the manual."""

from pathlib import Path
import re
import unittest


ROOT = Path(__file__).resolve().parents[2]
CONTROL = ROOT / "tools/control"


class SettingsTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        table = (CONTROL / "settings.c").read_text(encoding="utf-8")
        cls.options = {}
        cls.ranges = {}
        for kind, args in re.findall(r"^\s*(CH|NUM|TXT)\(([^)]+)\)", table, re.M):
            name, group, _boot, *params = [arg.strip() for arg in args.split(",")]
            if name in cls.options:
                raise ValueError(f"Duplicate switch {name}")
            if kind == "NUM":
                default, low, high = map(int, params)
                cls.ranges[name] = low, high, default
            values = params[0].strip('"').split("|") if kind == "CH" else []
            cls.options[name] = group, values, int(params[1]) if values else None

    def test_manual(self):
        text = (ROOT / "docs/SETTINGS.md").read_text(encoding="utf-8")
        table = text.split("## The switches", 1)[1].split("\n## ", 1)[0]
        documented = {}
        group = "GEN"
        for row in table.splitlines():
            if row.startswith("| Advanced"):
                group = "ADV"
            if not row.startswith("| `"):
                continue
            names, choices = row.split("|")[1:3]
            for name in re.findall(r"`([A-Z0-9_]+)`", names):
                self.assertNotIn(name, documented)
                documented[name] = group, choices
        self.assertEqual(self.options.keys(), documented.keys())
        for name, (group, values, default) in self.options.items():
            with self.subTest(name=name):
                section, cell = documented[name]
                self.assertEqual(section, group)
                if values:
                    choices = re.findall(r"`([^`]+)`", cell)
                    self.assertCountEqual(choices, values)
                    self.assertEqual(choices[0], values[default])
                elif name in self.ranges:
                    bounds = re.search(r"(\d+)[–-](\d+).*default (\d+)", cell)
                    self.assertIsNotNone(bounds, cell)
                    self.assertEqual(tuple(map(int, bounds.groups())), self.ranges[name])

    def test_resource_ids(self):
        header = (CONTROL / "cplres.h").read_text(encoding="utf-8")
        ids = re.findall(r"^#define S_OPT_(\w+)\s+(\d+)", header, re.M)
        self.assertCountEqual([name for name, _ in ids], self.options)
        blocks = [int(number) for _, number in ids]
        self.assertEqual(len(blocks), len(set(blocks)))
        for number in blocks:
            self.assertEqual(number % 4, 0)

    def test_translations(self):
        rc = (CONTROL / "control.rc").read_text(encoding="utf-8")
        languages = re.split(r"^LANGUAGE\s+", rc, flags=re.M)[1:]
        codes = {block.split(",")[0].strip() for block in languages}
        self.assertTrue({"0x09", "0x19"} <= codes)
        for block in languages:
            strings = {}
            for name, offset, text in re.findall(r'S_OPT_(\w+)(?:\s*\+\s*(\d+))?,\s*"(.+)"', block):
                self.assertNotIn((name, int(offset or 0)), strings)
                strings[name, int(offset or 0)] = text
            for name, (_, values, _) in self.options.items():
                with self.subTest(language=block.splitlines()[0], name=name):
                    self.assertIn((name, 0), strings)
                    self.assertIn((name, 1), strings)
                    if values:
                        labels = strings[name, 2].split("|")
                        self.assertEqual(len(labels), len(values))
                        self.assertTrue(all(labels))

    def test_letters(self):
        """The Alt+letter of each control: one per button, no two alike on a page."""
        code = (CONTROL / "control.c").read_text(encoding="utf-8")
        rc = (CONTROL / "control.rc").read_text(encoding="utf-8")
        pages = re.findall(r"^static void (\w+_page)\(void\)\n\{(.*?)^\}", code, re.M | re.S)
        self.assertEqual(len(pages), 8)
        # texts that take the place of another one on the same control
        other = {"mouse_page": ["S_MOU_LEFT", "S_MOU_RIGHT"], "joy_page": ["S_JOY_CAL", "S_JOY_NEXT"]}
        for block in re.split(r"^LANGUAGE\s+", rc, flags=re.M)[1:]:
            text = dict(re.findall(r'^\s+(S_\w+), "(.*)"', block, re.M))
            for page, body in pages:
                buttons = re.findall(r'(?:button|choice)\((S_\w+)|add\("BUTTON", T\((S_\w+)\)', body)
                buttons = {a or b for a, b in buttons}
                names = buttons | set(re.findall(r"label\(T\((S_\w+)\)", body))
                for swap in other.get(page, [None]):
                    shown = names - set(other.get(page, [])) | ({swap} if swap else set())
                    letters = {}
                    for name in sorted(shown):
                        letter = re.search(r"&([^&])", text[name])
                        with self.subTest(language=block.splitlines()[0], page=page, name=name):
                            if name in buttons or name == swap:
                                self.assertIsNotNone(letter)
                            if letter:
                                key = letter[1].upper()
                                self.assertNotIn(key, letters)
                                letters[key] = name
