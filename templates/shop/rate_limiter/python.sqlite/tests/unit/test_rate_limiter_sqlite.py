import pathlib
import sys
import tempfile
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2]))
from rate_limiter import RateLimiter  # noqa: E402


class RateLimiterOnSqliteTest(unittest.TestCase):
    def setUp(self):
        self.now = 1000
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.path = str(pathlib.Path(folder.name) / "limits.db")

    def opened(self):
        limiter = RateLimiter(1, 3, lambda: self.now, self.path)
        self.addCleanup(limiter.close)
        return limiter

    def test_rate_limiter_sqlite_two_that_have_the_file_open_keep_to_one_rate(self):
        one, other = self.opened(), self.opened()
        self.assertEqual([one.take("a"), other.take("a"), one.take("a"), other.take("a")], [0, 0, 0, 1])
        self.assertEqual(other.take("b"), 0)
        self.assertEqual((one.size(), other.size()), (2, 2))

    def test_rate_limiter_sqlite_a_restart_gives_no_new_share(self):
        first = self.opened()
        self.assertEqual([first.take("a") for _ in range(4)], [0, 0, 0, 1])
        first.close()
        second = self.opened()
        self.assertEqual(second.take("a"), 1)
        self.now = 1001
        self.assertEqual([second.take("a"), second.take("a")], [0, 1])

    def test_rate_limiter_sqlite_a_clock_that_was_set_back_takes_nothing_away(self):
        limiter = self.opened()
        limiter.take("a")
        self.now = 500  # the clock of the computer may be set; the wait does not grow by that
        self.assertEqual([limiter.take("a") for _ in range(3)], [0, 0, 1])

    def test_rate_limiter_sqlite_a_burst_without_an_end_cannot_be_written_down(self):
        with self.assertRaises(ValueError):
            RateLimiter(1, float("inf"), lambda: self.now, self.path)


if __name__ == "__main__":
    unittest.main()
