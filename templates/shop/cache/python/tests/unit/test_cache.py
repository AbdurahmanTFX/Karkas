import pathlib
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2]))
from cache import Cache  # noqa: E402


class CacheTest(unittest.TestCase):
    def setUp(self):
        self.now = 0

    def clock(self):
        return self.now

    def test_cache_G1_a_value_that_was_put_comes_back(self):
        c = Cache(2)
        c.put("a", 1)
        self.assertEqual(c.get("a"), 1)
        self.assertIsNone(c.get("b"))

    def test_cache_G1_a_second_put_replaces_the_first(self):
        c = Cache(2)
        c.put("b", 3)
        c.put("a", 1)
        c.put("a", 2)
        self.assertEqual(c.get("a"), 2)
        self.assertEqual(c.size(), 2)
        self.assertEqual(c.get("b"), 3)  # nobody had to go for it

    def test_cache_G1_what_was_removed_is_gone(self):
        c = Cache(2)
        c.put("a", 1)
        self.assertTrue(c.remove("a"))
        self.assertFalse(c.remove("a"))
        self.assertIsNone(c.get("a"))

    def test_cache_G2_the_entry_nobody_asked_for_the_longest_goes(self):
        c = Cache(2)
        c.put("a", 1)
        c.put("b", 2)
        self.assertEqual(c.get("a"), 1)
        c.put("c", 3)
        self.assertIsNone(c.get("b"))
        self.assertEqual((c.get("a"), c.get("c")), (1, 3))

    def test_cache_G2_one_whose_time_is_over_goes_before_one_that_lives(self):
        c = Cache(2, 10, self.clock)
        c.put("old", 1)
        self.now = 5
        c.put("young", 2)
        self.assertEqual(c.get("old"), 1)  # used last, but over sooner
        self.now = 11
        c.put("new", 3)
        self.assertEqual((c.get("young"), c.get("new")), (2, 3))

    def test_cache_G3_it_is_gone_when_its_time_is_over(self):
        self.now = 100
        c = Cache(2, 10, self.clock)
        c.put("a", 1)
        self.now = 109.9
        self.assertEqual(c.get("a"), 1)
        self.now = 110
        self.assertIsNone(c.get("a"))
        self.assertFalse(c.remove("a"))  # it takes no room either

    def test_cache_G3_a_put_begins_the_time_anew(self):
        c = Cache(2, 10, self.clock)
        c.put("a", 1)
        self.now = 6
        c.put("a", 2)
        self.now = 12
        self.assertEqual(c.get("a"), 2)

    def test_cache_G3_without_a_time_it_stays(self):
        c = Cache(2, clock=self.clock)
        c.put("a", 1)
        self.now = 1e9
        self.assertEqual(c.get("a"), 1)

    def test_cache_G4_never_more_than_the_limit(self):
        c = Cache(3, 10, self.clock)
        for i in range(10):
            c.put(i, "x")
            self.assertEqual(c.size(), min(i + 1, 3))
        self.now = 10
        self.assertEqual(c.size(), 0)  # those that are over do not count
        one = Cache(1)
        one.put("a", 1)
        one.put("b", 2)
        self.assertEqual((one.get("a"), one.get("b")), (None, 2))

    def test_cache_G4_a_limit_of_nothing_keeps_nothing(self):
        c = Cache(0)
        c.put("a", 1)
        self.assertIsNone(c.get("a"))
        self.assertEqual(c.size(), 0)


if __name__ == "__main__":
    unittest.main()
