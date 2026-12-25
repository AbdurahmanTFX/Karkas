"""The network breaks after the first message; after a restart the rest goes."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
from outbox import Outbox  # noqa: E402

disk = []


def store(messages):
    disk[:] = messages  # a program writes a file here


def broken_after(count):
    def deliver(number, text):
        nonlocal count
        count -= 1
        print(f"  {number} {text}: {'taken' if count >= 0 else 'no network'}")
        return count >= 0

    return deliver


box = Outbox(store)
for text in ("hello", "are you there?", "bye"):
    box.add(text)
print("sent:", box.send(broken_after(1)), " waiting:", box.waiting())
print("the program starts again")
box = Outbox(store, stored=disk)
print("sent:", box.send(broken_after(99)), " waiting:", box.waiting())
