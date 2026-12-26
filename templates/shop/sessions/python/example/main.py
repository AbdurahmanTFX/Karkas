"""A phone and a computer of Ann: the phone falls asleep, then she signs out everywhere."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
from sessions import Sessions  # noqa: E402

now = 0.0
sessions = Sessions(idle=30 * 60, longest=12 * 3600, clock=lambda: now)
phone, desk = sessions.open("ann"), sessions.open("ann")
print("a token has", len(phone), "signs, no two are the same:", phone != desk)
for now in (20 * 60, 40 * 60):
    sessions.find(desk)
print("after 40 minutes the computer:", sessions.find(desk), " the phone:", sessions.find(phone))
print("somebody guesses:", sessions.find("0" * 64))
sessions.open("ann")
print("signed out everywhere:", sessions.close_all("ann"), "sessions, the computer:", sessions.find(desk))
