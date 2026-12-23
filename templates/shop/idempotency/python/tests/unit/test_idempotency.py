import pathlib
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2]))
from idempotency import Conflict, Idempotency  # noqa: E402


class IdempotencyTest(unittest.TestCase):
    def setUp(self):
        self.now = 0
        self.runs = 0
        self.works = True
        self.once = Idempotency(10, lambda: self.now)

    def pay(self, key, request="pay 5"):
        def call():
            self.runs += 1
            if not self.works:
                raise OSError("no connection")
            return f"receipt {self.runs}"

        return self.once.run(key, request, call)

    def test_idempotency_G1_a_request_that_comes_again_gets_the_first_answer(self):
        self.assertEqual(self.pay("k1"), "receipt 1")
        self.assertEqual(self.pay("k1"), "receipt 1")
        self.assertEqual(self.runs, 1)

    def test_idempotency_G1_each_key_has_an_answer_of_its_own(self):
        self.assertEqual([self.pay(k) for k in ("k1", "k2", "k1")], ["receipt 1", "receipt 2", "receipt 1"])
        self.assertEqual(self.once.size(), 2)

    def test_idempotency_G2_a_request_that_failed_may_come_again(self):
        self.works = False
        with self.assertRaises(OSError):
            self.pay("k1")
        self.works = True
        self.assertEqual(self.pay("k1"), "receipt 2")

    def test_idempotency_G3_the_same_key_with_another_request_is_refused(self):
        self.pay("k1")
        with self.assertRaises(Conflict):
            self.pay("k1", "pay 500")
        self.assertEqual(self.runs, 1)
        self.assertEqual(self.pay("k1"), "receipt 1")

    def test_idempotency_G4_an_answer_is_forgotten_when_its_time_is_over(self):
        self.now = 5
        self.pay("k1")
        self.now = 14.9
        self.assertEqual(self.pay("k1"), "receipt 1")
        self.now = 15
        self.assertEqual(self.pay("k1"), "receipt 2")

    def test_idempotency_G4_what_nobody_asks_for_again_does_not_stay(self):
        for i in range(20):
            self.pay(f"k{i}")
        self.assertEqual(self.once.size(), 20)
        self.now = 10
        self.assertEqual(self.once.size(), 0)


if __name__ == "__main__":
    unittest.main()
