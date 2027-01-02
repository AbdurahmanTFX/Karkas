"""Writes what happened as one line a message, without secrets, and keeps the last lines at hand. No locks."""
import collections
import datetime
import re

LEVELS = ("debug", "info", "warn", "error")


def utc_time():
    return datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


class Logger:
    def __init__(self, sink, level="info", keep=100, secrets=("password", "secret", "token", "key"), now=utc_time):
        """`sink(line)` writes a line, `level` is the least that reaches it. `keep` lines of every level stay at hand. The value of a field
        is hidden when its name contains one of `secrets`, in big letters or small ones."""
        self._sink = sink
        self._level = LEVELS.index(level)
        self._last = collections.deque(maxlen=keep)
        self._secrets = [word.lower() for word in secrets]
        self._now = now

    def log(self, level, message, **fields):
        line = f"{self._now()} {level} {_one_line(message)}"
        for name, value in fields.items():
            hidden = any(word in name.lower() for word in self._secrets)
            line += f" {_value(name)}={'***' if hidden else _value(value)}"
        self._last.append(line)
        if LEVELS.index(level) < self._level:
            return
        try:
            self._sink(line)
        except Exception:  # a full disk is no reason to stop the program; last() still has the line
            pass

    def last(self):
        """The lines at hand, the oldest first."""
        return list(self._last)


def _one_line(text):
    return re.sub(r"[\x00-\x1f\x7f\x85\u2028\u2029]", " ", str(text).replace("\n", "\\n"))


def _value(value):
    """Of a field or its name: in quotes when its end could not be seen without them."""
    line = _one_line(value)
    return line if re.fullmatch(r'[^ "=]+', line) else '"' + line.replace('"', '\\"') + '"'
