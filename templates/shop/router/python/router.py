"""Finds what answers a request by its method and path and takes the path apart. No locks."""
import re
from collections import namedtuple
from urllib.parse import unquote

# route None: 405 when `allowed` has methods, else 404. params: {"id": "7"}. allowed: the methods this path has.
Found = namedtuple("Found", "route params allowed")


class Router:
    def __init__(self):
        self._entries = []  # (method, parts of the pattern, route)

    def add(self, method, pattern, route):
        """"/notes/{id}": {id} takes one part of the path."""
        self._entries.append((method, pattern.split("/"), route))

    def find(self, method, path):
        """`path` without what follows '?'."""
        parts = path.split("/")
        fitting = [e for e in self._entries if _fits(e[1], parts)]
        allowed = list(dict.fromkeys(e[0] for e in fitting))
        fitting = [e for e in fitting if e[0] == method]
        if not fitting:
            return Found(None, {}, allowed)
        _, pattern, route = min(fitting, key=lambda e: [_name(part) is not None for part in e[1]])  # a fixed part before a parameter
        params = {_name(want): unquote(have) for want, have in zip(pattern, parts) if _name(want)}
        return Found(route, params, allowed)


def _name(part):
    m = re.fullmatch(r"\{(.+)\}", part)
    return m and m[1]


def _fits(pattern, parts):
    return len(pattern) == len(parts) and all(have != "" if _name(want) else want == unquote(have) for want, have in zip(pattern, parts))
