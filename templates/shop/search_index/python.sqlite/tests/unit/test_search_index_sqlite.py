import pathlib
import sys
import tempfile
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2]))
from search_index import SearchIndex  # noqa: E402


class SearchIndexOnSqliteTest(unittest.TestCase):
    def test_search_index_sqlite_the_index_is_there_after_a_restart(self):
        with tempfile.TemporaryDirectory() as folder:
            path = str(pathlib.Path(folder) / "index.db")
            first = SearchIndex(path)
            first.add("tea.txt", "Green tea")
            first.add(7, "Tea, tea and tea")
            first.add("old", "Tea")
            first.close()
            second = SearchIndex(path)
            self.assertEqual(second.find("te"), [7, "tea.txt", "old"])
            self.assertTrue(second.remove("old"))
            second.add("tea.txt", "Coffee")
            self.assertEqual((second.find("tea"), second.find("coffee")), ([7], ["tea.txt"]))
            second.close()


if __name__ == "__main__":
    unittest.main()
