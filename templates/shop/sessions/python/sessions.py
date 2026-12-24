"""Remembers who is signed in by a random token, for a limited time. In memory, no locks."""
import secrets
import time


def random_token():
    return secrets.token_hex(32)


class Sessions:
    def __init__(self, idle, longest, clock=time.monotonic, tokens=random_token):
        """A session ends `idle` seconds after its last use and `longest` seconds after it was opened."""
        self._idle = idle
        self._longest = longest
        self._clock = clock
        self._tokens = tokens
        self._sessions = {}  # token -> [user, opened, used]

    def open(self, user):
        """The token."""
        self._sessions = {token: s for token, s in self._sessions.items() if not self._ended(s)}
        token = self._tokens()
        while token in self._sessions:
            token = self._tokens()
        now = self._clock()
        self._sessions[token] = [user, now, now]
        return token

    def find(self, token):
        """The user, None when no such session is open. Counts as a use."""
        session = self._sessions.get(token)
        if session is None:
            return None
        if self._ended(session):
            del self._sessions[token]
            return None
        session[2] = self._clock()
        return session[0]

    def close(self, token):
        return self._sessions.pop(token, None) is not None

    def close_all(self, user):
        """How many there were."""
        before = len(self._sessions)
        self._sessions = {token: s for token, s in self._sessions.items() if s[0] != user}
        return before - len(self._sessions)

    def size(self):
        return len(self._sessions)

    def _ended(self, session):
        _, opened, used = session
        now = self._clock()
        return now >= used + self._idle or now >= opened + self._longest
