import pathlib
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2]))
from retry import retry  # noqa: E402


class RetryTest(unittest.TestCase):
    def setUp(self):
        self.calls = 0
        self.waits = []

    def run_it(self, failures, error=OSError, chance=1.0, **options):
        def call():
            self.calls += 1
            if self.calls <= failures:
                raise error(f"error {self.calls}")
            return "answer"

        return retry(call, sleep=self.waits.append, chance=lambda: chance, **options)

    def test_retry_G1_a_call_that_fails_is_made_again_until_it_works(self):
        self.assertEqual(self.run_it(2), "answer")
        self.assertEqual(self.calls, 3)
        self.assertEqual(len(self.waits), 2)

    def test_retry_G1_never_more_often_than_the_attempts_allow(self):
        for attempts in (0, 1, 4):
            self.setUp()
            with self.assertRaises(OSError):
                self.run_it(100, attempts=attempts)
            self.assertEqual(self.calls, max(attempts, 1))  # it is made once in any case
            self.assertEqual(len(self.waits), self.calls - 1)
        self.setUp()
        with self.assertRaises(OSError):
            self.run_it(100)
        self.assertEqual(self.calls, 5)  # when nobody says how often

    def test_retry_G2_the_waits_double_up_to_the_longest_one(self):
        with self.assertRaises(OSError):
            self.run_it(100, attempts=6, first=1, longest=5)
        self.assertEqual(self.waits, [1, 2, 4, 5, 5])
        self.setUp()
        with self.assertRaises(OSError):
            self.run_it(100, attempts=9)
        self.assertEqual((self.waits[0], self.waits[-1]), (0.1, 10))  # when nobody says how long

    def test_retry_G2_a_random_part_keeps_callers_apart(self):
        with self.assertRaises(OSError):
            self.run_it(100, chance=0.0, attempts=3, first=1)
        self.assertEqual(self.waits, [0.5, 1])  # half of the wait at least

    def test_retry_G3_the_last_error_comes_back_when_every_attempt_failed(self):
        with self.assertRaisesRegex(OSError, "error 3"):
            self.run_it(100, attempts=3)

    def test_retry_G4_a_final_error_is_not_tried_again(self):
        with self.assertRaisesRegex(ValueError, "error 1"):
            self.run_it(100, error=ValueError, final=[ValueError])
        self.assertEqual((self.calls, self.waits), (1, []))


if __name__ == "__main__":
    unittest.main()
