import pathlib
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2]))
from rate_limiter import RateLimiter  # noqa: E402


class RateLimiterTest(unittest.TestCase):
    def limiter(self, rate, burst):
        self.now = 50
        return RateLimiter(rate, burst, lambda: self.now)

    @staticmethod
    def passed(limiter, requests, key="a"):
        return sum(limiter.take(key) == 0 for _ in range(requests))

    def test_rate_limiter_G1_a_burst_passes_and_the_next_one_is_refused(self):
        limiter = self.limiter(2, 3)
        self.assertEqual(self.passed(limiter, 3), 3)
        self.assertGreater(limiter.take("a"), 0)

    def test_rate_limiter_G1_over_a_long_time_no_more_than_the_rate(self):
        limiter = self.limiter(2, 3)
        passed = 0
        for _ in range(1000):  # ten a second for 100 seconds
            passed += self.passed(limiter, 1)
            self.now += 0.1
        self.assertIn(passed, range(200, 204))

    def test_rate_limiter_G1_each_key_has_its_own_share(self):
        limiter = self.limiter(1, 2)
        self.assertEqual(self.passed(limiter, 5, "a"), 2)
        self.assertEqual(self.passed(limiter, 5, "b"), 2)

    def test_rate_limiter_G1_a_rest_gives_back_no_more_than_the_burst(self):
        limiter = self.limiter(1, 2)
        self.assertEqual(self.passed(limiter, 5), 2)
        self.now += 1
        self.assertEqual(self.passed(limiter, 5), 1)
        self.now += 1000
        self.assertEqual(self.passed(limiter, 5), 2)

    def test_rate_limiter_G2_after_the_wait_the_next_one_passes(self):
        limiter = self.limiter(3, 1)
        self.assertEqual(self.passed(limiter, 1), 1)
        self.now += 0.1
        wait = limiter.take("a")
        self.assertAlmostEqual(wait, 1 / 3 - 0.1)
        self.now += wait * 0.9
        self.assertEqual(self.passed(limiter, 1), 0)
        self.now += wait * 0.1
        self.assertEqual(self.passed(limiter, 1), 1)

    def test_rate_limiter_G2_a_refused_request_costs_nothing(self):
        limiter = self.limiter(1, 1)
        self.assertEqual(self.passed(limiter, 1), 1)
        self.assertEqual(self.passed(limiter, 100), 0)
        self.assertAlmostEqual(limiter.take("a"), 1)
        self.now += 1
        self.assertEqual(self.passed(limiter, 1), 1)

    def test_rate_limiter_G2_settings_that_let_nobody_pass_are_refused(self):
        for rate, burst in ((0, 3), (-1, 3), (float("nan"), 3), (2, 0.5), (2, 0), (2, float("nan"))):
            with self.assertRaises(ValueError, msg=f"{rate}, {burst}"):
                self.limiter(rate, burst)
        self.assertEqual(self.passed(self.limiter(0.01, 1), 2), 1)
        self.assertEqual(self.passed(self.limiter(1 / 49, 1 / 49 * 49), 2), 1)  # a hair below 1 is 1

    def test_rate_limiter_G1_a_rate_without_an_end_lets_everybody_pass(self):
        self.assertEqual(self.passed(self.limiter(float("inf"), 5), 20), 20)

    def test_rate_limiter_G3_a_key_that_has_rested_is_forgotten(self):
        limiter = self.limiter(2, 4)
        for i in range(50):
            limiter.take(f"stranger {i}")
        self.now += 0.25
        self.passed(limiter, 4, "busy")
        self.assertEqual(limiter.size(), 51)
        self.now += 1.75  # the strangers have rested, the busy one has not
        limiter.take("a")
        self.assertEqual(limiter.size(), 2)
        self.assertEqual(self.passed(limiter, 5, "busy"), 3)
        self.now += 2  # both have
        limiter.take("b")
        self.assertEqual(limiter.size(), 1)


if __name__ == "__main__":
    unittest.main()
