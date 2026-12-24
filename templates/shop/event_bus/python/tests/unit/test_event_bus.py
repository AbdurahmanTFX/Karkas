import pathlib
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2]))
from event_bus import EventBus  # noqa: E402


class EventBusTest(unittest.TestCase):
    def setUp(self):
        self.bus = EventBus()
        self.heard = []

    def test_event_bus_G1_a_listener_gets_the_events_of_its_topic(self):
        self.bus.on("saved", self.heard.append)
        self.bus.on("closed", lambda e: self.heard.append(f"closed {e}"))
        self.assertEqual(self.bus.emit("saved", "a"), [])
        self.bus.emit("saved", "b")
        self.bus.emit("nobody listens", "c")
        self.assertEqual(self.heard, ["a", "b"])

    def test_event_bus_G1_listeners_are_told_in_the_order_they_joined(self):
        for name in ("one", "two", "three"):
            self.bus.on("t", lambda e, name=name: self.heard.append(name))
        self.bus.emit("t", None)
        self.assertEqual(self.heard, ["one", "two", "three"])

    def test_event_bus_G1_one_that_left_gets_nothing_more(self):
        first = self.bus.on("t", lambda e: self.heard.append("first"))
        second = self.bus.on("t", lambda e: self.heard.append("second"))
        self.assertNotEqual(first, second)
        self.assertTrue(self.bus.off(first))
        self.assertFalse(self.bus.off(first))
        self.bus.emit("t", None)
        self.assertEqual(self.heard, ["second"])

    def test_event_bus_G2_one_that_leaves_during_an_event_is_not_told_any_more(self):
        def once(_):
            self.heard.append("once")
            self.bus.off(own)
            self.bus.off(later)

        own = self.bus.on("t", once)
        later = self.bus.on("t", lambda e: self.heard.append("later"))
        self.bus.on("t", lambda e: self.heard.append("last"))
        self.assertEqual(self.bus.emit("t", None), [])
        self.bus.emit("t", None)
        self.assertEqual(self.heard, ["once", "last", "last"])

    def test_event_bus_G2_one_that_joins_during_an_event_hears_the_next_one(self):
        def join(_):
            self.bus.off(own)
            self.bus.on("t", self.heard.append)

        own = self.bus.on("t", join)
        self.bus.emit("t", "a")
        self.assertEqual(self.heard, [])
        self.bus.emit("t", "b")
        self.assertEqual(self.heard, ["b"])

    def test_event_bus_G3_a_listener_that_fails_stops_nobody(self):
        def broken(_):
            raise OSError("disk full")

        self.bus.on("t", broken)
        self.bus.on("t", self.heard.append)
        errors = self.bus.emit("t", "a")
        self.assertEqual([str(e) for e in errors], ["disk full"])
        self.assertEqual(self.heard, ["a"])


if __name__ == "__main__":
    unittest.main()
