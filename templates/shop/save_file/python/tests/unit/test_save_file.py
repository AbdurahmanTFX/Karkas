import json
import pathlib
import sys
import tempfile
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2]))
from save_file import load, save  # noqa: E402


def whole(text):
    return text.endswith(".")


class SaveFileTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.dir = pathlib.Path(folder.name)
        self.path = self.dir / "notes.txt"

    def files(self):
        return sorted(f.name for f in self.dir.iterdir())

    def test_save_file_G1_what_was_saved_is_read_again(self):
        for text in ("a\r\n\0Я\x1a b\n", ""):
            save(self.path, text)
            self.assertEqual(load(self.path), text)
            self.assertEqual(self.path.read_bytes(), text.encode())

    def test_save_file_G2_a_save_that_fails_leaves_the_file_as_it_was(self):
        save(self.path, "old")
        with self.assertRaises(UnicodeEncodeError):
            save(self.path, "new \ud800")
        self.assertEqual(load(self.path), "old")
        with self.assertRaises(OSError):
            save(self.dir / "no folder" / "x", "new")

    def test_save_file_G2_nothing_is_left_beside_the_file(self):
        save(self.path, "one")
        self.assertEqual(self.files(), ["notes.txt"])
        save(self.path, "two")
        with self.assertRaises(UnicodeEncodeError):
            save(self.path, "\ud800")
        self.assertEqual(self.files(), ["notes.txt", "notes.txt.bak"])

    def test_save_file_G3_a_damaged_file_is_read_from_its_copy(self):
        save(self.path, "One.")
        save(self.path, "Two.")
        self.assertEqual(load(self.path, whole), "Two.")
        self.path.write_text("Tw")
        self.assertEqual((load(self.path, whole), load(self.path)), ("One.", "Tw"))
        self.path.write_bytes(b"\xff\xfe")
        self.assertEqual(load(self.path), "One.")
        self.path.unlink()
        self.assertEqual(load(self.path), "One.")

    def test_save_file_G3_an_error_of_good_is_a_no(self):
        save(self.path, '{"level": 1}')
        save(self.path, "{}")
        self.assertEqual(load(self.path, lambda text: json.loads(text)["level"] == 1), '{"level": 1}')

    def test_save_file_G3_a_file_nobody_saved_is_no_text(self):
        self.assertIsNone(load(self.path))
        save(self.path, "bad")
        self.assertIsNone(load(self.path, whole))


if __name__ == "__main__":
    unittest.main()
