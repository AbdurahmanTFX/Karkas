#pragma once
// Finds the texts that hold every word of a query, the last word may be unfinished. In memory, no locks.
//
// Texts are UTF-8. A and a, Я and я are the same letter; of other alphabets than Latin and Cyrillic the case counts.
#include <map>
#include <string>
#include <vector>

namespace search_index {

// The words of the texts, each text known by its number; SearchIndex puts the ids to them.
class Words {
 public:
  void add(int number, const std::string& text);
  void remove(int number);
  std::vector<int> find(const std::string& query) const;  // the best first, among equals the smaller number

 private:
  std::map<std::string, std::map<int, int>> places_;  // word -> number of the text -> how often
};

// Id: any type that can be copied and has `<`.
template <class Id>
class SearchIndex {
 public:
  // In place of an older text of this id.
  void add(const Id& id, const std::string& text) {
    remove(id);
    numbers_[id] = ++last_;
    ids_.emplace(last_, id);
    words_.add(last_, text);
  }

  bool remove(const Id& id) {
    const auto it = numbers_.find(id);
    if (it == numbers_.end()) return false;
    words_.remove(it->second);
    ids_.erase(it->second);
    numbers_.erase(it);
    return true;
  }

  // The best first.
  std::vector<Id> find(const std::string& query) const {
    std::vector<Id> out;
    for (const int number : words_.find(query)) out.push_back(ids_.at(number));
    return out;
  }

 private:
  Words words_;
  std::map<Id, int> numbers_;
  std::map<int, Id> ids_;
  int last_ = 0;
};

}  // namespace search_index
