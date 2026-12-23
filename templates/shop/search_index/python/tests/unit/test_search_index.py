import pathlib
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2]))
from search_index import SearchIndex  # noqa: E402


class SearchIndexTest(unittest.TestCase):
    def setUp(self):
        self.s = SearchIndex()
        self.s.add(1, "Bread and butter")
        self.s.add(2, "Butter, bread, Butter!")
        self.s.add(3, "Ёжик нёс Яблоко (bread-crumbs)")

    def test_search_index_G1_every_word_of_the_query_is_in_what_is_found(self):
        self.assertEqual(self.s.find("and bread"), [1])
        self.assertEqual(self.s.find("bread and jam"), [])
        self.assertEqual(self.s.find("crumbs bread"), [3])

    def test_search_index_G1_the_last_word_may_be_unfinished(self):
        self.assertEqual(self.s.find("bread cr"), [3])
        self.assertEqual(self.s.find("brea and"), [])
        self.assertEqual(self.s.find("read"), [])
        self.s.add(4, "breadth")
        self.assertEqual(self.s.find("bread and"), [1])
        self.assertEqual(self.s.find("bread"), [1, 2, 3, 4])

    def test_search_index_G1_case_and_signs_around_the_words_do_not_count(self):
        self.assertEqual(self.s.find(" AND... "), [1])
        self.assertEqual(self.s.find("ёЖИК, яблоко"), [3])
        self.assertEqual(self.s.find("ЁЖ"), [3])

    def test_search_index_G1_a_query_without_words_finds_nothing(self):
        self.assertEqual(self.s.find(""), [])
        self.assertEqual(self.s.find(" ?! "), [])

    def test_search_index_G2_the_text_that_holds_the_words_more_often_comes_first(self):
        self.assertEqual(self.s.find("bread butter"), [2, 1])
        self.assertEqual(self.s.find("butter"), [2, 1])
        self.s.add(4, "bread bread bread")
        self.assertEqual(self.s.find("b"), [2, 4, 1, 3])

    def test_search_index_G2_among_equals_the_one_added_first(self):
        self.s.add(0, "bread")
        self.assertEqual(self.s.find("bread"), [1, 2, 3, 0])
        self.s.add(1, "bread")  # added anew
        self.assertEqual(self.s.find("bread"), [2, 3, 0, 1])

    def test_search_index_G3_a_text_that_was_removed_is_not_found(self):
        self.assertTrue(self.s.remove(2))
        self.assertFalse(self.s.remove(2))
        self.assertEqual(self.s.find("butter"), [1])

    def test_search_index_G3_a_text_that_was_replaced_is_found_by_its_new_words_only(self):
        self.s.add(1, "Tea")
        self.assertEqual(self.s.find("and"), [])
        self.assertEqual(self.s.find("tea"), [1])
        self.assertEqual(self.s.find("butter"), [2])


if __name__ == "__main__":
    unittest.main()
