import pathlib
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2]))
from scheduler import Scheduler  # noqa: E402


class SchedulerTest(unittest.TestCase):
    def setUp(self):
        self.now = 0
        self.calls = []
        self.s = Scheduler(lambda: self.now)

    def say(self, name):
        return lambda: self.calls.append(name)

    def run_at(self, time):
        self.now = time
        return self.s.run()

    def test_scheduler_G1_what_is_due_is_called_and_the_earliest_first(self):
        self.s.at(5, self.say("five"))
        self.s.at(2, self.say("two"))
        self.s.at(9, self.say("nine"))
        self.run_at(1.9)
        self.assertEqual(self.calls, [])
        self.run_at(5)
        self.run_at(6)
        self.assertEqual(self.calls, ["two", "five"])

    def test_scheduler_G1_a_repeated_call_comes_at_every_period(self):
        self.now = 1
        self.s.every(1, self.say("tick"))
        for time in (1.9, 2, 2.9, 3, 4):
            self.run_at(time)
            self.calls.append("|")
        self.assertEqual(self.calls, ["|", "tick", "|", "|", "tick", "|", "tick", "|"])

    def test_scheduler_G1_a_call_that_is_added_by_a_call_waits_for_the_next_look(self):
        self.s.at(1, lambda: self.s.at(0, self.say("added")))
        self.assertEqual(self.run_at(1), 0)
        self.assertEqual(self.calls, [])
        self.assertIsNone(self.run_at(1))
        self.assertEqual(self.calls, ["added"])

    def test_scheduler_G1_a_call_that_fails_loses_none_of_the_others(self):
        def broken():
            raise OSError("broken")

        self.s.at(1, broken)
        self.s.at(2, self.say("behind"))
        with self.assertRaises(OSError):
            self.run_at(3)
        self.run_at(3)
        self.assertEqual(self.calls, ["behind"])

    def test_scheduler_G2_after_a_long_sleep_a_repeated_call_happens_once_and_keeps_its_beat(self):
        self.now = 3
        self.s.every(10, self.say("tick"))
        self.assertEqual(self.run_at(47), 6)
        self.assertEqual(self.calls, ["tick"])
        self.assertEqual(self.run_at(53), 10)
        self.assertEqual(self.calls, ["tick", "tick"])

    def test_scheduler_G3_what_was_cancelled_is_not_called(self):
        once = self.s.at(1, self.say("once"))
        often = self.s.every(1, self.say("often"))
        self.assertNotEqual(once, often)
        self.s.at(3, self.say("stays"))
        self.assertTrue(self.s.cancel(once))
        self.assertTrue(self.s.cancel(often))
        self.assertFalse(self.s.cancel(often))
        self.run_at(3)
        self.assertEqual(self.calls, ["stays"])

    def test_scheduler_G3_a_call_cancels_another_one_that_is_due_as_well(self):
        def first():
            self.calls.append("first")
            self.s.cancel(own)
            self.s.cancel(later)

        own = self.s.every(1, first)
        later = self.s.at(2, self.say("later"))
        self.run_at(2)
        self.run_at(9)
        self.assertEqual(self.calls, ["first"])

    def test_scheduler_G4_the_wait_until_the_next_call(self):
        self.assertIsNone(self.run_at(0))
        self.s.at(8, self.say("a"))
        self.s.at(5, self.say("b"))
        self.assertEqual(self.run_at(1), 4)
        self.assertEqual(self.run_at(6), 2)
        self.assertIsNone(self.run_at(8))


if __name__ == "__main__":
    unittest.main()
