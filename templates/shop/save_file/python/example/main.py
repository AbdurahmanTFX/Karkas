"""Two saves; then the file is damaged, and the copy of the save before comes."""
import pathlib
import sys
import tempfile

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
from save_file import load, save  # noqa: E402


def whole(text):
    return text.endswith("end\n")


with tempfile.TemporaryDirectory() as folder:
    game = pathlib.Path(folder) / "game.txt"
    print("before the first save:", load(game))
    save(game, "level 1\nend\n")
    save(game, "level 2\nend\n")
    print("saved:", load(game, whole).split("\n")[0])
    game.write_text("level 3\n")  # another program stopped in the middle
    print("damaged, so the copy:", load(game, whole).split("\n")[0])
