import pathlib
import sys
import tempfile
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2]))
from sessions import Sessions  # noqa: E402


class SessionsOnSqliteTest(unittest.TestCase):
    def setUp(self):
        self.now = 1000
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.path = pathlib.Path(folder.name) / "sessions.db"

    def opened(self):
        return Sessions(10, 100, lambda: self.now, path=str(self.path))

    def test_sessions_sqlite_a_restart_signs_nobody_out(self):
        ann, bob = self.opened().open("ann"), self.opened().open({"id": 7})
        self.now = 1009
        second = self.opened()
        self.assertEqual((second.find(ann), second.size()), ("ann", 2))
        self.now = 1010
        self.assertEqual((self.opened().find(ann), self.opened().find(bob)), ("ann", None))  # "ann" was used meanwhile

    def test_sessions_sqlite_the_file_does_not_show_the_tokens(self):
        token = self.opened().open("ann")
        text = b"".join(f.read_bytes() for f in self.path.parent.iterdir())
        self.assertIn(b"ann", text)
        self.assertNotIn(token.encode(), text)


if __name__ == "__main__":
    unittest.main()
