import pathlib
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2]))
from outbox import Outbox  # noqa: E402


class OutboxTest(unittest.TestCase):
    def setUp(self):
        self.disk = []
        self.full = False
        self.got = []

    def open(self):
        def store(messages):
            if self.full:
                raise OSError("disk full")
            self.disk = list(messages)

        return Outbox(store, self.disk)

    def take(self, id, message):
        self.got.append(message)
        return True

    def test_outbox_G1_messages_arrive_in_the_order_they_were_added(self):
        box = self.open()
        self.assertEqual([box.add(text) for text in "abc"], [1, 2, 3])
        self.assertEqual(box.waiting(), 3)
        self.assertEqual(box.send(self.take), 3)
        self.assertEqual(self.got, ["a", "b", "c"])

    def test_outbox_G1_a_message_that_was_taken_is_not_sent_again(self):
        box = self.open()
        box.add("a")
        box.send(self.take)
        self.assertEqual(box.waiting(), 0)
        self.assertEqual(box.send(self.take), 0)
        self.assertEqual((self.disk, self.got), ([], ["a"]))

    def test_outbox_G2_a_message_that_is_not_taken_stays_first_and_is_tried_again(self):
        box = self.open()
        box.add("a")
        box.add("b")
        self.assertEqual(box.send(lambda id, message: False), 0)
        self.assertEqual(box.waiting(), 2)
        self.assertEqual(box.send(self.take), 2)
        self.assertEqual(self.got, ["a", "b"])

    def test_outbox_G2_an_error_of_the_receiver_loses_nothing(self):
        box = self.open()
        box.add("a")

        def broken(id, message):
            box.add("b")
            raise OSError("no network")

        with self.assertRaises(OSError):
            box.send(broken)
        self.assertEqual(box.send(self.take), 2)
        self.assertEqual(self.got, ["a", "b"])

    def test_outbox_G2_an_async_receiver_is_an_error_it_would_never_run(self):
        box = self.open()
        box.add("a")

        async def deliver(id, message):
            return self.take(id, message)

        with self.assertRaisesRegex(TypeError, "async"):
            box.send(deliver)
        self.assertEqual((box.waiting(), self.disk, self.got), (1, [(1, "a")], []))
        self.assertEqual(box.send(self.take), 1)

    def test_outbox_G3_what_was_not_delivered_is_there_after_a_restart(self):
        box = self.open()
        box.add("a")
        box.add("b")
        box.send(lambda id, message: id == 1)
        box = self.open()
        self.assertEqual(box.waiting(), 1)
        self.assertEqual(box.add("c"), 3)  # no number twice
        self.assertEqual(self.disk, [(2, "b"), (3, "c")])
        box.send(self.take)
        self.assertEqual(self.got, ["b", "c"])

    def test_outbox_G3_a_message_that_could_not_be_stored_is_not_added(self):
        box = self.open()
        self.full = True
        with self.assertRaises(OSError):
            box.add("a")
        self.assertEqual(box.waiting(), 0)
        self.full = False
        self.assertEqual(box.add("b"), 1)
        box.send(self.take)
        self.assertEqual(self.got, ["b"])


if __name__ == "__main__":
    unittest.main()
