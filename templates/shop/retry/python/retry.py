"""Makes a failed call again, with growing waits, until it works or no attempt is left."""
import random
import time


def retry(call, attempts=5, first=0.1, longest=10.0, final=(), sleep=time.sleep, chance=random.random):
    """What call() returns. An exception of the classes `final` is not tried again; when no attempt is left the last one goes on.

    first: seconds before the second attempt, then twice as long each time, up to `longest`.
    """
    attempt, wait = 1, first
    while True:
        try:
            return call()
        except Exception as error:
            if attempt >= attempts or isinstance(error, tuple(final)):
                raise
        # At least half of the wait, the rest by chance: callers that failed together do not come back together.
        sleep(min(wait, longest) * (0.5 + chance() / 2))
        attempt, wait = attempt + 1, wait * 2
