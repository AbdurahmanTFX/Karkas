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
        self.assertRegex(make("beef", QUICK), r"\A\$argon2id\$v=19\$m=16,t=3,p=1\$[A-Za-z0-9+/]{22}\$[A-Za-z0-9+/]{43}\Z")
        self.assertRegex(make("beef"), r"\A\$argon2id\$v=19\$m=65536,t=3,p=1\$")
        self.assertNotIn("secret", make("secret", QUICK))

    def test_passwords_G3_a_damaged_text_lets_nobody_in(self):
        good = make("secret", QUICK)
        _, scheme, version, cost, salt, hash = good.split("$")
        for bad in ("", None, "secret", good[:-1], good + "0", good.replace(cost, "m=16,t=3"), good.replace(cost, "m=4194304,t=3,p=1"),
                    good.replace(cost, "m=16,t=900,p=1"), good.replace(cost, "m=512,t=3,p=60"), good.replace(scheme, "argon2i"),
                    good.replace(scheme, "md5"), good.replace(hash, ""), good.replace(salt, hash[:22])):
            self.assertFalse(check("secret", bad), bad)

    def test_passwords_G4_a_text_made_with_less_work_is_told(self):
        stored = make("secret", QUICK)
        self.assertTrue(outdated(stored))
        self.assertTrue(outdated(stored, QUICK + 1))
        self.assertFalse(outdated(stored, QUICK))
        self.assertTrue(outdated(stored.replace("t=3", "t=2"), QUICK))
        self.assertTrue(outdated("plain text"))


if __name__ == "__main__":
    unittest.main()
