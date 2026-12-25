"""The same messages in two languages; Russian lacks one of them."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
from messages import Messages  # noqa: E402

TEXTS = {
    "en": {"hello": "Hello, {name}!", "files": {"one": "{count} file", "other": "{count} files"}, "beta": "A trial version"},
    "ru": {"hello": "Привет, {name}!", "files": {"one": "{count} файл", "few": "{count} файла", "many": "{count} файлов"}},
}
for language in ("en", "ru"):
    texts = Messages(language, TEXTS)
    print(texts.say("hello", name="{Ann}"))
    print(", ".join(texts.say("files", count=n) for n in (1, 2, 5, 21)))
    print(texts.say("beta"), "/", texts.say("nobody.has.it"))
