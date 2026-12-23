import pathlib
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2]))
from login import Login  # noqa: E402


class LoginTest(unittest.TestCase):
    def setUp(self):
        self.wait = 0
        self.checked = []
        self.opened = []

        def check(password, stored):
            self.checked.append(stored)
            return stored == f"stored:{password}"

        def open_session(user):
            self.opened.append(user)
            return f"token of {user}"

        self.door = Login({"ann": ("user 1", "stored:pw")}.get, check, open_session,
                          lambda name: self.wait if name == "ann" else 0, "stored:nobody")

    def test_login_G1_the_right_name_and_password_open_a_session(self):
        self.assertEqual(self.door.sign_in("ann", "pw"), ("token of user 1", 0))
        self.assertEqual(self.opened, ["user 1"])

    def test_login_G1_a_wrong_password_opens_none(self):
        self.assertEqual(self.door.sign_in("ann", "wrong"), (None, 0))
        self.assertIsNone(self.door.sign_in("ann", "").token)
        self.assertEqual(self.opened, [])

    def test_login_G1_a_name_is_taken_without_regard_to_case_and_spaces_around_it(self):
        self.assertIsNotNone(self.door.sign_in(" Ann\n", "pw").token)
        self.assertIsNotNone(self.door.sign_in("ANN", "pw").token)
        self.assertIsNone(self.door.sign_in("an n", "pw").token)
        self.assertIsNone(self.door.sign_in("  ", "pw").token)

    def test_login_G2_an_unknown_name_looks_like_a_wrong_password(self):
        self.assertEqual(self.door.sign_in("ann", "x"), self.door.sign_in("zoe", "x"))
        self.assertEqual(self.checked, ["stored:pw", "stored:nobody"])  # the same work
        self.assertIsNone(self.door.sign_in("zoe", "nobody").token)  # not even with the password of nobody
        self.assertEqual(self.opened, [])

    def test_login_G3_too_many_attempts_have_to_wait_the_right_password_too(self):
        self.wait = 7.5
        self.assertEqual(self.door.sign_in("Ann", "pw"), (None, 7.5))
        self.wait = 0
        self.assertIsNotNone(self.door.sign_in("ann", "pw").token)

    def test_login_G3_an_attempt_that_has_to_wait_does_no_work(self):
        self.wait = 0.5
        self.door.sign_in("ann", "pw")
        self.assertEqual((self.checked, self.opened), ([], []))


if __name__ == "__main__":
    unittest.main()
