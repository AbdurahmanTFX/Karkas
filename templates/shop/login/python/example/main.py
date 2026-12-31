"""Signs in with the blocks passwords, sessions and rate_limiter beside it."""
import pathlib
import sys

for block in ("login", "passwords", "sessions", "rate_limiter"):
    sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2] / block))
import passwords  # noqa: E402
from login import Login  # noqa: E402
from rate_limiter import RateLimiter  # noqa: E402
from sessions import Sessions  # noqa: E402

COST = 14  # leave it out in a program: here nobody shall wait
accounts = {"ann": ("user 1", passwords.make("tea", COST))}
sessions = Sessions(idle=1800, longest=86400)
attempts = RateLimiter(rate=1 / 30, burst=3)

door = Login(accounts.get, passwords.check, sessions.open, attempts.take, nobody=passwords.make("a password nobody knows", COST))
users = []
for name, password in ((" Ann ", "tea"), ("ann", "coffee"), ("bob", "tea"), ("ann", "milk"), ("ann", "tea")):
    token, seconds = door.sign_in(name, password)
    users.append(sessions.find(token) if token else None)
    print(f"{name!r} {password!r}:", users[-1] or (f"wait {seconds:.0f} s" if seconds else "name or password is wrong"))
if users != ["user 1", None, None, None, None]:
    sys.exit("these blocks do not fit together")
