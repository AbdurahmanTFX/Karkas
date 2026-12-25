import pathlib
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2]))
from object_pool import ObjectPool  # noqa: E402


class ObjectPoolTest(unittest.TestCase):
    def setUp(self):
        self.made = 0
        self.broken = False
        self.pool = ObjectPool(2, self.make, lambda object: object.clear())

    def make(self):
        if self.broken:
            raise OSError("no connection")
        self.made += 1
        return []

    def test_object_pool_G1_what_was_given_back_is_taken_again(self):
        first = self.pool.take()
        self.assertTrue(self.pool.give(first))
        self.assertIs(self.pool.take(), first)
        self.assertEqual(self.made, 1)

    def test_object_pool_G1_an_object_comes_as_new(self):
        object = self.pool.take()
        object.append("used")
        self.pool.give(object)
        self.assertEqual(self.pool.take(), [])

    def test_object_pool_G2_never_more_objects_than_the_limit(self):
        first, second = self.pool.take(), self.pool.take()
        self.assertIsNot(first, second)
        self.assertIsNone(self.pool.take())
        self.assertEqual(self.pool.size(), 2)
        self.pool.give(second)
        self.assertIs(self.pool.take(), second)
        none = ObjectPool(1, self.make, list.clear)
        self.broken = True
        with self.assertRaises(OSError):
            none.take()
        self.broken = False
        self.assertIsNotNone(none.take())  # one that could not be made does not count

    def test_object_pool_G3_an_object_given_back_twice_is_refused(self):
        object = self.pool.take()
        self.assertEqual([self.pool.give(object), self.pool.give(object)], [True, False])
        self.assertIsNot(self.pool.take(), self.pool.take())

    def test_object_pool_G3_an_object_of_somebody_else_is_refused(self):
        mine = ["mine"]
        self.pool.take()
        self.assertFalse(self.pool.give(mine))
        self.assertFalse(self.pool.give(None))
        self.assertEqual(mine, ["mine"])


if __name__ == "__main__":
    unittest.main()
