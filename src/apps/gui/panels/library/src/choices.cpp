#include "choices.hpp"

#include <algorithm>

#include "kk/base/text.hpp"

namespace kk::gui {

namespace {

using Ids = std::vector<std::string>;

std::string first_in(const Ids& wanted, const Ids& have) {
  const auto it = std::ranges::find_if(wanted, [&](const auto& l) { return std::ranges::contains(have, l); });
  return it == wanted.end() ? "" : *it;
}

}  // namespace

bool takes_language(const ShopInfo& project, const std::string& language) { return project.open || std::ranges::contains(project.languages, language); }

std::string language_to_show(const ShopInfo& project, const Languages& have, const std::vector<std::string>& wished) {
  for (const auto& found : {first_in(wished, have.own), first_in(project.languages, have.whole), first_in(project.languages, have.own)}) {
    if (!found.empty()) return found;
  }
  const auto& any = have.whole.empty() ? have.own : have.whole;
  return any.empty() ? "" : std::ranges::contains(any, "python") ? "python" : any.front();
}

std::vector<std::string> languages_to_offer(const ShopInfo& project, std::vector<std::string> have, const std::string& shown) {
  if (std::ranges::none_of(have, [&](const auto& l) { return takes_language(project, l); })) return have;
  std::erase_if(have, [&](const auto& l) { return l != shown && !takes_language(project, l); });
  return have;
}

std::string language_to_take(const ShopInfo& project, const std::string& shown) {
  if (shown.empty()) return project.open ? "python" : "";  // an open project has to be told one, also for a card without code
  return takes_language(project, shown) ? shown : "";
}

std::string variant_to_show(const shop::Node& n, const std::string& language, const std::vector<std::string>& bases) {
  const auto variants = n.variants();
  const auto it = std::ranges::find_if(bases, [&](const auto& b) { return std::ranges::contains(variants, language + "." + b); });
  return it == bases.end() ? language : language + "." + *it;
}

std::vector<std::string> with_base(const shop::Node& n, std::vector<std::string> bases, const std::string& base) {
  if (std::ranges::contains(bases, base)) return bases;
  if (n.block && n.takes.empty()) bases.clear();
  bases.push_back(base);
  return bases;
}

std::optional<AsTaken> as_taken(const ShopInfo& project, const shop::Node& n, const std::vector<const shop::Node*>& all) {
  AsTaken out;
  std::vector<std::string> languages;
  for (const auto* x : all) {
    const auto at = project.taken.find(x->id);
    if (at == project.taken.end()) {
      if (!n.block || x == &n) return std::nullopt;
      out.whole = false;
      continue;
    }
    if (x == &n) out.block = at->second.block;
    if (n.block ? x == &n : !std::ranges::contains(languages, at->second.language)) languages.push_back(at->second.language);
    if (!at->second.base.empty() && !std::ranges::contains(out.bases, at->second.base)) out.bases.push_back(at->second.base);
  }
  if (languages.size() == 1) out.language = languages.front();
  std::ranges::sort(out.bases);
  return out;
}

std::optional<Waiting> waiting_for(const std::vector<project::Change>& changes, const std::string& node) {
  for (const auto& c : changes) {
    if (c.status.value != "pending") continue;
    for (const auto& line : c.diff) {
      const auto words = base::split_ws(line.text);
      if (line.op != '+' || words.size() < 2 || words[0] != "origin") continue;
      project::Block b;
      b.origin.value = line.text.substr(line.text.find(words[1]));
      if (const auto from = b.from_shop(); from && from->node == node) return Waiting{&c, *from};
    }
  }
  return std::nullopt;
}

}  // namespace kk::gui
