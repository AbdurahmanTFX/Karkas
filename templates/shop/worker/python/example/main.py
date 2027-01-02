"""Every ten seconds a report is made and sent. Making one fails for a moment now and then, and for a while the receiver does not answer.

The blocks of the kit at work together: scheduler, job_queue, retry, circuit_breaker, outbox and logger. The example has its own clock.
"""
import pathlib
import sys

for block in ("circuit_breaker", "job_queue", "logger", "outbox", "retry", "scheduler"):
    sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2] / block))
from circuit_breaker import CircuitBreaker  # noqa: E402
from job_queue import JobQueue  # noqa: E402
from logger import Logger  # noqa: E402
from outbox import Outbox  # noqa: E402
from retry import retry  # noqa: E402
from scheduler import Scheduler  # noqa: E402

now = 0
clock = lambda: now  # noqa: E731
disk = []  # what a file would hold
received, asked_in_vain, made = [], 0, 0
written = []  # the lines of the log
kept = 0  # jobs the queue still knew when they were done
fullest = 0  # letters on the disk at most


def sink(text):
    written.append(text)
    print(text)


log = Logger(sink, now=lambda: f"{now:3} s")
timers = Scheduler(clock)
jobs = JobQueue(attempts=3, time_to_answer=60, clock=clock)
line = CircuitBreaker(failures=2, pause=30, clock=clock)
letters = Outbox(lambda messages: disk.__setitem__(slice(None), messages))


def plan():
    global made
    made += 1
    jobs.add(f"report {made}")


def receiver(message):
    global asked_in_vain
    if 20 <= now < 70:
        asked_in_vain += 1
        raise ConnectionError("no answer")
    received.append(message)


def deliver(id, message):
    if not line.allow():
        return False
    try:
        receiver(message)
    except ConnectionError as error:
        line.failure()
        log.log("warn", "not sent", id=id, why=error, token="abc")
        return False
    line.success()
    log.log("info", "sent", id=id, waiting=letters.waiting() - 1)
    return True


def make(job):
    calls = 0

    def attempt():
        nonlocal calls
        calls += 1
        if calls == 1 and job.job.endswith(("2", "5")):
            raise OSError("the disk is busy")
        return job.job + " is made"

    return retry(attempt, attempts=3, sleep=lambda seconds: None)


timers.every(10, plan)
for _ in range(100):
    if now >= 120:
        break
    sleep = timers.run()
    while (job := jobs.take()) is not None:
        letters.add(make(job))
        kept += jobs.done(job)
        fullest = max(fullest, len(disk))
    letters.send(deliver)
    now += sleep

print(f"{len(received)} reports came, {asked_in_vain} calls got no answer, {jobs.size()} jobs and {letters.waiting()} letters are left")
right = received == [f"report {n} is made" for n in range(1, 12)] and (asked_in_vain, kept, fullest) == (3, 11, 8) and jobs.size() + letters.waiting() + len(disk) == 0
right = right and log.last() == written and sum(" info sent " in line for line in written) == 11 and sum('why="no answer" token=***' in line for line in written) == 3
if not right or "abc" in "".join(written):
    sys.exit("these blocks do not fit together")
