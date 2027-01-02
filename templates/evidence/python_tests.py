"""The tests of a Python project one at a time (docs/adr/0095).

list              prints their names, one a line: <file>::<class>::<method>, <file>::<function>
run <test> <out>  runs one and writes the lines it ran as lcov
all [args]        runs them all without pytest and says what failed in its words (docs/adr/0099); the args are those of pytest:
                  the files and folders among them say which tests are meant

pytest is used where it is installed. Without it the test files are loaded here: classes of unittest, plain test functions and
the methods of plain test classes.
"""
import ast
import contextlib
import importlib.util
import inspect
import io
import os
import sys
import threading
import time
import traceback
import types
import unittest

ROOT = os.path.realpath(os.getcwd())
SKIP = {".git", ".karkas", ".venv", "venv", "env", "node_modules", "__pycache__", "site-packages", "build", "dist"}


def has(module):
    return importlib.util.find_spec(module) is not None


# --- which tests there are ---------------------------------------------------------------------------------------


class Items:
    """A plugin of pytest that keeps what it found."""

    names = []

    def pytest_collection_modifyitems(self, items):
        self.names = [i.nodeid for i in items]


def by_pytest(*args):
    import pytest

    plugin = Items()
    options = ["-p", "no:cacheprovider"] + (["--no-cov"] if has("pytest_cov") else [])
    said = io.StringIO()  # the names alone are what `list` prints
    with contextlib.redirect_stdout(said):
        code = int(pytest.main([*options, *args], plugins=[plugin]))
    if code != 0:
        print(said.getvalue())
    return code, plugin.names


def test_files():
    for folder, inner, names in os.walk(ROOT):
        inner[:] = sorted(d for d in inner if d not in SKIP and not d.startswith("."))
        for name in sorted(names):
            if name.endswith(".py") and (name.startswith("test_") or name.endswith("_test.py")):
                yield os.path.relpath(os.path.join(folder, name), ROOT).replace(os.sep, "/")


def load(path):
    full = os.path.join(ROOT, path)
    if os.path.dirname(full) not in sys.path:
        sys.path.insert(0, os.path.dirname(full))
    name = os.path.splitext(os.path.basename(path))[0]
    if name in sys.modules:  # two files of one name in two folders
        name = os.path.splitext(path)[0].replace("/", "_")
    spec = importlib.util.spec_from_file_location(name, full)
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


def cases(path, module):
    """(name, what runs it) for each test of a file."""
    return cases_of(path, module, module.__name__)


def cases_of(path, owner, module):
    for name, thing in list(vars(owner).items()):
        if getattr(thing, "__module__", None) != module:
            continue
        if isinstance(thing, type) and issubclass(thing, unittest.TestCase):
            for method in unittest.defaultTestLoader.getTestCaseNames(thing):
                yield f"{path}::{name}::{method}", (lambda c=thing, m=method: run_case(c(m)))
        elif isinstance(thing, type) and name.startswith("Test") and "__init__" not in vars(thing):
            for method in sorted(m for m in dir(thing) if m.startswith("test") and callable(getattr(thing, m))):
                yield f"{path}::{name}::{method}", (lambda c=thing, m=method: run_method(c, m))
            inner = {n: t for n, t in vars(thing).items() if isinstance(t, type)}
            yield from cases_of(f"{path}::{name}", types.SimpleNamespace(**inner), module)
        elif name.startswith("test") and callable(thing) and not isinstance(thing, type):
            yield f"{path}::{name}", (lambda f=thing: run_plain(f))


class NeedsPytest(Exception):
    """A test that takes something pytest hands it."""


class Skipped(Exception):
    """A test that says it is to be left out."""


def run_case(case):
    # In a suite: that is what calls setUpClass and setUpModule.
    result = unittest.TextTestRunner(stream=sys.stdout, verbosity=0).run(unittest.TestSuite([case]))
    # Not when a subTest of it is left out: the others ran.
    if result.wasSuccessful() and result.skipped and (not result.testsRun or any(left is case for left, _ in result.skipped)):
        raise Skipped
    return result.wasSuccessful()


def hook(owner, called, *args):
    """What pytest calls around a test, where there is such a function."""
    function = getattr(owner, called, None)
    if callable(function):
        function(*args[: len(inspect.signature(function).parameters)])


