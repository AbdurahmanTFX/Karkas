"""A sign-in is written without its password; after an error the last lines are at hand."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
from logger import Logger  # noqa: E402

log = Logger(sink=print, level="info", now=lambda: "2026-01-31T09:30:00Z")
log.log("debug", "asking the database")  # below the level: only kept
log.log("info", "signed in", user="ann", password="hunter2")
log.log("info", "a visitor writes\n2026-01-31T09:30:01Z info all is well")
log.log("error", "cannot save", file="notes 1.txt")
print("for the report:")
for line in log.last():
    print("  " + line)
