"""A form that is right and one with five things wrong."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
from validator import Validator  # noqa: E402

form = Validator({
    "name": {"kind": "text", "least": 1, "most": 20},
    "age": {"kind": "whole", "least": 0, "most": 150},
    "mail": {"kind": "text", "test": lambda mail: "@" in mail},
    "news": {"kind": "yes_no", "required": False},
})
print("right:", form.check({"name": "Ann", "age": 30, "mail": "ann@example.org"}))
for problem in form.check({"name": "", "age": 200, "mail": "nowhere", "news": "maybe", "admin": True}):
    print(f"  {problem.field}: {problem.code}")
