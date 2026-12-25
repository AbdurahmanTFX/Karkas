"""Three jobs; the letter always fails, and the worker with the picture falls silent once."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
from job_queue import JobQueue  # noqa: E402

now = 0.0
queue = JobQueue(attempts=2, time_to_answer=10, clock=lambda: now)
queue.add("shrink a picture")
queue.add("send a letter")
queue.add("put out a fire", urgency=5)
silent = True
while queue.size():
    taken = queue.take()
    if taken is None:
        now += 10
        print("  ... nobody answered for 10 s")
    elif "picture" in taken.job and silent:
        silent = False
        print(f"{taken.job}, attempt {taken.attempt}: the worker is silent")
    elif "letter" in taken.job:
        print(f"{taken.job}, attempt {taken.attempt}: failed")
        queue.failed(taken)
    else:
        print(f"{taken.job}, attempt {taken.attempt}: done")
        queue.done(taken)
print("given up:", queue.dead())
