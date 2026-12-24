import pathlib
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2]))
from state_machine import StateMachine  # noqa: E402

ORDER = {("new", "pay"): "paid", ("paid", "send"): "sent", ("new", "cancel"): "cancelled", ("paid", "cancel"): "refunded",
         ("paid", "note"): "paid"}


class StateMachineTest(unittest.TestCase):
    def setUp(self):
        self.told = []
        self.order = StateMachine("new", ORDER, lambda *change: self.told.append((*change, self.order.state())))

    def test_state_machine_G1_an_event_leads_to_the_state_of_the_table(self):
        order = StateMachine("new", ORDER)
        self.assertEqual(order.state(), "new")
        self.assertTrue(order.fire("pay"))
        self.assertEqual(order.state(), "paid")
        self.assertTrue(order.fire("cancel"))  # the same event elsewhere leads elsewhere
        self.assertEqual(order.state(), "refunded")

    def test_state_machine_G2_an_event_that_does_not_fit_changes_nothing(self):
        self.assertFalse(self.order.fire("send"))
        self.assertFalse(self.order.fire("fly"))
        self.assertEqual((self.order.state(), self.told), ("new", []))

    def test_state_machine_G2_what_fits_can_be_asked_before(self):
        self.assertEqual([self.order.can("pay"), self.order.can("send"), self.order.state()], [True, False, "new"])
        self.order.fire("pay")
        self.assertEqual([self.order.can("pay"), self.order.can("send")], [False, True])

    def test_state_machine_G3_a_change_is_told_once_and_after_it_happened(self):
        self.order.fire("pay")
        self.order.fire("note")
        self.assertEqual(self.told, [("new", "pay", "paid", "paid"), ("paid", "note", "paid", "paid")])

    def test_state_machine_G3_the_listener_may_fire_the_next_event(self):
        order = StateMachine("new", ORDER, lambda old, event, new: new == "paid" and order.fire("send"))
        self.assertTrue(order.fire("pay"))
        self.assertEqual(order.state(), "sent")


if __name__ == "__main__":
    unittest.main()
