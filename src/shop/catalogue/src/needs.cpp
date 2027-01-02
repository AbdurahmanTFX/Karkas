// What the code of a node needs from outside, and whether its card says so (docs/adr/0125).
#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kk/analysis/code_analyzer.hpp"
#include "kk/base/text.hpp"
#include "kk/project/project_files.hpp"
#include "kk/shop/catalogue.hpp"
#include "own_modules.hpp"

namespace kk::shop {

namespace fs = std::filesystem;

namespace {

// "GNU Lesser General Public License v3" and "LGPL-3.0-only" become words that can be compared.
std::string plain(std::string_view text) {
  std::string out;
  for (const char c : base::to_lower(std::string(text))) {
    if (c >= 'a' && c <= 'z') out += static_cast<char>(c - 'a' + 'A');
    if (c >= '0' && c <= '9') out += c;
  }
  return out;
}

// What says nothing of the licence itself: "The ... License, Version 2.0 or later".
bool says_nothing(std::string l) {
  constexpr std::array<std::string_view, 29> kFiller{"MODERNVARIANT", "ATTRIBUTION", "SIMPLIFIED", "FOUNDATION", "DEDICATION", "SHORTENED", "UNIVERSAL", "MODIFIED", "SOFTWARE", "REVISED",
                                                     "LICENSE",       "LICENCE",     "VERSION",    "CLAUSE",     "PATENT",     "VIEWS",     "STYLE",     "CLEAR",    "LATER",    "LBNL",
                                                     "ONLY",          "ZERO",        "THE",        "NEW",        "ANY",        "OLD",       "DFS",       "UC",       "V"};
  for (const auto w : kFiller) l = base::replace_all(l, std::string(w), " ");
  return std::ranges::all_of(l, [](char ch) { return ch == ' ' || (ch >= '0' && ch <= '9'); });
}

// Of one name; nothing: it is none.
std::optional<Sharing> sharing_of_one(std::string_view licence) {
  const auto l = plain(licence);
  if (says_nothing(l)) return std::nullopt;
  const auto has = [&](std::string_view w) { return base::contains(l, w); };
  if (has("AGPL") || has("AFFERO")) return Sharing::Whole;
  if (has("LGPL") || has("LESSERGENERAL") || has("LIBRARYGENERAL") || l.starts_with("MPL") || has("MOZILLAPUBLIC") || l.starts_with("EPL") || has("ECLIPSEPUBLIC") || l.starts_with("CDDL")) return Sharing::Files;
  if (has("GPL") || has("GENERALPUBLIC") || l.starts_with("EUPL") || has("EUROPEANUNIONPUBLIC") || l.starts_with("OSL") || l.starts_with("SSPL") || has("SERVERSIDEPUBLIC")) return Sharing::Whole;
  if (l == "BSL10") return Sharing::Free;  // Boost; "BSL 1.1" is the Business Source License
  constexpr std::array<std::string_view, 26> kFree{"MIT",     "APACHE",  "BSD",  "ISC", "ZLIB", "UNLICENSE",  "CC0",      "BOOST",        "PSFL", "PSF", "PYTHON", "LIBPNG", "CURL",
                                                   "OPENSSL", "UNICODE", "HPND", "FTL", "NCSA", "POSTGRESQL", "BLESSING", "PUBLICDOMAIN", "X11",  "ICU", "WTFPL",  "EXPAT",  "TCL"};
  // The whole name has to be understood: "MIT-NC" is not MIT.
  const bool free = std::ranges::any_of(kFree, [&](std::string_view f) {
    const auto at = l.find(f);
    return at != std::string::npos && says_nothing(l.substr(0, at) + " " + l.substr(at + f.size()));
  });
  return free ? Sharing::Free : Sharing::Unknown;
}

// "(MIT OR Apache-2.0) AND GPL-3.0-only", and what people write in its place: "MIT/X11", "BSD (3-clause)", "Apache License, Version 2.0".
class LicenceReader {
 public:
  explicit LicenceReader(std::string_view text) {
    const auto word_at = [&](std::size_t i) { return i < text.size() && (std::isalnum(static_cast<unsigned char>(text[i])) != 0 || text[i] == '.' || text[i] == '-'); };
    for (std::size_t i = 0; i < text.size();) {
      if (word_at(i)) {
        const auto from = i;
        while (word_at(i)) ++i;
        tokens_.push_back(base::to_lower(std::string(text.substr(from, i - from))));
        continue;
      }
      const char ch = text[i];
      if (ch == '(' || ch == ')') tokens_.emplace_back(1, ch);
      // "GPL-2.0+" is a version and later ones, "MIT + GPL" two licences. Where nobody says "or", both hold.
      else if (base::contains(",;&/", std::string(1, ch)) || (ch == '+' && (word_at(i + 1) || i == 0 || !word_at(i - 1)))) tokens_.emplace_back("and");
      ++i;
    }
  }
  Sharing read() {
    const auto all = either();
    return at_ == tokens_.size() && whole_ ? all.value_or(Sharing::Unknown) : Sharing::Unknown;
  }

