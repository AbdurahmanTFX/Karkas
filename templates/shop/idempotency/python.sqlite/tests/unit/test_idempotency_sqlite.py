import pathlib
import sys
import tempfile
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2]))
from idempotency import Conflict, Idempotency, Running  # noqa: E402


class IdempotencyOnSqliteTest(unittest.TestCase):
    def setUp(self):
        self.now = 1000
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.path = str(pathlib.Path(folder.name) / "answers.db")

    def opened(self):
        once = Idempotency(10, lambda: self.now, self.path)
        self.addCleanup(once.close)
        return once

    def test_idempotency_sqlite_the_first_answer_comes_after_a_restart_too(self):
        first = self.opened()
        self.assertEqual(first.run("k1", "pay 5", lambda: {"receipt": 1}), {"receipt": 1})
        first.close()
        second = self.opened()
        self.assertEqual(second.run("k1", "pay 5", self.fail), {"receipt": 1})
        with self.assertRaises(Conflict):
            second.run("k1", "pay 500", self.fail)
        self.now = 1010
        self.assertEqual(second.run("k1", "pay 5", lambda: "again"), "again")

    def test_idempotency_sqlite_a_request_that_still_runs_in_another_process_is_not_run_twice(self):
        one, other = self.opened(), self.opened()

        def slow():
            with self.assertRaises(Running):
                other.run("k1", "pay 5", self.fail)
            return "receipt"

        self.assertEqual(one.run("k1", "pay 5", slow), "receipt")
        self.assertEqual(other.run("k1", "pay 5", self.fail), "receipt")

    def test_idempotency_sqlite_an_answer_that_cannot_be_written_is_a_failure(self):
        once = self.opened()
        with self.assertRaises(TypeError):
            once.run("k1", "pay 5", object)
        self.assertEqual(once.run("k1", "pay 5", lambda: "receipt"), "receipt")


if __name__ == "__main__":
    unittest.main()
