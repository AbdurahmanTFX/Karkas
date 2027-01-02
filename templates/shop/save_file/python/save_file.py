"""Saves a text so that a failure in the middle never costs the file that was there: it is written aside and put in place in one step.

Aside is <path>.tmp, the file before stays as <path>.bak.
"""
import contextlib
import os
import shutil


def save(path, text):
    """An OSError goes on, the file is as it was then."""
    path = os.fspath(path)
    aside = path + ".tmp"
    try:
        with open(aside, "w", encoding="utf-8", newline="") as file:
            file.write(text)
            file.flush()
            os.fsync(file.fileno())  # on the disk before it takes the place of the old one
        if os.path.exists(path):
            shutil.copyfile(path, path + ".bak")
        os.replace(aside, path)
    except BaseException:
        with contextlib.suppress(OSError):
            os.remove(aside)
        raise


def load(path, good=lambda text: True):
    """The text; of the copy when the file is gone, unreadable or `good` says no to it (false or an error); None when neither will do."""
    for name in (os.fspath(path), os.fspath(path) + ".bak"):
        with contextlib.suppress(Exception):  # unreadable, no UTF-8, or an error of `good`, which is a no
            with open(name, encoding="utf-8", newline="") as file:
                text = file.read()
            if good(text):
                return text
    return None
