import pathlib
import sys
import tempfile
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2]))
from cache import Cache  # noqa: E402


class CacheOnSqliteTest(unittest.TestCase):
    def setUp(self):
        self.now = 1000
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.path = str(pathlib.Path(folder.name) / "cache.db")

    def opened(self, limit=2, ttl=10):
        cache = Cache(limit, ttl, lambda: self.now, self.path)
        self.addCleanup(cache.close)
        return cache

    def test_cache_sqlite_the_entries_are_there_after_a_restart(self):
        first = self.opened()
        first.put("a", {"rows": [1, 2]})
        first.put("b", 2)
        self.assertEqual(first.get("a"), {"rows": [1, 2]})
        first.close()
        self.now = 1009
        second = self.opened()
        second.put("c", 3)  # "b" was not asked for the longest, before the restart too
        self.assertEqual((second.get("a"), second.get("b"), second.get("c")), ({"rows": [1, 2]}, None, 3))
        self.now = 1010
        self.assertEqual((second.get("a"), second.size()), (None, 1))

    def test_cache_sqlite_two_that_have_the_file_open_share_it(self):
        one, other = self.opened(), self.opened()
        one.put("a", 1)
        self.assertEqual(other.get("a"), 1)
        self.assertTrue(other.remove("a"))
        self.assertIsNone(one.get("a"))

    def test_cache_sqlite_a_lower_limit_holds_from_the_next_entry_on(self):
        many = self.opened(limit=5)
        for i in range(5):
            many.put(i, i)
        few = self.opened(limit=2)
        few.put("new", 1)
        self.assertEqual((few.size(), few.get(4), few.get(3)), (2, 4, None))


if __name__ == "__main__":
    unittest.main()
