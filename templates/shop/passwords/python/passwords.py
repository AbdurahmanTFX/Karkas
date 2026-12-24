"""Makes and checks the text a password is stored as: scrypt from the standard library, a new salt each time."""
import hashlib
import hmac
import re
import secrets
import unicodedata

COST = 17  # 2**17 blocks of 1 KB, about 0.3 s and 128 MB a password; the hash is as hard to guess as this is slow


def make(password, cost=COST):
    salt = secrets.token_bytes(16)
    return f"scrypt${cost}${salt.hex()}${_hash(password, salt, cost).hex()}"


def check(password, stored):
    """False for a stored text that is damaged as well."""
    parts = _parts(stored)
    if parts is None:
        return False
    cost, salt, hash = parts
    return hmac.compare_digest(_hash(password, salt, cost), hash)


def outdated(stored, cost=COST):
    """True: make it anew when the password is at hand, that is after check() said yes."""
    parts = _parts(stored)
    return parts is None or parts[0] < cost


def _parts(stored):
    m = re.fullmatch(r"scrypt\$(\d\d?)\$([0-9a-f]{32})\$([0-9a-f]{64})", stored or "", re.ASCII)
    if m is None or not 1 <= int(m[1]) <= 20:
        return None
    return int(m[1]), bytes.fromhex(m[2]), bytes.fromhex(m[3])


def _hash(password, salt, cost):
    text = unicodedata.normalize("NFKC", password).encode()  # an accent can be typed as one sign or as two
    return hashlib.scrypt(text, salt=salt, n=2**cost, r=8, p=1, maxmem=2**cost * 2048, dklen=32)
