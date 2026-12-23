import pathlib
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2]))
from validator import Validator  # noqa: E402

USERS = Validator({
    "name": {"kind": "text", "least": 1, "most": 5},
    "age": {"kind": "whole", "least": 0, "most": 150},
    "height": {"kind": "number", "least": 0.5, "most": 2.5},
    "news": {"kind": "yes_no"},
    "mail": {"kind": "text", "required": False, "test": lambda text: "@" in text},
})
ANN = {"name": "Ann", "age": 30, "height": 1.7, "news": False, "mail": "a@b"}


def code(**changed):
    problems = USERS.check({**ANN, **changed})
    return problems[0].code if problems else ""


class ValidatorTest(unittest.TestCase):
    def test_validator_G1_a_right_record_passes(self):
        self.assertEqual(USERS.check(ANN), [])
        self.assertEqual(code(news=True), "")

    def test_validator_G1_limits_hold_to_the_last_value(self):
        self.assertEqual([code(age=n) for n in (0, -1, 150, 151)], ["", "small", "", "large"])
        self.assertEqual([code(height=n) for n in (2.5, 2.51, 1)], ["", "large", ""])
        self.assertEqual([code(name=n) for n in ("", "Алиса", "Alisia")], ["small", "", "large"])

    def test_validator_G1_a_value_of_another_kind_is_refused(self):
        self.assertEqual([code(age=n) for n in ("30", 30.5, None, True)], ["kind"] * 4)
        self.assertEqual([code(height=n) for n in ("tall", float("nan"), False)], ["kind"] * 3)
        self.assertEqual([code(name=5), code(news=1)], ["kind"] * 2)

    def test_validator_G1_a_test_of_our_own_decides(self):
        self.assertEqual(code(mail="nowhere"), "form")

    def test_validator_G2_everything_that_is_wrong_is_told_at_once(self):
        problems = USERS.check({"name": "Ann", "age": 200, "height": "x", "mail": "?"})
        self.assertEqual(problems, [("age", "large"), ("height", "kind"), ("news", "missing"), ("mail", "form")])

    def test_validator_G2_a_missing_field_is_told_when_it_is_required(self):
        self.assertEqual(USERS.check({k: v for k, v in ANN.items() if k != "mail"}), [])
        self.assertEqual(USERS.check({k: v for k, v in ANN.items() if k != "age"}), [("age", "missing")])

    def test_validator_G3_a_field_nobody_described_is_refused(self):
        self.assertEqual(USERS.check({**ANN, "admin": True}), [("admin", "unknown")])


if __name__ == "__main__":
    unittest.main()
