import pathlib
import sys
import tempfile
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2]))
from job_queue import JobQueue  # noqa: E402


class JobQueueOnSqliteTest(unittest.TestCase):
    def setUp(self):
        self.now = 1000
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.path = str(pathlib.Path(folder.name) / "jobs.db")

    def opened(self):
        queue = JobQueue(2, 10, lambda: self.now, self.path)
        self.addCleanup(queue.close)
        return queue

    def test_job_queue_sqlite_a_restart_loses_no_job(self):
        first = self.opened()
        first.add({"mail": "ann"})
        first.add("urgent", 5)
        first.add("bad", 9)
        for _ in range(2):
            first.failed(first.take())
        self.assertEqual(first.take().job, "urgent")  # its worker ends with the program
        first.close()
        second = self.opened()
        self.assertEqual((second.size(), second.dead()), (2, ["bad"]))
        self.assertEqual(second.take()[1:], (1, {"mail": "ann"}))
        self.assertIsNone(second.take())  # nobody else gets "urgent" before its time is over
        self.now = 1010
        self.assertEqual(second.take()[1:], (2, "urgent"))

    def test_job_queue_sqlite_two_that_have_the_file_open_share_the_work(self):
        one, other = self.opened(), self.opened()
        one.add("a")
        one.add("b")
        a, b = one.take(), other.take()
        self.assertEqual((a.job, b.job), ("a", "b"))
        self.assertTrue(other.done(a))
        self.assertFalse(one.done(a))
        self.assertEqual((one.size(), other.size()), (1, 1))


if __name__ == "__main__":
    unittest.main()
