"""Checks a record (a dict, say from JSON) against what its fields must be and tells everything that is wrong at once."""
import math
from collections import namedtuple

Problem = namedtuple("Problem", "field code")  # code: missing | unknown | kind | small | large | form

_KINDS = {"text": str, "whole": int, "number": (int, float), "yes_no": bool}


class Validator:
    def __init__(self, fields):
        """{"age": {"kind": "whole", "least": 0, "most": 150, "required": False, "test": lambda age: age != 13}}

        kind: text, whole, number or yes_no. least and most: of the number, of a text its length. Everything but `kind` may be left out;
        a field is required unless it says otherwise. test: of our own, asked last.
        """
        self._fields = fields

    def check(self, record):
        """The problems in the order of the fields, unknown fields last; an empty list when the record is right."""
        problems = []
        for name, field in self._fields.items():
            if name not in record:
                code = "missing" if field.get("required", True) else None
            else:
                code = _wrong(field, record[name])
            if code:
                problems.append(Problem(name, code))
        return problems + [Problem(name, "unknown") for name in record if name not in self._fields]


def _wrong(field, value):
    kind = field["kind"]
    if not isinstance(value, _KINDS[kind]) or (kind != "yes_no" and isinstance(value, bool)):  # True is an int in Python
        return "kind"
    if isinstance(value, float) and not math.isfinite(value):
        return "kind"
    size = len(value) if kind == "text" else value
    if "least" in field and size < field["least"]:
        return "small"
    if "most" in field and size > field["most"]:
        return "large"
    return None if "test" not in field or field["test"](value) else "form"
