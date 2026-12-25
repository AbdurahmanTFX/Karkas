"""Keeps things that are dear to make for their next use. No locks."""


class ObjectPool:
    def __init__(self, most, make, clean):
        """At most `most` objects at a time. `make()` makes one, `clean(object)` makes a used one as new."""
        self._most = most
        self._make = make
        self._clean = clean
        self._free = []
        self._used = {}  # id(object) -> object

    def take(self):
        """None: all are in use. An error of `make` goes on."""
        if not self._free:
            if len(self._used) >= self._most:
                return None
            self._free.append(self._make())
        object = self._free.pop()
        self._used[id(object)] = object
        return object

    def give(self, object):
        """False: it is not one that was taken."""
        if self._used.get(id(object)) is not object or object is None:
            return False
        del self._used[id(object)]
        self._clean(object)
        self._free.append(object)
        return True

    def size(self):
        """Objects made so far, in use or not."""
        return len(self._free) + len(self._used)
