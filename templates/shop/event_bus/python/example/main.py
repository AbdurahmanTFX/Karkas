"""Three listeners, one of them fails, one leaves."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
from event_bus import EventBus  # noqa: E402


def broken(name):
    raise OSError(f"no room for a copy of {name}")


bus = EventBus()
bus.on("saved", lambda name: print("  title bar:", name))
bus.on("saved", broken)
last = bus.on("saved", lambda name: print("  list of files:", name))
print("saved notes.txt")
for error in bus.emit("saved", "notes.txt"):
    print("  failed:", error)
bus.off(last)
print("saved plan.txt")
bus.emit("saved", "plan.txt")
print("nobody listens to 'closed':", bus.emit("closed", "plan.txt"))
