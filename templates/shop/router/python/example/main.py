"""Four routes that are functions, and requests of every kind."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
from router import Router  # noqa: E402

site = Router()
site.add("GET", "/notes", lambda: "the list of notes")
site.add("POST", "/notes", lambda: "a new note is kept")
site.add("GET", "/notes/{id}", lambda id: f"note {id}")
site.add("GET", "/notes/new", lambda: "an empty form")
for method, path in (("GET", "/notes"), ("GET", "/notes/7"), ("GET", "/notes/new"), ("GET", "/notes/bread%20%26%20tea"), ("DELETE", "/notes"), ("GET", "/cats")):
    route, params, allowed = site.find(method, path)
    if route:
        print(method, path, "-> 200", route(**params))
    else:
        print(method, path, "->", f"405, there is {', '.join(allowed)}" if allowed else 404)
