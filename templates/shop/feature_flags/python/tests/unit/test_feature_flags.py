import pathlib
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2]))
from feature_flags import FeatureFlags  # noqa: E402

USERS = [f"user{i}" for i in range(2000)]


class FeatureFlagsTest(unittest.TestCase):
    def setUp(self):
        self.flags = FeatureFlags()

    def count(self, flag):
        return sum(self.flags.enabled(flag, user) for user in USERS)

    def test_feature_flags_G1_nothing_at_0_and_all_at_1(self):
        self.flags.set("a", 0)
        self.assertEqual(self.count("a"), 0)
        self.flags.set("a", 1)
        self.assertEqual(self.count("a"), 2000)
        self.assertTrue(self.flags.enabled("a"))

    def test_feature_flags_G1_a_share_of_the_users_is_about_that_share(self):
        for share in (0.1, 0.5, 0.9):
            self.flags.set("a", share)
            self.assertAlmostEqual(self.count("a"), 2000 * share, delta=80)

    def test_feature_flags_G1_two_flags_choose_different_users(self):
        self.flags.set("a", 0.5)
        self.flags.set("b", 0.5)
        both = sum(self.flags.enabled("a", user) and self.flags.enabled("b", user) for user in USERS)
        self.assertAlmostEqual(both, 500, delta=100)

    def test_feature_flags_G2_a_user_gets_the_same_answer_in_every_process(self):
        self.flags.set("new_editor", 0.3)
        users = ("ann", "bob", "cyd", "dan", "eve", "Анна")
        self.assertEqual("".join("x" if self.flags.enabled("new_editor", user) else "-" for user in users), "x--x--")
        place = 0x1125ED6F / 2**32  # of ann: a share that ends there leaves them out
        self.flags.set("new_editor", place)
        self.assertFalse(self.flags.enabled("new_editor", "ann"))
        self.flags.set("new_editor", place + 1 / 2**32)
        self.assertTrue(self.flags.enabled("new_editor", "ann"))

    def test_feature_flags_G2_who_is_in_stays_in_when_the_share_grows(self):
        before = set()
        for share in (0.1, 0.2, 0.6, 0.95):
            self.flags.set("a", share)
            now = {user for user in USERS if self.flags.enabled("a", user)}
            self.assertLess(before, now)
            before = now

    def test_feature_flags_G3_a_flag_nobody_set_is_off(self):
        self.assertEqual(self.count("a"), 0)
        self.flags.set("ab", 1)
        self.assertEqual(self.count("a"), 0)
        self.flags.set("a", 1)
        self.assertEqual(self.count("a"), 2000)


if __name__ == "__main__":
    unittest.main()
