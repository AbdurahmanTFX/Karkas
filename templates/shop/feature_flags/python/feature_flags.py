"""Switches a feature on for a share of the users, the same ones every time. No locks.

Nothing about a user is stored: a number is computed from the flag and the user, the same one in the C++, Python and JavaScript of this
block.
"""


class FeatureFlags:
    def __init__(self):
        self._shares = {}

    def set(self, flag, share):
        """0: off, 1: on for everybody, 0.1: for a tenth of the users."""
        self._shares[flag] = share

    def enabled(self, flag, user=""):
        return flag in self._shares and _place(flag, user) < self._shares[flag]


def _place(flag, user):
    """Where a user stands from 0 to 1 for this flag: FNV-1a, its bits mixed once more so that ann1 and ann2 stand apart."""
    h = 2166136261
    for byte in f"{flag}/{user}".encode():
        h = (h ^ byte) * 16777619 & 0xFFFFFFFF
    h = (h ^ h >> 16) * 2246822507 & 0xFFFFFFFF
    h = (h ^ h >> 13) * 3266489909 & 0xFFFFFFFF
    return (h ^ h >> 16) / 2**32
