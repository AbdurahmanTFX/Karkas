"""A server answers at the third attempt, another one never, and a wrong password is not tried again."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
from retry import retry  # noqa: E402

waits = []


def server(works_at):
    calls = 0

    def call():
        nonlocal calls
        calls += 1
        if calls < works_at:
            raise ConnectionError(f"no answer, call {calls}")
        return f"answer to call {calls}"

    return call


def wrong_password():
    raise PermissionError("wrong password")


for name, call in (("slow", server(3)), ("dead", server(99)), ("strict", wrong_password)):
    waits.clear()
    try:
        said = retry(call, attempts=4, final=[PermissionError], sleep=waits.append, chance=lambda: 1.0)
    except OSError as error:
        said = f"error: {error}"
    print(f"{name:6} {said}; waited {waits}")