 private:
  // Whoever takes it chooses the free one.
  std::optional<Sharing> either() {
    auto best = both();
    while (next("or")) {
      if (const auto other = both()) best = best ? std::min(*best, *other) : *other;
    }
    return best;
  }
  std::optional<Sharing> both() {
    std::optional<Sharing> worst;
    while (at_ < tokens_.size() && tokens_[at_] != "or" && tokens_[at_] != ")") {
      if (next("and")) continue;
      if (const auto other = one()) worst = worst ? std::max(*worst, *other) : *other;
    }
    return worst;
  }
  std::optional<Sharing> one() {
    if (next("(")) {
      const auto inside = either();
      whole_ = next(")") && whole_;
      return inside;
    }
    if (next("with")) return base::contains(words(), "exception") ? std::nullopt : std::optional(Sharing::Unknown);  // one takes nothing away, "Commons Clause" does
    return sharing_of_one(words());
  }
  std::string words() {
    std::string out;
    for (; at_ < tokens_.size() && !std::ranges::contains(std::array<std::string_view, 5>{"or", "and", "with", "(", ")"}, tokens_[at_]); ++at_) out += tokens_[at_] + " ";
    return out;
  }
  bool next(std::string_view token) {
    if (at_ == tokens_.size() || tokens_[at_] != token) return false;
    ++at_;
    return true;
  }

