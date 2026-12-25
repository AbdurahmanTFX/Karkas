"""Two requests a second, three at once after a rest. Ann floods, Bob does not notice."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
from rate_limiter import RateLimiter  # noqa: E402

now = 0.0
limiter = RateLimiter(rate=2, burst=3, clock=lambda: now)
for now, key in ((0, "ann"), (0, "ann"), (0, "ann"), (0, "ann"), (0, "bob"), (0.25, "ann"), (0.5, "ann")):
    wait = limiter.take(key)
    print(f"{now:4} s  {key}  {'passes' if wait == 0 else f'waits {wait:.2f} s'}")
print("keys known:", limiter.size())
