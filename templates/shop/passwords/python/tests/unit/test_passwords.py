import pathlib
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2]))
from passwords import check, make, outdated  # noqa: E402

QUICK = 4  # little work, for tests only


class PasswordsTest(unittest.TestCase):
    def test_passwords_G1_the_right_password_passes_and_no_other_one(self):
        stored = make("correct horse")
        self.assertTrue(check("correct horse", stored))
        stored = make("correct horse", QUICK)
        self.assertTrue(check("correct horse", stored))
        for wrong in ("correct hors", "correct horse ", "Correct horse", ""):
            self.assertFalse(check(wrong, stored))

    def test_passwords_G1_the_same_letters_typed_in_another_way_pass(self):
        self.assertTrue(check("cafe\u0301 \u0438\u0306", make("caf\u00e9 \u0439", QUICK)))

    def test_passwords_G2_the_stored_text_is_never_the_same_twice(self):
        self.assertNotEqual(make("secret", QUICK), make("secret", QUICK))

    def test_passwords_G2_the_stored_text_does_not_show_the_password(self):
        stored = make("beef", QUICK)
        self.assertRegex(stored, r"\Ascrypt\$4\$[0-9a-f]{32}\$[0-9a-f]{64}\Z")
        self.assertNotIn("secret", make("secret", QUICK))

    def test_passwords_G3_a_damaged_text_lets_nobody_in(self):
        good = make("secret", QUICK)
        scheme, cost, salt, hash = good.split("$")
        for bad in ("", None, "secret", good[:-1], good + "0", f"{scheme}$0${salt}${hash}", f"{scheme}$60${salt}${hash}",
                    f"md5${cost}${salt}${hash}", f"{scheme}${cost}${salt}$", f"{scheme}${cost}${hash[:32]}${hash}"):
            self.assertFalse(check("secret", bad))

    def test_passwords_G4_a_text_made_with_less_work_is_told(self):
        stored = make("secret", QUICK)
        self.assertTrue(outdated(stored))
        self.assertTrue(outdated(stored, QUICK + 1))
        self.assertFalse(outdated(stored, QUICK))
        self.assertTrue(outdated("plain text"))


if __name__ == "__main__":
    unittest.main()
