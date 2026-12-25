import pathlib
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2]))
from messages import Messages  # noqa: E402

TEXTS = {
    "en": {"saved": "Saved {name} in {folder}", "bye": "Goodbye", "files": {"one": "{count} file", "other": "{count} files"}},
    "ru": {"saved": "{name} сохранён в {folder}",
           "files": {"one": "{count} файл", "few": "{count} файла", "many": "{count} файлов", "other": "{count} файла"}},
}


class MessagesTest(unittest.TestCase):
    def files(self, language, counts, word):
        for n in counts:
            self.assertEqual(Messages(language, TEXTS).say("files", count=n), f"{n} {word}")

    def test_messages_G1_a_text_comes_with_its_values(self):
        self.assertEqual(Messages("en", TEXTS).say("saved", name="a.txt", folder="docs"), "Saved a.txt in docs")
        self.assertEqual(Messages("ru", TEXTS).say("saved", name="a.txt", folder="docs"), "a.txt сохранён в docs")

    def test_messages_G1_a_value_is_not_read_as_a_text(self):
        self.assertEqual(Messages("en", TEXTS).say("saved", name="{folder}", folder="{name}"), "Saved {folder} in {name}")

    def test_messages_G1_a_place_without_a_value_stays(self):
        self.assertEqual(Messages("en", TEXTS).say("saved", name="a"), "Saved a in {folder}")
        self.assertEqual(Messages("en", {"en": {"open": "a { b"}}).say("open", b="c"), "a { b")

    def test_messages_G2_a_text_the_language_lacks_comes_in_the_fallback_one(self):
        self.assertEqual(Messages("ru", TEXTS).say("bye"), "Goodbye")
        self.assertEqual(Messages("de", TEXTS).say("bye"), "Goodbye")
        self.assertEqual(Messages("de", TEXTS, "ru").say("saved"), "{name} сохранён в {folder}")

    def test_messages_G2_a_text_nobody_has_comes_as_its_key(self):
        self.assertEqual(Messages("ru", TEXTS).say("missing"), "missing")
        self.assertEqual(Messages("ru", TEXTS).say("files"), "files")  # which form is meant?

    def test_messages_G3_the_plural_forms_of_english(self):
        self.files("en", [1], "file")
        self.files("en", [0, 2, 11, 21, 101, 1.5], "files")

    def test_messages_G3_the_plural_forms_of_russian(self):
        self.files("ru", [1, 21, 101], "файл")
        self.files("ru", [2, 4, 22, 104, -3, 1.5], "файла")
        self.files("ru", [0, 5, 11, 12, 14, 20, 111, 112, 114], "файлов")


if __name__ == "__main__":
    unittest.main()
