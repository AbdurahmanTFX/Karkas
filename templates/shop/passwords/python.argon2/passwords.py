"""Makes and checks the text a password is stored as: Argon2id by the package argon2-cffi, a new salt each time."""
import unicodedata

from argon2 import PasswordHasher, Type, extract_parameters
from argon2.exceptions import Argon2Error, InvalidHashError

COST = 16  # 2**16 KB, 64 MB, gone over PASSES times: some tenths of a second; the hash is as hard to guess as this is slow and large
PASSES = 3


def make(password, cost=COST):
    return _hasher(cost).hash(_text(password))


def check(password, stored):
    """False for a stored text that is damaged as well."""
    if _parts(stored) is None:
        return False
    try:
        return _hasher(COST).verify(stored, _text(password))  # with the cost the stored text names
    except (Argon2Error, InvalidHashError):
        return False


def outdated(stored, cost=COST):
    """True: make it anew when the password is at hand, that is after check() said yes."""
    parts = _parts(stored)
    return parts is None or parts.memory_cost < 2**cost or parts.time_cost < PASSES


def _hasher(cost):
    return PasswordHasher(time_cost=PASSES, memory_cost=2**cost, parallelism=1)


def _parts(stored):
    try:
        parts = extract_parameters(stored or "")
    except InvalidHashError:
        return None
    sound = parts.type is Type.ID and parts.memory_cost <= 2**20 and parts.time_cost <= 20 and parts.parallelism <= 16
    return parts if sound else None


def _text(password):
    return unicodedata.normalize("NFKC", password)  # an accent can be typed as one sign or as two
