"""A payment comes twice, then its key comes with another sum."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
from idempotency import Conflict, Idempotency  # noqa: E402

now = 0.0
once = Idempotency(ttl=3600, clock=lambda: now)
receipts = []


def pay(key, sum):
    def call():
        receipts.append(sum)
        return f"receipt {len(receipts)} for {sum}"

    try:
        return once.run(key, f"pay {sum}", call)
    except Conflict:
        return "refused: this key was another payment"


print(pay("k1", 5))
print(pay("k1", 5), "(again)")
print(pay("k1", 500))
print(pay("k2", 7))
print("paid", len(receipts), "times, answers kept:", once.size())
now = 3600
print("an hour later answers kept:", once.size())
