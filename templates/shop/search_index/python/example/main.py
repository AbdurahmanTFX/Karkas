"""Three notes in two languages and a query that grows letter by letter."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
from search_index import SearchIndex  # noqa: E402

notes = SearchIndex()
notes.add("shopping", "Bread, butter; and more BUTTER")
notes.add("recipe", "Butter the bread, add cheese")
notes.add("ёлка", "Купить ёлку и гирлянду")
for query in ("b", "butter", "butter bre", "butter jam", "ЁЛ"):
    print(f"{query!r}: {notes.find(query)}")
notes.add("recipe", "Boil an egg")
print("after the recipe changed 'cheese':", notes.find("cheese"), " 'egg':", notes.find("egg"))
notes.remove("shopping")
print("after shopping went 'butter':", notes.find("butter"))
