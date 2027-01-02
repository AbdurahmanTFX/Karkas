"""A note is written, one change is taken back, the note is saved; then the program starts anew and finds it all.

The blocks of the kit at work together: undo, save_file, settings, messages, search_index and event_bus.
"""
import pathlib
import sys
import tempfile
from collections import namedtuple

sys.stdout.reconfigure(encoding="utf-8")  # a console of Windows may know no Russian

for block in ("event_bus", "messages", "save_file", "search_index", "settings", "undo"):
    sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2] / block))
import save_file  # noqa: E402
from event_bus import EventBus  # noqa: E402
from messages import Messages  # noqa: E402
from search_index import SearchIndex  # noqa: E402
from settings import Settings  # noqa: E402
from undo import History  # noqa: E402

TEXTS = {
    "en": {"saved": {"one": "{name} is saved: {count} word", "other": "{name} is saved: {count} words"}},
    "ru": {"saved": {"one": "{name}: сохранено {count} слово", "few": "{name}: сохранено {count} слова", "many": "{name}: сохранено {count} слов", "other": "{name}: сохранено {count} слова"}},
}
Note = namedtuple("Note", "name text")


class Editor:
    def __init__(self, folder):
        self.folder = folder
        self.settings = Settings({"language": "en", "steps back": 100}, {"language": lambda language: language in TEXTS})
        self.settings.load(save_file.load(folder / "settings.json") or "{}")
        self.status = ""
        self.index = SearchIndex()
        self.told = EventBus()
        self.told.on("saved", lambda note: self.index.add(note.name, note.text))
        self.told.on("saved", self.say_saved)

    def open(self, name):
        text = save_file.load(self.folder / name) or ""
        self.index.add(name, text)
        return History(text, self.settings.get("steps back"))

    def save(self, name, document):
        save_file.save(self.folder / name, document.state())
        self.told.emit("saved", Note(name, document.state()))

    def choose(self, setting, value):
        if self.settings.set(setting, value):
            save_file.save(self.folder / "settings.json", self.settings.save())

    def say_saved(self, note):
        self.status = Messages(self.settings.get("language"), TEXTS).say("saved", name=note.name, count=len(note.text.split()))


with tempfile.TemporaryDirectory() as at:
    editor = Editor(pathlib.Path(at))
    editor.choose("language", "ru")
    editor.choose("language", "xx")  # nobody has these texts: it stays
    note = editor.open("shopping")
    for text in ("Buy butter", "Buy butter and bread", "Buy butter and bread and tea"):
        note.push(text)
    said = []
    for step in (lambda: None, note.undo):
        step()
        editor.save("shopping", note)
        print(editor.status)
        said.append((editor.status, editor.index.find("tea")))

    again = Editor(pathlib.Path(at))
    text = again.open("shopping").state()
    found = [again.index.find(word) for word in ("bre", "tea")]
    print(f"after a new start: {text!r}, language {again.settings.get('language')}, 'bre' is in {found[0]}, 'tea' in {found[1]}")
expected = [("shopping: сохранено 6 слов", ["shopping"]), ("shopping: сохранено 4 слова", [])]
if (said, text, again.settings.get("language"), found) != (expected, "Buy butter and bread", "ru", [["shopping"], []]):
    sys.exit("these blocks do not fit together")
