"""Says who may do what: a role may do what was granted to it and to the roles it includes. No locks.

A user is a role too: include("ann", "editor").
"""


class Permissions:
    def __init__(self):
        self._granted = {}  # role -> actions
        self._included = {}  # role -> roles

    def grant(self, role, action):
        """"notes.edit", "notes.*" for all under notes, "*" for all."""
        self._granted.setdefault(role, set()).add(action)

    def revoke(self, role, action):
        """False: it was not granted."""
        actions = self._granted.get(role, set())
        known = action in actions
        actions.discard(action)
        return known

    def include(self, role, other):
        """False: `other` includes `role` already."""
        if self._reaches(other, role):
            return False
        self._included.setdefault(role, set()).add(other)
        return True

    def exclude(self, role, other):
        """False: it was not included, at most a role that is included includes it."""
        roles = self._included.get(role, set())
        known = other in roles
        roles.discard(other)
        return known

    def can(self, role, action):
        granted = self._granted.get(role, ())
        words = action.split(".")
        above = [".".join(words[:n]) + ".*" for n in range(1, len(words))]
        return any(a in granted for a in (action, "*", *above)) or any(self.can(r, action) for r in self._included.get(role, ()))

    def _reaches(self, from_, to):
        return from_ == to or any(self._reaches(r, to) for r in self._included.get(from_, ()))
