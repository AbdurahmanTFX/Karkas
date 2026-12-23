import pathlib
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2]))
from circuit_breaker import CircuitBreaker  # noqa: E402


class CircuitBreakerTest(unittest.TestCase):
    def setUp(self):
        self.now = 100
        self.breaker = CircuitBreaker(3, 10, lambda: self.now)

    def fail_it(self, times):
        for _ in range(times):
            self.breaker.failure()

    def test_circuit_breaker_G1_after_enough_failures_in_a_row_calls_are_refused(self):
        self.fail_it(2)
        self.assertTrue(self.breaker.allow())
        self.fail_it(1)
        self.assertFalse(self.breaker.allow())
        self.now += 9.9
        self.assertFalse(self.breaker.allow())

    def test_circuit_breaker_G1_a_success_in_between_begins_the_count_anew(self):
        self.fail_it(2)
        self.breaker.success()
        self.fail_it(2)
        self.assertTrue(self.breaker.allow())
        self.fail_it(1)
        self.assertFalse(self.breaker.allow())

    def test_circuit_breaker_G2_after_the_pause_one_call_tries(self):
        self.fail_it(3)
        self.now += 10
        self.assertEqual([self.breaker.allow() for _ in range(3)], [True, False, False])

    def test_circuit_breaker_G2_a_trial_that_never_answered_is_followed_by_another_one(self):
        self.fail_it(3)
        self.now += 10
        self.assertTrue(self.breaker.allow())
        self.now += 9.9
        self.assertFalse(self.breaker.allow())
        self.now += 0.2
        self.assertTrue(self.breaker.allow())

    def test_circuit_breaker_G3_a_trial_that_works_lets_every_call_through(self):
        self.fail_it(3)
        self.now += 10
        self.assertTrue(self.breaker.allow())
        self.breaker.success()
        self.assertEqual([self.breaker.allow() for _ in range(2)], [True, True])
        self.fail_it(2)  # the count is new too
        self.assertTrue(self.breaker.allow())

    def test_circuit_breaker_G3_a_trial_that_fails_begins_the_pause_anew(self):
        self.fail_it(3)
        self.now += 10
        self.assertTrue(self.breaker.allow())
        self.now += 4
        self.breaker.failure()
        self.now += 9.9
        self.assertFalse(self.breaker.allow())
        self.now += 0.2
        self.assertTrue(self.breaker.allow())


if __name__ == "__main__":
    unittest.main()
