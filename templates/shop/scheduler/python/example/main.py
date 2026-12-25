"""A tick every two seconds and tea after three; the clock of the example jumps as far as run() says."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
from scheduler import Scheduler  # noqa: E402

now = 0.0
plan = Scheduler(clock=lambda: now)
tick = plan.every(2, lambda: print(f"{now:.0f} s  tick"))
plan.at(3, lambda: print(f"{now:.0f} s  tea is ready"))
plan.at(7, lambda: print(f"{now:.0f} s  no more ticks") or plan.cancel(tick))
while (wait := plan.run()) is not None:
    now += wait
