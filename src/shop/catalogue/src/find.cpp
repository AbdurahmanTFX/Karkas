// Nodes by the words of people: small letters, endings left aside, English and Russian.
#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/shop/catalogue.hpp"

namespace kk::shop {

namespace {

constexpr std::size_t kRoot = 4;           // letters two forms of a word share at least
constexpr double kShared = 0.55;           // and this share of the longer one
constexpr double kForm = 0.6;              // what another form of a word is worth
constexpr double kFar = 0.25;              // of the best node's score: what is below it was found by chance
// Words that say nothing of what somebody looks for: they find no node, and order those another word found ("sign in").
constexpr std::string_view kSmall =
    "a an the this that these those it its they them their and or not no of in on at to for from with without by as is are be all any each every some "
    "something nothing one when while if then so than like i me my we our us you your need want make have has do does can will would should please "
    "и а но или не ни в во на с со к ко по из за от до у о об для при без что чтобы как так это этот этого эта эту эти тот та те все всё всех каждый мой мне нам "
    "нас мы я он она они его её их быть есть нет нужен нужна нужно нужны надо хочу можно нибудь если когда где который которая которое которые чем";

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
  for (const auto& x : n.bases) {
    synonyms += x.name + " ";
    texts += x.text + " " + x.ru + " ";
  }
  for (const auto& [id, text] : n.gives_ru) texts += text + " ";
  if (n.block) {
    for (const auto& i : n.block->invs) texts += i.text + " ";
  }
  return {{8, words_of(n.id)}, {5, words_of(synonyms)}, {2, words_of(n.purpose + " " + n.ru)}, {1, words_of(texts)}};
}

}  // namespace

Result<const Node*> node_named(const Catalogue& c, const std::string& id) {
  if (const auto* n = c.find(id)) return n;
  const auto like = find_words(c, id);
  return fail("shop", fmt::format("there is no node '{}'{}", id, like.empty() ? "" : fmt::format(" ({}?)", like.front()->id)));
}

std::vector<const Node*> find_words(const Catalogue& c, std::string_view words) {
  std::vector<std::pair<double, const Node*>> found;
  for (const auto& n : c.nodes) found.emplace_back(0, &n);
  std::vector<std::vector<Field>> fields;
  for (const auto& n : c.nodes) fields.push_back(fields_of(n));
  static const auto small = words_of(kSmall);
  std::vector<bool> named(c.nodes.size(), false);
  for (const auto& word : words_of(words)) {
    const bool names = std::ranges::find(small, word) == small.end();
    std::vector<double> best(c.nodes.size(), 0);
    for (std::size_t i = 0; i < fields.size(); ++i) {
      for (const auto& f : fields[i]) {
        for (const auto& w : f.words) best[i] = std::max(best[i], f.weight * alike(word, w));
      }
    }
    // The fewer nodes have a word, the more it says.
    const auto have = std::max<std::ptrdiff_t>(1, std::ranges::count_if(best, [](double x) { return x > 0; }));
    const double says = std::log(static_cast<double>(best.size() + 1) / static_cast<double>(have));
    for (std::size_t i = 0; i < best.size(); ++i) {
      found[i].first += best[i] * says;
      if (names && best[i] > 0) named[i] = true;
    }
  }
  for (std::size_t i = 0; i < found.size(); ++i) {
    if (!named[i]) found[i].first = 0;
  }
  std::ranges::stable_sort(found, std::ranges::greater{}, &std::pair<double, const Node*>::first);
  std::vector<const Node*> out;
  for (const auto& [score, n] : found) {
    if (score > 0 && score >= kFar * found.front().first) out.push_back(n);
  }
  return out;
}

}  // namespace kk::shop
