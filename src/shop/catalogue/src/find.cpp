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
constexpr double kForm = 0.6;              // what another form of a word is worth when nodes are ordered
constexpr double kSaid = 0.9;              // and when only one sentence is compared with another
constexpr double kElse = 0.1;              // of what the other fields of a node say of a word: it decides between nodes that are alike
constexpr double kFar = 0.25;              // of the best node's score: what is below it was found by chance
// Words that say nothing of what somebody looks for: they find no node, and order those another word found ("sign in").
constexpr std::string_view kSmall =
    "a an the this that these those it its they them their and or not no of in on at to for from with without by as is are be all any each every some "
    "something nothing one when while if then so than like i me my we our us you your need want make have has do does can will would should please "
    "и а но или не ни в во на с со к ко по из за от до у о об для при без через после что чтобы как так это этот этого эта эту эти тот та то те все всё всех каждый "
    "мой мне нам "
    "нас мы я он она они его её их быть есть нет нужен нужна нужно нужны надо хочу можно нибудь если когда где который которая которое которые чем";

char32_t small(char32_t c) {
  if ((c >= 'A' && c <= 'Z') || (c >= 0x410 && c <= 0x42F)) return c + 0x20;
  if (c == 0x451 || c == 0x401) return 0x435;  // ё as е
  return c >= 0x400 && c <= 0x40F ? c + 0x50 : c;
}

bool letter(char32_t c) {
  return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || (c >= 0xC0 && !(c >= 0x2000 && c <= 0x2BFF) && c != 0xD7 && c != 0xF7);
}

// 1: the same word, less: another form of it, 0: another word.
double alike(std::u32string_view a, std::u32string_view b) {
  if (a == b) return 1;
  const auto shared = static_cast<std::size_t>(std::ranges::mismatch(a, b).in1 - a.begin());
  return shared >= kRoot && static_cast<double>(shared) >= kShared * static_cast<double>(std::max(a.size(), b.size())) ? kForm : 0;
}

bool says(const std::u32string& word) {
  static const auto small_words = [] {
    auto words = speech(kSmall);
    std::ranges::sort(words);
    return words;
  }();
  return !std::ranges::binary_search(small_words, word);
}

struct Field {
  double weight;
  Speech words;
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
  return {{8, speech(n.id)}, {5, speech(synonyms)}, {2, speech(n.purpose + " " + n.ru)}, {1, speech(texts)}};
}

}  // namespace

Speech speech(std::string_view text) {
  Speech out(1);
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

Speech gist(std::string_view text) {
  auto out = speech(text);
  std::erase_if(out, [](const auto& word) { return !says(word); });
  return out;
}

Result<const Node*> node_named(const Catalogue& c, const std::string& id) {
  if (const auto* n = c.find(id)) return n;
  if (const auto gone = std::ranges::find(c.withdrawn, id, &Withdrawn::id); gone != c.withdrawn.end()) {
    return fail("shop", fmt::format("version {} of {} was withdrawn: {}", gone->version, id, gone->why));
  }
  const auto like = find_words(c, id);
  return fail("shop", fmt::format("there is no node '{}'{}", id, like.empty() ? "" : fmt::format(" ({}?)", like.front()->id)));
}

bool same_word(std::u32string_view a, std::u32string_view b) { return !a.empty() && alike(a, b) > 0; }

Said said_in(const Speech& gist, const Speech& text) {
  Said out{.words = gist.size()};
  double all = 0;
  for (const auto& word : gist) {
    double best = 0;
    for (const auto& w : text) best = std::max(best, alike(word, w));
    if (best <= 0) continue;
    ++out.found;
    all += best < 1 ? kSaid : 1;
  }
  if (out.words > 0) out.share = all / static_cast<double>(out.words);
  return out;
}

std::vector<const Node*> find_words(const Catalogue& c, std::string_view words) {
  std::vector<const Node*> out;
  for (const auto& f : score_words(c, words)) out.push_back(f.node);
  return out;
}

std::vector<Found> score_words(const Catalogue& c, std::string_view words) {
  std::vector<Found> found;
  for (const auto& n : c.nodes) found.push_back({.node = &n});
  std::vector<std::vector<Field>> fields;
  for (const auto& n : c.nodes) fields.push_back(fields_of(n));
  std::vector<bool> named(c.nodes.size(), false);
  for (const auto& word : speech(words)) {
    const bool names = says(word);
    std::vector<double> best(c.nodes.size(), 0);
    for (std::size_t i = 0; i < fields.size(); ++i) {
      double all = 0;
      for (const auto& f : fields[i]) {
        double here = 0;
        for (const auto& w : f.words) here = std::max(here, f.weight * alike(word, w));
        best[i] = std::max(best[i], here);
        all += here;
      }
      best[i] += kElse * (all - best[i]);
    }
    // The fewer nodes have a word, the more it says.
    const auto have = std::max<std::ptrdiff_t>(1, std::ranges::count_if(best, [](double x) { return x > 0; }));
    const double weight = std::log(static_cast<double>(best.size() + 1) / static_cast<double>(have));
    for (std::size_t i = 0; i < best.size(); ++i) {
      found[i].score += best[i] * weight;
      if (names && best[i] > 0) named[i] = true;
    }
  }
  for (std::size_t i = 0; i < found.size(); ++i) {
    if (!named[i]) found[i].score = 0;
  }
  std::ranges::stable_sort(found, std::ranges::greater{}, &Found::score);
  const double least = found.empty() ? 0 : kFar * found.front().score;
  std::erase_if(found, [&](const Found& f) { return f.score <= 0 || f.score < least; });
  return found;
}

}  // namespace kk::shop
