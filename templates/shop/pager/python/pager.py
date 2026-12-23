"""Gives a long sorted list out in pages that stay right while the list changes: the next page begins behind a key, not at a number."""
import bisect
from collections import namedtuple

MOST = 100  # items on a page

Page = namedtuple("Page", "items next")  # next: `after` of the next page, None on the last one


def page(items, key, after=None, size=20):
    """`items` sorted by key(item), small to large, another key for every item. `after`: the `next` of the page before, None for the first."""
    first = 0 if after is None else bisect.bisect_right(items, after, key=key)
    last = first + max(1, min(size, MOST))
    found = items[first:last]
    return Page(found, key(found[-1]) if last < len(items) else None)
