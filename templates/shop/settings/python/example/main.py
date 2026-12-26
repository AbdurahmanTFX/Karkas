"""A size that must be more than 0; then a file somebody changed by hand."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
from settings import Settings  # noqa: E402

settings = Settings({"size": 12, "theme": "light", "sound": True}, fits={"size": lambda size: size > 0})
print("size 14:", settings.set("size", 14), " size -3:", settings.set("size", -3), " colour:", settings.set("colour", "red"))
settings.set("theme", "dark")
settings.reset("theme")
print("saved:", " ".join(settings.save().split()))
for problem in settings.load('{"size": "big", "theme": "dark", "volume": 3}'):
    print("in the file:", problem)
print("now:", {name: settings.get(name) for name in ("size", "theme", "sound")})
