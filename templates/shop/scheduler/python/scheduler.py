"""Calls things at their time and again every so often. The program calls run() and sleeps as long as it says. No threads, no locks."""
import time


class Scheduler:
    def __init__(self, clock=time.monotonic):
        self._clock = clock
        self._entries = {}  # id -> [time, period or None, call]
        self._last = 0

    def at(self, time, call):
        """Its number, for cancel(); `time` is a time of the clock."""
        return self._add(time, None, call)

    def every(self, period, call):
        """For the first time after one period, which is more than 0 seconds."""
        return self._add(self._clock() + period, period, call)

    def cancel(self, id):
        return self._entries.pop(id, None) is not None

    def run(self):
        """Calls what is due; the seconds until the next call, None when there is none. An error of a call goes on, those behind
        it are called by the next run()."""
        now = self._clock()
        due = sorted((entry[0], id) for id, entry in self._entries.items() if entry[0] <= now)
        for time, id in due:
            entry = self._entries.get(id)
            if entry is None:  # a call before it cancelled it
                continue
            if entry[1] is None:
                del self._entries[id]
            else:
                entry[0] = time + entry[1] * ((now - time) // entry[1] + 1)  # the missed ones are left out
            entry[2]()
        if not self._entries:
            return None
        return max(0, min(entry[0] for entry in self._entries.values()) - self._clock())

    def _add(self, time, period, call):
        self._last += 1
        self._entries[self._last] = [time, period, call]
        return self._last
