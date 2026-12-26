"""A service is down from the third second to the ninth. One call a second, and nobody waits for it in vain."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
from circuit_breaker import CircuitBreaker  # noqa: E402

now = 0
breaker = CircuitBreaker(failures=2, pause=3, clock=lambda: now)
for now in range(12):
    if not breaker.allow():
        print(f"{now:2} s  not called")
    elif 3 <= now < 9:
        breaker.failure()
        print(f"{now:2} s  called, it failed")
    else:
        breaker.success()
        print(f"{now:2} s  called, it works")
