#include "search_index.hpp"

#include <algorithm>
#include <optional>
#include <utility>

namespace search_index {

namespace {

// The words of a text in small letters. Every byte of a letter outside ASCII belongs to a word.
std::vector<std::string> words(const std::string& text) {
  std::vector<std::string> out(1);
  for (std::size_t i = 0; i < text.size(); ++i) {
    const auto c = static_cast<unsigned char>(text[i]);
    const auto next = i + 1 < text.size() ? static_cast<unsigned char>(text[i + 1]) : 0u;
    if (c >= 'A' && c <= 'Z') {
      out.back() += static_cast<char>(c + 32);
    } else if (c == 0xD0 && next >= 0x90 && next <= 0x9F) {  // А-П
      out.back() += {static_cast<char>(0xD0), static_cast<char>(next + 0x20)};
      ++i;
    } else if (c == 0xD0 && next >= 0xA0 && next <= 0xAF) {  // Р-Я
      out.back() += {static_cast<char>(0xD1), static_cast<char>(next - 0x20)};
      ++i;
    } else if (c == 0xD0 && next >= 0x80 && next <= 0x8F) {  // Ѐ-Џ, Ё among them
      out.back() += {static_cast<char>(0xD1), static_cast<char>(next + 0x10)};
      ++i;
    } else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c >= 0x80) {
      out.back() += static_cast<char>(c);
    } else if (!out.back().empty()) {
      out.emplace_back();
    }
  }
  if (out.back().empty()) out.pop_back();
  return out;
}

}  // namespace

void SearchIndex::add(const Id& id, const std::string& text) {
  remove(id);
  numbers_[id] = ++last_;
  ids_[last_] = id;
  for (const auto& word : words(text)) ++places_[word][last_];
}

bool SearchIndex::remove(const Id& id) {
  const auto it = numbers_.find(id);
  if (it == numbers_.end()) return false;
  const int number = it->second;
  std::erase_if(places_, [&](auto& entry) { return entry.second.erase(number) > 0 && entry.second.empty(); });
  ids_.erase(number);
  numbers_.erase(it);
  return true;
}

std::vector<Id> SearchIndex::find(const std::string& query) const {
  const auto asked = words(query);
  std::optional<std::map<int, int>> found;  // text -> how often it holds the words so far
  for (std::size_t i = 0; i < asked.size(); ++i) {
    std::map<int, int> here;
    for (auto it = places_.lower_bound(asked[i]); it != places_.end() && it->first.starts_with(asked[i]); ++it) {
      if (it->first != asked[i] && i + 1 < asked.size()) break;  // only the last word may be unfinished
      for (const auto& [number, times] : it->second) {
        if (!found || found->contains(number)) here[number] += times;
      }
    }
    if (found) {
      for (auto& [number, times] : here) times += found->at(number);
    }
    found = std::move(here);
  }
  if (!found) return {};
  std::vector<std::pair<int, int>> order;
  for (const auto& [number, times] : *found) order.emplace_back(-times, number);
  std::sort(order.begin(), order.end());
  std::vector<Id> out;
  for (const auto& [times, number] : order) out.push_back(ids_.at(number));
  return out;
}

}  // namespace search_index
