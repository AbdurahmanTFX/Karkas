import pathlib
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2]))
from job_queue import JobQueue  # noqa: E402


class JobQueueTest(unittest.TestCase):
    def setUp(self):
        self.now = 0
        self.queue = JobQueue(2, 10, lambda: self.now)

    def next(self, count=1):
        taken = [self.queue.take() for _ in range(count)]
        return [t and t.job for t in taken]

    def test_job_queue_G1_the_urgent_first_among_equals_the_older_one(self):
        self.queue.add("a")
        self.queue.add("b")
        self.queue.add("fire", 5)
        self.queue.add("some day", -1)
        self.assertEqual(self.next(5), ["fire", "a", "b", "some day", None])

    def test_job_queue_G2_a_taken_job_is_given_to_nobody_else(self):
        id = self.queue.add("a")
        self.assertEqual(self.queue.take(), (id, 1, "a"))
        self.now = 9.9
        self.assertIsNone(self.queue.take())
        self.assertEqual(self.queue.size(), 1)

    def test_job_queue_G2_a_job_that_is_done_is_gone(self):
        self.queue.add("a")
        self.queue.add("b")
        t, other = self.queue.take(), self.queue.take()
        self.assertTrue(self.queue.done(t))
        self.assertFalse(self.queue.done(t))
        self.assertFalse(self.queue.failed(t))
        self.assertEqual(self.queue.size(), 1)
        self.assertTrue(self.queue.done(other))  # another job, not touched by that
        self.now = 100
        self.assertIsNone(self.queue.take())
        self.assertEqual((self.queue.size(), self.queue.dead()), (0, []))

    def test_job_queue_G3_a_job_whose_worker_is_silent_is_given_again(self):
        self.queue.add("a")
        self.queue.take()
        self.now = 10
        self.assertEqual(self.queue.take()[1:], (2, "a"))

    def test_job_queue_G3_the_answer_of_a_worker_that_came_too_late_counts_for_nothing(self):
        self.queue.add("a")
        slow = self.queue.take()
        self.now = 10
        quick = self.queue.take()
        self.assertFalse(self.queue.done(slow))
        self.assertFalse(self.queue.failed(slow))
        self.assertEqual(self.queue.size(), 1)
        self.assertTrue(self.queue.done(quick))

    def test_job_queue_G4_a_failed_job_comes_again_behind_its_equals(self):
        self.queue.add("a")
        self.queue.add("b")
        self.queue.add("later", -1)
        t = self.queue.take()
        self.assertTrue(self.queue.failed(t))
        self.assertFalse(self.queue.done(t))  # it waits again, nobody has it
        self.assertEqual(self.next(3), ["b", "a", "later"])

    def test_job_queue_G5_a_job_that_always_fails_is_kept_aside(self):
        self.queue.add("bad")
        for _ in range(2):
            self.assertEqual(self.queue.dead(), [])
            self.queue.failed(self.queue.take())
        self.assertIsNone(self.queue.take())
        self.assertEqual((self.queue.dead(), self.queue.size()), (["bad"], 0))

    def test_job_queue_G5_a_job_whose_workers_always_vanish_is_kept_aside_too(self):
        self.queue.add("crashes the worker")
        self.queue.take()
        self.now = 10
        self.queue.take()
        self.now = 20
        self.assertIsNone(self.queue.take())
        self.assertEqual(self.queue.dead(), ["crashes the worker"])


if __name__ == "__main__":
    unittest.main()
