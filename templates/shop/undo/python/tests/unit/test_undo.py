import pathlib
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2]))
from undo import History  # noqa: E402


def typed(letters, **limit):
    h = History("", **limit)
    for n in range(1, len(letters) + 1):
        h.push(letters[:n])
    return h


class UndoTest(unittest.TestCase):
    def test_undo_G1_undo_brings_back_each_state_in_turn(self):
        h = typed("abc")
        self.assertEqual([h.state(), h.undo(), h.undo(), h.state()], ["abc", "ab", "a", "a"])

    def test_undo_G1_redo_goes_the_way_forth(self):
        h = typed("abc")
        h.undo()
        h.undo()
        self.assertEqual([h.redo(), h.redo(), h.state()], ["ab", "abc", "abc"])

    def test_undo_G1_at_the_end_nothing_happens(self):
        h = typed("a")
        self.assertEqual([h.redo(), h.state()], [None, "a"])
        self.assertEqual([h.undo(), h.undo(), h.state(), h.redo()], ["", None, "", "a"])

    def test_undo_G2_a_new_state_drops_what_was_undone(self):
        h = typed("abc")
        h.undo()
        h.undo()
        h.push("ax")
        self.assertEqual([h.redo(), h.state(), h.undo(), h.redo()], [None, "ax", "a", "ax"])

    def test_undo_G3_the_oldest_step_goes_when_there_are_too_many(self):
        h = typed("abcd", limit=2)
        self.assertEqual([h.undo(), h.undo(), h.undo()], ["abc", "ab", None])
        usual = typed("x" * 150)
        steps = 0
        while usual.undo() is not None:
            steps += 1
        self.assertEqual(steps, 100)


if __name__ == "__main__":
    unittest.main()
