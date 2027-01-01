"""A service for notes without a network: seventeen requests go through all of it, from the address they come from to the note.

The blocks of the kit at work together: settings, logger, rate_limiter, router, sessions, login, passwords, permissions, validator and
idempotency. The example has its own clock.
"""
import json
import pathlib
import sys

for block in ("idempotency", "logger", "login", "passwords", "permissions", "rate_limiter", "router", "sessions", "settings", "validator"):
    sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2] / block))
import passwords  # noqa: E402
from idempotency import Conflict, Idempotency  # noqa: E402
from logger import Logger  # noqa: E402
from login import Login  # noqa: E402
from permissions import Permissions  # noqa: E402
from rate_limiter import RateLimiter  # noqa: E402
from router import Router  # noqa: E402
from sessions import Sessions  # noqa: E402
from settings import Settings  # noqa: E402
from validator import Validator  # noqa: E402

COST = 14  # leave it out in a program: here nobody shall wait
now = 0
clock = lambda: now  # noqa: E731

options = Settings({"burst": 60, "session": 1800})
options.load('{"burst": 3}')  # from the file of this server
written = []  # the lines of the log


def sink(text):
    written.append(text)
    print(text)


log = Logger(sink, now=lambda: f"{now:3} s")
limits = RateLimiter(rate=1, burst=options.get("burst"), clock=clock)
sessions = Sessions(idle=options.get("session"), longest=86400, clock=clock)
accounts = {"ann": ("ann", passwords.make("tea", COST)), "bob": ("bob", passwords.make("milk", COST))}
door = Login(accounts.get, passwords.check, sessions.open, RateLimiter(1 / 30, 3, clock).take, nobody=passwords.make("a password nobody knows", COST))
rights = Permissions()
rights.grant("reader", "notes.read")
rights.grant("writer", "notes.add")
rights.include("writer", "reader")
rights.include("ann", "writer")
rights.include("bob", "reader")
form = Validator({"text": {"kind": "text", "least": 1, "most": 100}})
once = Idempotency(ttl=3600, clock=clock)
notes = {}


def sign_in(user, params, body, key):
    token, wait = door.sign_in(body["name"], body["password"])
    return (200, token) if token else (429, wait) if wait else (401, "name or password is wrong")


def add_note(user, params, body, key):
    if not rights.can(user, "notes.add"):
        return 403, "not yours"
    if problems := form.check(body):
        return 422, [f"{p.field}: {p.code}" for p in problems]

    def add():
        notes[str(len(notes) + 1)] = body["text"]
        return str(len(notes))

    try:
        return 201, once.run(f"{user} {key}", json.dumps(body, sort_keys=True), add)
    except Conflict:
        return 409, "this key came with another note"


def read_note(user, params, body, key):
    if not rights.can(user, "notes.read"):
        return 403, "not yours"
    return (200, notes[params["id"]]) if params["id"] in notes else (404, "no such note")


routes = Router()
routes.add("POST", "/login", (sign_in, False))
routes.add("POST", "/notes", (add_note, True))
routes.add("GET", "/notes/{id}", (read_note, True))


def answer(address, method, path, token=None, body=None, key=""):
    if wait := limits.take(address):
        return 429, wait
    found = routes.find(method, path)
    if found.route is None:
        return (405, found.allowed) if found.allowed else (404, "no such page")
    handler, signed_in = found.route
    user = sessions.find(token) if token else None
    if signed_in and user is None:
        return 401, "sign in first"
    status, said = handler(user, found.params, body or {}, key)
    log.log("info", f"{method} {path}", status=status, user=user or "", token=token or "")
    return status, said


def ask(*request, **more):
    global now
    now += 1
    status, said = answer("10.0.0.1", *request, **more)
    seen.append(status)
    return said


seen = []
ask("GET", "/notes/1")
ask("POST", "/login", body={"name": "ann", "password": "coffee"})
ann = ask("POST", "/login", body={"name": "Ann", "password": "tea"})
bob = ask("POST", "/login", body={"name": "bob", "password": "milk"})
ask("POST", "/notes", token=ann, body={"text": ""}, key="a")
first = ask("POST", "/notes", token=ann, body={"text": "Buy bread"}, key="b")
second = ask("POST", "/notes", token=ann, body={"text": "Buy bread"}, key="b")  # the answer got lost, the browser asks again
ask("POST", "/notes", token=ann, body={"text": "Buy milk"}, key="b")
ask("POST", "/notes", token=bob, body={"text": "Mine"}, key="c")
text = ask("GET", "/notes/1", token=bob)
ask("DELETE", "/login")
ask("GET", "/nothing")
for guess in ("one", "two", "three", "four"):  # three tries at once, the right one was the first
    ask("POST", "/login", body={"name": "bob", "password": guess})
now += 1800
ask("GET", "/notes/1", token=bob)  # half an hour without a word: Bob is signed out
print("answers:", *seen)
crowd = [answer("10.0.0.2", "GET", "/notes/1")[0] for _ in range(5)]  # all at once
print("a crowd:", *crowd)
right = seen == [401, 401, 200, 200, 422, 201, 201, 409, 403, 200, 405, 404, 401, 401, 429, 429, 401] and crowd == [401, 401, 401, 429, 429]
right = right and (first, second, text, len(notes)) == ("1", "1", "Buy bread", 1)
if not right or log.last() != written or len(written) != 13 or ann in "".join(written):
    sys.exit("these blocks do not fit together")
