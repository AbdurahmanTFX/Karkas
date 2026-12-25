"""Little work here, so that the example is quick; leave `cost` out in a program."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
from passwords import check, make, outdated  # noqa: E402

stored = make("correct horse", cost=12)
print("stored as:", stored[:10] + "...")
print("the right one:", check("correct horse", stored), " a wrong one:", check("Correct horse", stored))
print("the same password again gives another text:", make("correct horse", cost=12) != stored)
print("made with less work than today:", outdated(stored))
print("a damaged text lets nobody in:", check("correct horse", stored[:-4]))
