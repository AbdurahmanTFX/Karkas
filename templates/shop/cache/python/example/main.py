"""Two places, three pages, and an entry that grows old."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
from cache import Cache  # noqa: E402

now = 0.0
pages = Cache(limit=2, ttl=60, clock=lambda: now)
pages.put("home", "<h1>Home</h1>")
pages.put("news", "<h1>News</h1>")
print("home:", pages.get("home"))
pages.put("shop", "<h1>Shop</h1>")
print("news, which nobody asked for, had to go:", pages.get("news"))
print("kept:", pages.size())
now = 61
print("home after a minute:", pages.get("home"), " kept:", pages.size())
