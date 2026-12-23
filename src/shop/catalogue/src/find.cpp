// Nodes by the words of people: small letters, endings left aside, English and Russian.
#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "kk/shop/catalogue.hpp"

namespace kk::shop {

namespace {

constexpr std::size_t kRoot = 4;           // letters two forms of a word share at least
constexpr double kShared = 0.55;           // and this share of the longer one
constexpr double kForm = 0.6;              // what another form of a word is worth

char32_t small(char32_t c) {
  if ((c >= 'A' && c <= 'Z') || (c >= 0x410 && c <= 0x42F)) return c + 0x20;
  if (c == 0x451 || c == 0x401) return 0x435;  // ё as е
  return c >= 0x400 && c <= 0x40F ? c + 0x50 : c;
}

bool letter(char32_t c) {
  return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || (c >= 0xC0 && !(c >= 0x2000 && c <= 0x2BFF) && c != 0xD7 && c != 0xF7);
}

std::vector<std::u32string> words_of(std::string_view text) {
  std::vector<std::u32string> out(1);
  for (std::size_t i = 0; i < text.size();) {
    const auto lead = static_cast<unsigned char>(text[i++]);
    char32_t c = lead < 0x80 ? lead : lead < 0xE0 ? lead & 0x1Fu : lead < 0xF0 ? lead & 0x0Fu : lead & 0x07u;
    for (; lead >= 0xC0 && i < text.size() && (static_cast<unsigned char>(text[i]) & 0xC0u) == 0x80u; ++i) c = c << 6u | (static_cast<unsigned char>(text[i]) & 0x3Fu);
    c = small(c);
    if (letter(c)) out.back() += c;
    else if (!out.back().empty()) out.emplace_back();
  }
  if (out.back().empty()) out.pop_back();
  return out;
}

// 1: the same word, less: another form of it, 0: another word.
double alike(const std::u32string& a, const std::u32string& b) {
  if (a == b) return 1;
  const auto shared = static_cast<std::size_t>(std::ranges::mismatch(a, b).in1 - a.begin());
  return shared >= kRoot && static_cast<double>(shared) >= kShared * static_cast<double>(std::max(a.size(), b.size())) ? kForm : 0;
}

struct Field {
  double weight;
  std::vector<std::u32string> words;
};

std::vector<Field> fields_of(const Node& n) {
  std::string synonyms, texts;
  for (const auto& w : n.find) synonyms += w + " ";
  for (const auto& [id, text] : n.gives_ru) texts += text + " ";
  if (n.block) {
    for (const auto& i : n.block->invs) texts += i.text + " ";
  }
  return {{8, words_of(n.id)}, {5, words_of(synonyms)}, {2, words_of(n.purpose + " " + n.ru)}, {1, words_of(texts)}};
}

}  // namespace

std::vector<const Node*> find_words(const Catalogue& c, std::string_view words) {
  const auto asked = words_of(words);
  std::vector<std::pair<double, const Node*>> found;
  for (const auto& n : c.nodes) {
    const auto fields = fields_of(n);
    double score = 0;
    for (const auto& word : asked) {
      double best = 0;
      for (const auto& f : fields) {
        for (const auto& w : f.words) best = std::max(best, f.weight * alike(word, w));
      }
      score += best;
    }
    if (score > 0) found.emplace_back(-score, &n);
  }
  std::ranges::stable_sort(found, {}, &std::pair<double, const Node*>::first);
  std::vector<const Node*> out;
  for (const auto& [score, n] : found) out.push_back(n);
  return out;
}

}  // namespace kk::shop