  std::vector<std::string> tokens_;
  std::size_t at_ = 0;
  bool whole_ = true;  // each bracket is closed
};

std::string stem_of(std::string_view path) { return fs::path(path).stem().generic_string(); }

// "python/api/pager.py" -> "api/pager.py"
std::string_view inside(std::string_view path, std::string_view variant) { return path.substr(variant.size() + 1); }

struct Known {
  std::vector<std::string> files;   // of the variant, "api/pager.hpp"
  std::vector<std::string> own;     // modules these files are
  std::vector<std::string> taken;   // nodes it works with
  std::vector<std::string> libs;    // what the card names
};

Known known_of(const Node& n, std::string_view variant) {
  Known out;
  for (const auto& [path, text] : n.files_of(variant)) {
    out.files.push_back(path);
    out.own.push_back(stem_of(path));
    for (const auto& part : fs::path(path).parent_path()) out.own.push_back(part.generic_string());
  }
  out.taken = n.takes;
  for (const auto& l : n.libs) {
    if (l.variant != variant) continue;
    if (!l.import.empty()) out.libs.push_back(l.import);
    else out.libs.insert(out.libs.end(), {l.name, base::replace_all(l.name, "-", "_"), base::to_lower(base::replace_all(l.name, "-", "_"))});
  }
  if (const auto links = n.links.find(std::string(variant)); links != n.links.end()) {
    for (const auto& l : links->second) out.libs.push_back(l.package);
  }
  return out;
}

bool named(const std::vector<std::string>& names, std::string_view name) { return std::ranges::find(names, name) != names.end(); }

// The name of what has to be installed for this import; nothing: it is there, or the card says it.
std::optional<std::string> foreign(std::string_view language, const analysis::RefFact& r, const Known& known) {
  const std::string_view target = r.target;
  if (language == "python") {
    const std::string first(target.substr(0, target.find('.')));
    if (first.empty() || of_python(first) || named(known.own, first) || named(known.taken, first)) return std::nullopt;  // "" = .x, a module beside it
    return named(known.libs, first) || std::ranges::any_of(known.libs, [&](const std::string& l) { return base::contains(l, ".") && (target == l || target.starts_with(l + ".")); }) ? std::nullopt : std::optional(first);
  }
  if (language == "javascript" || language == "typescript") {
    if (target.starts_with('.') || target.starts_with('/') || target.starts_with("node:") || of_node(target)) return std::nullopt;
    std::string package(target);
    if (!base::contains(target, "://")) {
      const auto end = target.find('/', target.starts_with('@') ? target.find('/') + 1 : 0);
      package = std::string(target.substr(0, end));
    }
    return named(known.libs, package) || named(known.libs, target) ? std::nullopt : std::optional(package);
  }
  const auto file = fs::path(target).filename().generic_string();
  if (of_cpp(target)) return std::nullopt;
  // A thin layer often has the name of its library: <curl/curl.h> is no header of the block curl.
  auto path = target;
  while (path.starts_with("../") || path.starts_with("./")) path.remove_prefix(path.find('/') + 1);
  if (std::ranges::any_of(known.files, [&](const std::string& f) { return f == path || f.ends_with("/" + std::string(path)); })) return std::nullopt;
  if (!base::contains(path, "/") && named(known.taken, stem_of(path))) return std::nullopt;
  const auto first = base::to_lower(std::string(target.substr(0, target.find('/'))));
  const bool said = std::ranges::any_of(known.libs, [&](const std::string& l) { return target == l || base::to_lower(l) == first || base::to_lower(l) == base::to_lower(stem_of(file)); });
  return said ? std::nullopt : std::optional(std::string(target));
}

}  // namespace

Sharing sharing(std::string_view licence) {
  return LicenceReader(licence).read();
}

bool copyleft(std::string_view licence) {
  const auto s = sharing(licence);
  return s == Sharing::Files || s == Sharing::Whole;
}

std::vector<Import> hidden_imports(const Node& n, std::string_view variant) {
  std::vector<Import> out;
  const auto language = language_of(variant);
  if (language != "python" && language != "javascript" && language != "typescript" && language != "cpp") return out;
  const auto known = known_of(n, variant);
  const auto own = std::string(variant) + "/";
  const auto analyzer = analysis::code_analyzer();
  for (const auto& [path, text] : n.files) {
    if (!path.starts_with(own) || !project::is_code_file(path)) continue;
    const auto facts = analyzer->analyze({.path = path, .block = n.id, .role = "impl"}, text);
    for (const auto& r : facts.refs) {
      if (r.kind != "import" && r.kind != "include") continue;
      if (auto module = foreign(language, r, known)) out.push_back({std::string(inside(path, variant)), r.line, std::move(*module)});
    }
  }
  return out;
}

std::string needs_of(const Node& n, std::string_view variant) {
  std::vector<std::string> out;
  if (const auto it = n.install.find(std::string(variant)); it != n.install.end()) out = it->second;
  for (auto& line : out) {
    const auto lib = std::ranges::find_if(n.libs, [&](const Lib& l) { return l.variant == variant && sharing(l.licence) != Sharing::Unknown && line.starts_with(l.name + " " + l.version); });
    if (lib != n.libs.end()) line = fmt::format("{} {} ({}{})", lib->name, lib->version, lib->licence, lib->from.empty() ? "" : ", " + lib->from);
  }
  return base::join(out, ", ");
}

std::string licence_note(const Node& n, std::string_view variant) {
  std::vector<std::string> out;
  for (const auto& l : n.libs) {
    if (l.variant != variant || l.licence.empty()) continue;
    const auto asks = sharing(l.licence);
    if (asks == Sharing::Free) continue;
    out.push_back(fmt::format("licence {} of {}: {}", l.licence, l.name,
                              asks == Sharing::Whole ? "your program has to be given away under it too"
                              : asks == Sharing::Files ? "what you change in the library itself has to be given away under it" : "nobody here knows what it asks, read it first"));
  }
  return base::join(out, "; ");
}

bool offered(const Catalogue& c, const Node& n, std::string_view language, std::string_view base) {
  return std::ranges::all_of(with_taken(c, n), [&](const Node* x) {
    bool any = false, free = false;
    for (const auto& v : x->variants()) {
      if (!language.empty() && language_of(v) != language) continue;
      const bool asks = std::ranges::any_of(x->libs, [&](const Lib& l) { return l.variant == v && copyleft(l.licence); });
      if (!base.empty() && base_of(v) == base) return !asks;
      any = true;
      free = free || !asks;
    }
    return free || !any;  // without code there is nothing to ask for
  });
}

std::vector<const Node*> takers(const Catalogue& c, std::string_view id) {
  std::vector<const Node*> out;
  for (const auto& n : c.nodes) {
    if ((n.block || !n.examples().empty()) && n.id != id && std::ranges::contains(with_taken(c, n), id, &Node::id)) out.push_back(&n);
  }
  return out;
}

}  // namespace kk::shop
