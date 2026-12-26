"""Simple stand-ins for the blocks passwords, sessions and rate_limiter."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
from login import Login  # noqa: E402

accounts = {"ann": ("user 1", "stored:tea")}
attempts = {}


def wait(name):
    attempts[name] = attempts.get(name, 0) + 1
    return 0 if attempts[name] <= 3 else 30


door = Login(accounts.get, check=lambda password, stored: stored == "stored:" + password, open_session=lambda user: f"token of {user}", wait=wait, nobody="stored:?")
for name, password in ((" Ann ", "tea"), ("ann", "coffee"), ("bob", "tea"), ("ann", "milk"), ("ann", "tea")):
    token, seconds = door.sign_in(name, password)
    print(f"{name!r} {password!r}:", token or (f"wait {seconds} s" if seconds else "name or password is wrong"))
