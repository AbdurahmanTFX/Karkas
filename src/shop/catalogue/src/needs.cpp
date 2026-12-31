// What the code of a node needs from outside, and whether its card says so (docs/adr/0125).
#include <fmt/format.h>

#include <algorithm>
#include <array>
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

Sharing sharing_of_one(std::string_view licence) {
  const auto l = plain(licence);
  const auto has = [&](std::string_view w) { return base::contains(l, w); };
  if (has("AGPL") || has("AFFERO")) return Sharing::Whole;
  if (has("LGPL") || has("LESSERGENERAL") || has("LIBRARYGENERAL") || l.starts_with("MPL") || has("MOZILLAPUBLIC") || l.starts_with("EPL") || has("ECLIPSEPUBLIC") || l.starts_with("CDDL")) return Sharing::Files;
  if (l.starts_with("GPL") || l.starts_with("GNUGPL") || has("GENERALPUBLIC") || l.starts_with("EUPL") || has("EUROPEANUNIONPUBLIC") || l.starts_with("OSL") || l.starts_with("SSPL") || has("SERVERSIDEPUBLIC")) return Sharing::Whole;
  constexpr std::array<std::string_view, 27> kFree{"MIT",    "APACHE",  "BSD",  "0BSD", "ISC",    "ZLIB",         "UNLICENSE", "CC0",        "BSL1", "BOOST", "PSF",  "PYTHON", "LIBPNG", "CURL",
                                                   "OPENSSL", "UNICODE", "HPND", "FTL",  "NCSA",   "POSTGRESQL",   "BLESSING",  "PUBLICDOMAIN", "X11",  "ICU",   "WTFPL", "EXPAT",  "TCL"};
  const bool free = std::ranges::any_of(kFree, [&](std::string_view f) { return l.starts_with(f); }) || std::ranges::any_of(std::array<std::string_view, 3>{"THEMIT", "THEBSD", "THEUNLICENSE"}, [&](auto f) { return l.starts_with(f); });
  const bool numbered_bsd = l.size() > 4 && l[0] >= '2' && l[0] <= '4' && has("CLAUSEBSD");
  return free || numbered_bsd ? Sharing::Free : Sharing::Unknown;
}

std::string stem_of(std::string_view path) { return fs::path(path).stem().generic_string(); }

// "python/api/pager.py" -> "api/pager.py"
std::string_view inside(std::string_view path, std::string_view variant) { return path.substr(variant.size() + 1); }

struct Known {
  std::vector<std::string> own;     // modules the files of the variant are
  std::vector<std::string> taken;   // nodes it works with
  std::vector<std::string> libs;    // what the card names
};

Known known_of(const Node& n, std::string_view variant) {
  Known out;
  for (const auto& [path, text] : n.files_of(variant)) {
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
  if (of_cpp(target) || named(known.own, stem_of(target)) || named(known.taken, stem_of(target))) return std::nullopt;
  const auto first = base::to_lower(std::string(target.substr(0, target.find('/'))));
  const bool said = std::ranges::any_of(known.libs, [&](const std::string& l) { return target == l || base::to_lower(l) == first || base::to_lower(l) == base::to_lower(stem_of(file)); });
  return said ? std::nullopt : std::optional(std::string(target));
}

}  // namespace

Sharing sharing(std::string_view licence) {
  // "MIT OR GPL-2.0-only": whoever takes it chooses the free one. "MIT AND GPL-2.0-only": both hold.
  const auto parts = [](std::string_view text, std::string_view by) {
    std::vector<std::string> out;
    const auto small = base::to_lower(std::string(text));
    std::size_t from = 0;
    for (auto at = small.find(by); at != std::string::npos; at = small.find(by, from)) {
      out.emplace_back(text.substr(from, at - from));
      from = at + by.size();
    }
    out.emplace_back(text.substr(from));
    return out;
  };
  auto best = Sharing::Unknown;
  bool first = true;
  for (const auto& either : parts(licence, " or ")) {
    auto worst = Sharing::Free;
    for (const auto& one : parts(either, " and ")) worst = std::max(worst, sharing_of_one(one));
    best = first ? worst : std::min(best, worst);
    first = false;
  }
  return best;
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
    if (n.block && n.id != id && std::ranges::contains(with_taken(c, n), id, &Node::id)) out.push_back(&n);
  }
  return out;
}

}  // namespace kk::shop