def run_plain(function):
    """With what pytest calls around a function of a module."""
    module = sys.modules[function.__module__]

    def body():
        hook(module, "setup_module", module)
        try:
            hook(module, "setup_function", function)
            try:
                return function()
            finally:
                hook(module, "teardown_function", function)
        finally:
            hook(module, "teardown_module", module)

    takes_nothing(function)
    return run_function(body)


def takes_nothing(function):
    wanted = [p.name for p in inspect.signature(function).parameters.values() if p.default is p.empty and p.kind not in (p.VAR_POSITIONAL, p.VAR_KEYWORD)]
    if wanted:
        raise NeedsPytest(", ".join(wanted))


def run_function(function):
    try:
        got = function()
        if inspect.iscoroutine(got) or inspect.isgenerator(got) or inspect.isasyncgen(got):  # nothing of it has run
            if inspect.iscoroutine(got):
                got.close()
            raise NeedsPytest("it is async or a generator")
        return True
    except NeedsPytest:
        raise
    except unittest.SkipTest:
        raise Skipped from None
    except (Exception, SystemExit):
        traceback.print_exc(file=sys.stdout)
        return False


def run_method(cls, name):
    """With what pytest calls around the method of a plain class."""

    module = sys.modules[cls.__module__]

    def body():
        hook(module, "setup_module", module)
        hook(cls, "setup_class")
        try:
            one = cls()
            hook(one, "setup_method", getattr(one, name))
            try:
                return getattr(one, name)()
            finally:
                hook(one, "teardown_method", getattr(one, name))
        finally:
            hook(cls, "teardown_class")
            hook(module, "teardown_module", module)

    wanted = [p for p in list(inspect.signature(getattr(cls, name)).parameters)[1:]]
    if wanted:
        raise NeedsPytest(", ".join(wanted))
    return run_function(body)


# --- which lines one of them runs --------------------------------------------------------------------------------


class Lines:
    def __init__(self):
        self.ran = {}  # file from the root -> lines
        self.called = {}  # file -> first lines of functions
        self.known = {}  # name of a file as the code has it -> file from the root, None: not of the project

    def file(self, name):
        if name not in self.known:
            rel = os.path.relpath(os.path.realpath(name), ROOT).replace(os.sep, "/") if os.path.exists(name) else ".."
            ours = not rel.startswith("..") and not os.path.isabs(rel) and not SKIP.intersection(rel.split("/"))
            self.known[name] = rel if ours else None
        return self.known[name]

    def trace(self, frame, event, _):
        file = self.file(frame.f_code.co_filename)
        if file is None:
            return None
        self.called.setdefault(file, set()).add(frame.f_code.co_firstlineno)
        lines = self.ran.setdefault(file, set())

        def inside(frame, event, _):
            if event == "line":
                lines.add(frame.f_lineno)
            return inside

        return inside

    def start(self):
        threading.settrace(self.trace)
        sys.settrace(self.trace)

    @staticmethod
    def stop():
        sys.settrace(None)
        threading.settrace(None)

    def write(self, out):
        with open(out, "w", encoding="utf-8") as to:
            for file, lines in sorted(self.ran.items()):
                to.write(f"SF:{file}\n")
                for line, first, name in functions(os.path.join(ROOT, file)):
                    called = self.called.get(file, set())
                    to.write(f"FN:{line},{name}\nFNDA:{int(line in called or first in called)},{name}\n")
                to.writelines(f"DA:{n},1\n" for n in sorted(lines) if n)  # 0: an empty file
                to.write("end_of_record\n")


def functions(path):
    """(line of def, first line with the decorators, name) of every function of a file."""
    try:
        with open(path, "rb") as text:
            tree = ast.parse(text.read())
    except (OSError, SyntaxError, ValueError):
        return
    open_ = [(tree, "")]
    while open_:
        node, prefix = open_.pop()
        for child in ast.iter_child_nodes(node):
            name = prefix
            if isinstance(child, (ast.FunctionDef, ast.AsyncFunctionDef, ast.ClassDef)):
                name = prefix + child.name + "."
                if not isinstance(child, ast.ClassDef):
                    yield child.lineno, min([child.lineno] + [d.lineno for d in child.decorator_list]), name[:-1]
            open_.append((child, name))


