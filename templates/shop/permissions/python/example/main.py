"""A reader, an editor who may do what a reader may, and Ann, an editor who may also invite."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
from permissions import Permissions  # noqa: E402

rights = Permissions()
rights.grant("reader", "notes.read")
rights.grant("editor", "notes.*")
rights.include("editor", "reader")
rights.include("ann", "editor")
rights.grant("ann", "users.invite")
for who, action in (("reader", "notes.read"), ("reader", "notes.edit"), ("ann", "notes.edit"), ("ann", "users.invite"), ("ann", "users.delete"), ("bob", "notes.read")):
    print(f"{who:6} {action:13} {'yes' if rights.can(who, action) else 'no'}")
print("the reader includes the editor:", rights.include("reader", "editor"))
rights.revoke("ann", "users.invite")
print("ann may still invite:", rights.can("ann", "users.invite"))
