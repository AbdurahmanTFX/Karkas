"""A ball at 2 m/s. The frames are uneven, one is a halt of three seconds; the steps are always 0.1 s."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
from fixed_step import FixedStep  # noqa: E402

DT = 0.1
steps = FixedStep(DT, most=5)
before = now = 0.0
for frame in (0.03, 0.09, 0.25, 0.1, 3.0, 0.05):
    due = steps.advance(frame)
    for _ in range(due):
        before, now = now, now + 2 * DT
    drawn = before + (now - before) * steps.blend()
    print(f"frame {frame:4} s  steps {due}  ball at {now:.1f} m, drawn at {drawn:.2f} m")
