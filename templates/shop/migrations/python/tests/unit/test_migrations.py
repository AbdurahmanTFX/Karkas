import pathlib
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2]))
from migrations import Migrations  # noqa: E402


class MigrationsTest(unittest.TestCase):
    def setUp(self):
        self.saved = []
        self.broken = False
        self.all = Migrations([lambda data: data + ["a"], self.second, lambda data: data + ["c"]])

    def second(self, data):
        data.append("b")
        if self.broken:
            raise KeyError("name")
        return data

    def run_from(self, version, data):
        return self.all.run(version, data, lambda v, d: self.saved.append((v, list(d))))

    def test_migrations_G1_every_step_from_the_version_of_the_data_on_runs_once(self):
        self.assertEqual(self.run_from(0, []), ["a", "b", "c"])
        self.assertEqual(self.run_from(1, ["x"]), ["x", "b", "c"])

    def test_migrations_G1_data_of_today_is_left_alone(self):
        self.assertEqual(self.run_from(3, ["x"]), ["x"])
        self.assertEqual((self.saved, self.all.today()), ([], 3))

    def test_migrations_G1_every_version_on_the_way_is_saved(self):
        self.run_from(0, [])
        self.assertEqual(self.saved, [(1, ["a"]), (2, ["a", "b"]), (3, ["a", "b", "c"])])

    def test_migrations_G2_a_step_that_fails_leaves_the_last_good_version(self):
        self.broken = True
        with self.assertRaises(KeyError):
            self.run_from(0, [])
        self.assertEqual(self.saved, [(1, ["a"])])
        mine = ["x"]
        with self.assertRaises(KeyError):
            self.run_from(1, mine)
        self.assertEqual(mine, ["x"])  # not half changed
        self.broken = False
        self.assertEqual(self.run_from(*self.saved[0]), ["a", "b", "c"])

    def test_migrations_G3_data_of_a_newer_program_is_refused(self):
        for version in (4, -1):
            with self.assertRaises(ValueError):
                self.run_from(version, ["x"])
        self.assertEqual(self.saved, [])


if __name__ == "__main__":
    unittest.main()
