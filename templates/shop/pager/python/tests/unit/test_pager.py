import pathlib
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2]))
from pager import page  # noqa: E402


def pages(items, after=None, size=3):
    return page([{"id": id} for id in items], lambda item: item["id"], after, size)


def ids(p):
    return "".join(item["id"] for item in p.items)


class PagerTest(unittest.TestCase):
    def test_pager_G1_page_after_page_brings_every_item_once(self):
        got, after = [], None
        while not got or after is not None:
            p = pages("abcdefg", after)
            got.append(ids(p))
            after = p.next
        self.assertEqual(got, ["abc", "def", "g"])

    def test_pager_G1_the_last_page_says_that_it_is_the_last(self):
        self.assertEqual(pages("abcd").next, "c")
        self.assertIsNone(pages("abc").next)
        self.assertEqual(pages(""), ([], None))
        self.assertEqual(pages("abc", "c"), ([], None))

    def test_pager_G2_an_item_that_comes_or_goes_earlier_moves_nothing(self):
        first = pages("bcdefg")
        self.assertEqual(ids(first), "bcd")
        self.assertEqual(ids(pages("abcdefg", first.next)), "efg")
        self.assertEqual(ids(pages("defg", first.next)), "efg")

    def test_pager_G2_the_item_a_page_ended_with_may_be_gone(self):
        self.assertEqual(ids(pages("abcefg", "d")), "efg")

    def test_pager_G3_a_page_never_holds_more_than_the_limit(self):
        many = list(range(300))
        sizes = [len(page(many, lambda n: n, size=size).items) for size in (100000, 100, 99, 0, -5)]
        self.assertEqual(sizes, [100, 100, 99, 1, 1])
        self.assertEqual(len(page(many, lambda n: n).items), 20)


if __name__ == "__main__":
    unittest.main()
