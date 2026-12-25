"""A new page for more and more of a thousand users; whoever saw it once goes on seeing it."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
from feature_flags import FeatureFlags  # noqa: E402

flags = FeatureFlags()
users = [f"user{n}" for n in range(1000)]
before = set()
for share in (0, 0.1, 0.5, 1):
    flags.set("new_page", share)
    now = {u for u in users if flags.enabled("new_page", u)}
    print(f"share {share:<4} {len(now):4} users, {len(before - now)} lost it")
    before = now
print("a flag nobody set:", flags.enabled("old_page", "user1"))
