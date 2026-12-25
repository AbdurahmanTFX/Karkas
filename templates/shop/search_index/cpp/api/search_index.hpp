#pragma once
// Finds the texts that hold every word of a query, the last word may be unfinished. In memory, no locks.
//
// Texts are UTF-8. A and a, Я and я are the same letter; of other alphabets than Latin and Cyrillic the case counts.
#include <map>
#include <string>
#include <vector>

namespace search_index {

using Id = std::string;  // put the type of your project here

class SearchIndex {
 public:
  void add(const Id& id, const std::string& text);  // in place of an older text of this id
  bool remove(const Id& id);
  std::vector<Id> find(const std::string& query) const;  // the best first

 private:
  std::map<std::string, std::map<int, int>> places_;  // word -> number of the text -> how often
  std::map<Id, int> numbers_;
  std::map<int, Id> ids_;
  int last_ = 0;
};

}  // namespace search_index
