"""Pages of two; between the first and the second page one item goes and another one comes."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
from pager import page  # noqa: E402

notes = [(1, "bread"), (3, "tea"), (4, "salt"), (6, "jam"), (8, "milk")]
after = None
while True:
    found = page(notes, key=lambda note: note[0], after=after, size=2)
    print([text for _, text in found.items], "next:", found.next)
    if found.next is None:
        break
    if after is None:
        notes.pop(0)
        notes.insert(0, (2, "sugar"))
        print("  bread went, sugar came")
    after = found.next
