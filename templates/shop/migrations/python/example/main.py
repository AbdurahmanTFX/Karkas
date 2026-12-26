"""Notes of version 0 are brought to version 2; notes of version 9 are refused."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
from migrations import Migrations  # noqa: E402

steps = Migrations([
    lambda notes: {"notes": notes},  # 1: a list becomes an object
    lambda data: {**data, "language": "en"},  # 2: it knows its language
])
print("today:", steps.today())
data = steps.run(0, ["bread", "tea"], lambda version, now: print(f"  saved as version {version}: {now}"))
print("the program works with", data)
print("of today, nothing to do:", steps.run(2, data, print) == data)
try:
    steps.run(9, data, print)
except Exception as error:
    print("version 9 is refused:", type(error).__name__)
