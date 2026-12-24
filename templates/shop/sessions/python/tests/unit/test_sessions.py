import pathlib
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2]))
from sessions import Sessions  # noqa: E402


class SessionsTest(unittest.TestCase):
    def setUp(self):
        self.now = 0
        self.all = Sessions(10, 100, lambda: self.now)

    def test_sessions_G1_an_open_session_is_found_by_its_token(self):
        ann = self.all.open("ann")
        bob = self.all.open("bob")
        self.assertEqual((self.all.find(ann), self.all.find(bob)), ("ann", "bob"))
        self.assertIsNone(self.all.find("ann"))
        self.assertIsNone(self.all.find(""))
        self.assertIsNone(self.all.find(None))

    def test_sessions_G1_a_session_that_is_used_goes_on(self):
        token = self.all.open("ann")
        for self.now in range(9, 50, 9):
            self.assertEqual(self.all.find(token), "ann")

    def test_sessions_G2_a_session_nobody_used_ends(self):
        token = self.all.open("ann")
        self.now = 9.9
        self.assertEqual(self.all.find(token), "ann")
        self.now = 19.9
        self.assertIsNone(self.all.find(token))
        self.now = 0
        self.assertIsNone(self.all.find(token))  # it does not come back

    def test_sessions_G2_a_session_ends_after_its_longest_time_though_it_is_used(self):
        token = self.all.open("ann")
        for self.now in range(9, 100, 9):
            self.assertEqual(self.all.find(token), "ann")
        self.now = 100
        self.assertIsNone(self.all.find(token))

    def test_sessions_G2_sessions_that_ended_do_not_stay_in_memory(self):
        for _ in range(5):
            self.all.open("ann")
        self.assertEqual(self.all.size(), 5)
        self.now = 10
        self.all.open("bob")
        self.assertEqual(self.all.size(), 1)

    def test_sessions_G3_a_token_is_long_and_random(self):
        token = self.all.open("ann")
        self.assertRegex(token, r"\A[0-9a-f]{64}\Z")  # 32 bytes
        self.assertNotEqual(token, self.all.open("ann"))

    def test_sessions_G3_a_token_that_is_taken_is_drawn_again(self):
        drawn = ["c", "a", "a"]
        all = Sessions(10, 100, lambda: 0, drawn.pop)
        self.assertEqual(all.open("ann"), "a")
        self.assertEqual(all.open("bob"), "c")
        self.assertEqual(all.find("a"), "ann")

    def test_sessions_G4_a_closed_session_is_gone(self):
        token = self.all.open("ann")
        other = self.all.open("ann")
        self.assertTrue(self.all.close(token))
        self.assertFalse(self.all.close(token))
        self.assertIsNone(self.all.find(token))
        self.assertEqual(self.all.find(other), "ann")

    def test_sessions_G4_every_session_of_a_user_is_closed_at_once(self):
        phone = self.all.open("ann")
        desk = self.all.open("ann")
        bob = self.all.open("bob")
        self.assertEqual(self.all.close_all("ann"), 2)
        self.assertEqual([self.all.find(t) for t in (phone, desk, bob)], [None, None, "bob"])


if __name__ == "__main__":
    unittest.main()
