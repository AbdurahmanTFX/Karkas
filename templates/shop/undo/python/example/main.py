"""Three words are typed, two undone, one brought back, another one typed."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
from undo import History  # noqa: E402

text = History("")
for word in ("one", "two", "three"):
    text.push((text.state() + " " + word).strip())
print("typed: ", text.state())
print("undo:  ", text.undo())
print("undo:  ", text.undo())
print("redo:  ", text.redo())
text.push(text.state() + " more")
print("typed: ", text.state())
print("redo:  ", text.redo(), "(what was undone is gone)")
