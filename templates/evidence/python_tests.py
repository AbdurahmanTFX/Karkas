"""The tests of a Python project one at a time (docs/adr/0095).

list              prints their names, one a line: <file>::<class>::<method>, <file>::<function>
run <test> <out>  runs one and writes the lines it ran as lcov

pytest is used where it is installed. Without it the test files are loaded here: classes of unittest, plain test functions.
"""
import ast
import contextlib
import importlib.util
import io
import os
import sys
import threading
import traceback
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
    for name, thing in vars(module).items():
        if getattr(thing, "__module__", None) != module.__name__:
            continue
        if isinstance(thing, type) and issubclass(thing, unittest.TestCase):
            for method in unittest.defaultTestLoader.getTestCaseNames(thing):
                yield f"{path}::{name}::{method}", (lambda c=thing, m=method: run_case(c(m)))
        elif name.startswith("test") and callable(thing) and not isinstance(thing, type):
            yield f"{path}::{name}", (lambda f=thing: run_function(f))


def run_case(case):
    return unittest.TextTestRunner(stream=sys.stdout, verbosity=0).run(case).wasSuccessful()


def run_function(function):
    try:
        function()
        return True
    except Exception:
        traceback.print_exc(file=sys.stdout)
        return False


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
    except Exception:
        traceback.print_exc(file=sys.stdout)
        passed = False
    finally:
        lines.stop()
    lines.write(out)
    return 0 if passed else 1


def names():
    if has("pytest"):
        code, found = by_pytest("--collect-only", "-q")
        if code not in (0, 5):  # 5: there are none
            return code
        print("\n".join(found))
        return 0
    for path in test_files():
        print("\n".join(name for name, _ in cases(path, load(path))))
    return 0


if __name__ == "__main__":
    sys.path[0] = ROOT  # as python -m pytest does it, not the folder of this file
    sys.exit(run(sys.argv[2], sys.argv[3]) if sys.argv[1] == "run" else names())
