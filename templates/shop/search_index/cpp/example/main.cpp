// Three notes in two languages and a query that grows letter by letter.
#include <cstdio>
#include <string>

#include "search_index.hpp"

int main() {
  search_index::SearchIndex<int> notes;
  notes.add(1, "Bread, butter; and more BUTTER");
  notes.add(2, "Butter the bread, add cheese");
  notes.add(3, "Купить ёлку и гирлянду");
  const auto show = [&notes](const std::string& query) {
    std::printf("'%s':", query.c_str());
    for (const int id : notes.find(query)) std::printf(" note %d", id);
    std::puts("");
  };
  for (const char* query : {"b", "butter", "butter bre", "butter jam", "ЁЛ"}) show(query);
  notes.add(2, "Boil an egg");
  std::puts("note 2 changed");
  show("cheese");
  show("egg");
  notes.remove(1);
  std::puts("note 1 went");
  show("butter");
}