def run(test, out):
    lines = Lines()
    lines.start()
    try:
        if has("pytest"):
            passed = by_pytest("-q", test)[0] == 0
        else:
            path = test.split("::")[0]
            passed = dict(cases(path, load(path)))[test]()
    except Skipped:
        passed = True
    except Exception:
        traceback.print_exc(file=sys.stdout)
        passed = False
    finally:
        lines.stop()
    lines.write(out)
    return 0 if passed else 1


# --- all of them without pytest ----------------------------------------------------------------------------------


def meant(args):
    """The files and folders among the words given to pytest, as (path from the root, the test in it or "")."""
    out = []
    for arg in args:
        path, _, test = arg.partition("::")
        if not arg.startswith("-") and os.path.exists(os.path.join(ROOT, path)):
            out.append((os.path.relpath(os.path.join(ROOT, path), ROOT).replace(os.sep, "/"), test))
    return out


def asked_for(name, args):
    file, _, test = name.partition("::")
    return not args or any((p in (".", file) or file.startswith(p + "/")) and (not t or test == t or test.startswith(t + "::")) for p, t in args)


def why(said):
    """The line an exception ends with; for an assert without words the assert itself."""
    lines = said.rpartition("Traceback (most recent call last):")[2].splitlines()
    source = ""
    for line in lines[1:]:
        if line.startswith(" "):
            if line.strip(" ~^") and not line.startswith("  File "):
                source = line.strip()
            continue
        return (source if line.strip() == "AssertionError" else line.strip())[:200]
    return ""


def run_all(args):
    sys.dont_write_bytecode = True  # Python knows a compiled file by the second and the size of its source: a small repair is neither
    args = meant(args)
    passed, skipped, failed, left_out, begun = 0, 0, [], [], time.perf_counter()
    for path in test_files():
        if args and not any(p in (".", path) or path.startswith(p + "/") for p, _ in args):
            continue
        said = io.StringIO()
        try:
            with contextlib.redirect_stdout(said), contextlib.redirect_stderr(said):
                found = [(name, run) for name, run in cases(path, load(path)) if asked_for(name, args)]
        except unittest.SkipTest:
            skipped += 1
            continue
        except (Exception, SystemExit) as e:
            if isinstance(e, ModuleNotFoundError) and (e.name or "").split(".")[0] in ("pytest", "_pytest"):
                left_out.append(f"{path} - needs pytest")
                continue
            print(f"--- {path}\n{said.getvalue()}{traceback.format_exc()}")
            failed.append(f"ERROR {path} - {type(e).__name__}: {e}")
            continue
        for name, run in found:
            said = io.StringIO()
            try:
                with contextlib.redirect_stdout(said), contextlib.redirect_stderr(said):
                    fine = run()
            except NeedsPytest as e:
                left_out.append(f"{name} - needs pytest ({e})")
                continue
            except Skipped:
                skipped += 1
                continue
            finally:
                os.chdir(ROOT)  # a test may have gone elsewhere
            if fine:
                passed += 1
                continue
            print(f"--- {name}\n{said.getvalue()}")
            failed.append(f"FAILED {name} - {why(said.getvalue())}")
    print()  # what a program of the tests wrote last may have no end of line
    for line in failed + [f"ERROR {x}" for x in left_out]:
        print(line)
    counted = [(passed, "passed"), (len(failed), "failed"), (len(left_out), "not run"), (skipped, "skipped")]
    print((", ".join(f"{n} {word}" for n, word in counted if n) or "no tests ran") + f" in {time.perf_counter() - begun:.2f}s")
    return 1 if failed or left_out else 0 if passed or skipped else 5  # as pytest: 5 when there are none


def names():
    if has("pytest"):
        code, found = by_pytest("--collect-only", "-q")
        if code not in (0, 5):  # 5: there are none
            return code
        print("\n".join(found))
        return 0
    for path in test_files():
        with contextlib.suppress(unittest.SkipTest):
            print("\n".join(name for name, _ in cases(path, load(path))))
    return 0


if __name__ == "__main__":
    sys.path[0] = ROOT  # as python -m pytest does it, not the folder of this file
    if sys.argv[1] == "all":
        sys.exit(run_all(sys.argv[2:]))
    sys.exit(run(sys.argv[2], sys.argv[3]) if sys.argv[1] == "run" else names())
