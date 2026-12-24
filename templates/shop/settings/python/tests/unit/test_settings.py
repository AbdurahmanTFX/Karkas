import json
import pathlib
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2]))
from settings import Settings  # noqa: E402


def editor():
    return Settings({"font": "Mono", "size": 12, "dark": True}, {"size": lambda size: size > 0})


class SettingsTest(unittest.TestCase):
    def setUp(self):
        self.s = editor()

    def test_settings_G1_a_setting_has_the_value_that_was_set_last(self):
        self.assertTrue(self.s.set("size", 14))
        self.assertTrue(self.s.set("size", 16))
        self.assertEqual((self.s.get("size"), self.s.get("font")), (16, "Mono"))

    def test_settings_G2_a_value_that_does_not_fit_is_refused(self):
        self.s.set("size", 14)
        for wrong in ("big", None, 0, 14.5, True):
            self.assertFalse(self.s.set("size", wrong))
        self.assertEqual(self.s.get("size"), 14)

    def test_settings_G3_a_name_nobody_defined_is_refused(self):
        self.assertFalse(self.s.set("colour", "red"))
        self.assertIsNone(self.s.get("colour"))
        self.assertEqual(self.s.save(), "{}")

    def test_settings_G4_a_setting_that_was_reset_has_its_default(self):
        self.s.set("size", 14)
        self.s.set("dark", False)
        self.s.reset("size")
        self.s.reset("colour")
        self.assertEqual((self.s.get("size"), self.s.get("dark")), (12, False))

    def test_settings_G5_what_was_saved_is_loaded(self):
        self.s.set("font", 'Sans "Ё"\n')
        self.s.set("size", 9)
        t = editor()
        t.set("dark", False)  # a file that does not name it brings the default back
        self.assertEqual(t.load(self.s.save()), [])
        self.assertEqual([t.get(name) for name in ("font", "size", "dark")], ['Sans "Ё"\n', 9, True])

    def test_settings_G5_only_what_differs_from_the_defaults_is_saved(self):
        self.s.set("size", 14)
        self.s.set("dark", False)
        self.s.set("dark", True)
        self.assertEqual(json.loads(self.s.save()), {"size": 14})

    def test_settings_G6_a_file_with_a_wrong_entry_brings_the_others_and_says_so(self):
        self.assertEqual(self.s.load('{"dark": false, "size": "big", "colour": "red", "font": "Sans"}'),
                         ["size has a value that does not fit", "colour is no setting"])
        self.assertEqual([self.s.get(name) for name in ("font", "size", "dark")], ["Sans", 12, False])

    def test_settings_G6_a_damaged_file_leaves_the_defaults_and_is_told(self):
        self.s.set("size", 14)
        for text in ('{"size": 9', "", "[1]", "7"):
            self.assertEqual(len(self.s.load(text)), 1)
            self.assertEqual(self.s.get("size"), 12)


if __name__ == "__main__":
    unittest.main()
