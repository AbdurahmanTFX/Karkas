"""Opens a session for the right name and password and tells a stranger nothing. Names are kept in lower case (str.casefold)."""
from collections import namedtuple

Answer = namedtuple("Answer", "token wait")  # token None: refused; wait > 0: too many attempts, 0: name or password is wrong


class Login:
    def __init__(self, find_account, check, open_session, wait, nobody):
        """What a sign-in needs from others; the blocks of the shop fit.

        find_account(name)       the user and the stored password, None when nobody has this name
        check(password, stored)  passwords.check
        open_session(user)       the token, Sessions.open
        wait(name)               seconds until the next attempt, 0: go on; RateLimiter.take
        nobody                   a stored password nobody knows, made as the others are: an unknown name takes as long as a known one
        """
        self._find_account = find_account
        self._check = check
        self._open_session = open_session
        self._wait = wait
        self._nobody = nobody

    def sign_in(self, name, password):
        name = name.strip().casefold()
        wait = self._wait(name)
        if wait > 0:
            return Answer(None, wait)
        account = self._find_account(name)
        user, stored = account or (None, self._nobody)
        right = self._check(password, stored)  # also for nobody: the time tells nothing
        if account is None or not right:
            return Answer(None, 0)
        return Answer(self._open_session(user), 0)
