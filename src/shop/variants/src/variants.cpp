#include "kk/shop/variants.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <map>
#include <optional>
#include <set>
#include <string_view>
#include <system_error>
#include <utility>

#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/project/ksl.hpp"

namespace kk::shop {

namespace fs = std::filesystem;

namespace {

constexpr std::string_view kCard = "node.ksl";
constexpr std::array<std::string_view, 3> kMeasured = {"cpp", "python", "javascript"};  // `karkas shop verify` runs their tests one by one

std::string folder_of(const std::string& path) {
  const auto slash = path.find('/');
  return slash == std::string::npos ? std::string() : path.substr(0, slash);
}

bool wrote(const Node& n, const std::string& variant, const std::string& writer) {
  const auto it = n.writers.find(variant);
  return it != n.writers.end() && it->second == writer;
}

// What is theirs in the card, beside the version.
struct Theirs {
  std::vector<std::string> variants, bases, rights;

  [[nodiscard]] bool has(const std::string& line) const {
    const auto words = base::split_ws(line);
    const auto& key = words.front();
    const std::string of = words.size() > 1 ? words[1] : "";
    if (key == "version") return true;
    if (key == "variant" || key == "checked" || key == "install" || key == "link") return std::ranges::contains(variants, of);
    if (key == "base" || key == "base_ru") return std::ranges::contains(bases, of);
    return (key == "right" || key == "right_ru") && std::ranges::contains(rights, of);
  }
};

// The lines of a card without those, each with one space between its words.
std::vector<std::string> rest_of(const std::string& card, const Theirs& theirs) {
  std::vector<std::string> out;
  bool block = false;
  for (const auto& raw : base::split(card, '\n', true)) {
    const auto words = base::split_ws(raw);
    if (words.empty()) continue;
    block = block || words.front() == "@block";
    if (auto line = base::join(words, " "); block || !theirs.has(line)) out.push_back(std::move(line));
  }
  return out;
}

Result<std::string> known(const Node& n, const std::string& variant, const std::string& writer) {
  const auto language = language_of(variant), base = base_of(variant);
  if (!n.block) return fail("shop", fmt::format("{} is a kit, it has no code of its own", n.id));
  if (!std::ranges::contains(kMeasured, language)) {
    return fail("shop", fmt::format("{}: Karkas measures the tests of a block in cpp, python and javascript, a variant is in one of them: {} or {}.redis", language.empty() ? "no language" : language, kMeasured[1], kMeasured[1]));
  }
  if (variant != language && (!base::is_ident(base) || variant != language + "." + base)) return fail("shop", fmt::format("'{}': a variant is a language, or a language and its base in small letters: python.redis", variant));
  if (!base::is_ident(writer)) return fail("shop", "who writes it? Small letters, digits and _, as in `by` of a card");
  if (std::ranges::contains(n.variants(), variant) && n.author != writer && !wrote(n, variant, writer)) {
    const auto by = n.writers.contains(variant) ? n.writers.at(variant) : n.author;
    return fail("shop", fmt::format("{} has {} already{}", n.id, variant, by.empty() ? "" : ", written by " + by));
  }
  return language;
}

// Its lines before the block, where the others of the node stand.
std::string with_lines(const std::string& card, const std::string& lines, int version) {
  std::string out;
  bool put = lines.empty();
  for (const auto& line : base::split(card, '\n', false)) {
    if (!put && line.starts_with("@block")) {
      out = base::trim(out) + "\n" + lines + "\n";
      put = true;
    }
    const auto words = base::split_ws(line);
    out += (!words.empty() && words.front() == "version" ? project::format_line("version", std::to_string(version)) : line) + "\n";
  }
  while (out.ends_with("\n\n")) out.pop_back();
  return out;
}

// The block as it lies in the folder, when it was begun there before.
Result<std::optional<Node>> lies_there(const fs::path& place, const Node& n) {
  std::error_code ec;
  if (!fs::exists(place, ec)) return std::nullopt;
  Catalogue c;
  add_folder(c, place.parent_path());
  const auto* there = c.find(n.id);
  if (there == nullptr) return fail("shop", fmt::format("{} is there and is no block that can be read: move it away first", place.string()));
  if (there->full_name() != n.full_name() || there->version != n.version + 1) {
    return fail("shop", fmt::format("{} has {} {}, the variant begins with {} {}: move it away first", place.string(), there->full_name(), there->version, n.full_name(), n.version));
  }
  return *there;
}

std::vector<std::string> left_to_write(const Node& n, const std::string& variant, const std::string& language, bool begun_with_own) {
  const auto base = base_of(variant);
  std::vector<std::string> out;
  out.push_back(begun_with_own ? fmt::format("{}: it is the code of {} as it was, make it stand on {}; the functions and what they promise stay", variant, language, base)
                               : fmt::format("{}: the code, with the functions and the guarantees of the card", variant));
  if (base.empty() || n.files_of(language).empty()) {
    out.push_back(fmt::format("{}/tests: a test for each `proof` line of the card, named as the card says it", language));
    out.push_back(fmt::format("{}/example: a small program that uses it and ends with an error when it does not work", language));
  }
  if (!base.empty() && n.stands_on(base) == nullptr) {
    out.push_back(fmt::format("node.ksl: base {} <its name>: <what that means for this block>, and base_ru with the same in Russian", base));
  }
  out.push_back(fmt::format("node.ksl: install {} <library> <version> <licence>, for each library from outside", variant));
  out.push_back("node.ksl: right <files|net|process|env> <why>, when it does more than the block did");
  return out;
}

}  // namespace

Result<Begun> begin_variant(const Node& n, const std::string& variant, const std::string& writer, const fs::path& folder) {
  const auto language = known(n, variant, writer);
  if (!language) return std::unexpected(language.error());
  Begun out{.folder = folder / n.id, .version = n.version + 1, .there = false, .files = {}, .write = {}};
  auto there = lies_there(out.folder, n);
  if (!there) return std::unexpected(there.error());
  out.there = there->has_value();
  const Node& from = *there ? **there : n;

  std::map<std::string, std::string> files;
  if (!out.there) files = n.files;
  const bool is_new = !std::ranges::contains(from.variants(), variant);
  bool own = false;
  if (is_new && variant != *language) {
    for (const auto& [path, text] : from.files_of(*language)) {
      if (path.starts_with("tests/")) continue;  // those of the language hold for it
      files[variant + "/" + path] = text;
      own = true;
    }
  }
  const bool said = from.author == writer || wrote(from, variant, writer);
  if (!out.there || !said) files[std::string(kCard)] = with_lines(from.card, said ? "" : project::format_line("variant", fmt::format("{} by {}", variant, writer)) + "\n", out.version);
  for (const auto& [path, text] : files) {
    if (auto w = base::write_file(out.folder / fs::path(path), text); !w) return std::unexpected(w.error());
  }
  std::error_code ec;
  fs::create_directories(out.folder / variant, ec);
  for (const auto& [path, text] : files) {
    if (folder_of(path) == variant) out.files.push_back(path);
  }
  if (is_new) out.write = left_to_write(from, variant, *language, own);
  return out;
}

Added added(const Node& before, const Node& now, const std::string& writer) {
  Added out;
  const auto had = before.variants();
  Theirs theirs;
  for (const auto& v : now.variants()) {
    if (wrote(now, v, writer) && (!std::ranges::contains(had, v) || wrote(before, v, writer))) theirs.variants.push_back(v);
  }
  std::set<std::string> differ;
  for (const auto& [path, text] : now.files) {
    if (const auto old = before.files.find(path); old == before.files.end() || old->second != text) differ.insert(path);
  }
  for (const auto& [path, text] : before.files) {
    if (!now.files.contains(path)) differ.insert(path);
  }
  for (const auto& v : theirs.variants) {
    if (std::ranges::any_of(differ, [&](const auto& path) { return folder_of(path) == v; })) out.variants.push_back(v);
  }
  for (const auto& path : differ) {
    if (!std::ranges::contains(theirs.variants, folder_of(path))) out.touched.push_back(path);
  }

  for (const auto& v : theirs.variants) {
    const auto base = base_of(v);
    const bool of_others = std::ranges::any_of(had, [&](const auto& o) { return base_of(o) == base && !std::ranges::contains(theirs.variants, o); });
    if (!base.empty() && !of_others) theirs.bases.push_back(base);
  }
  for (const auto& r : now.rights) {
    if (!std::ranges::contains(before.rights, r.kind, &Right::kind)) theirs.rights.push_back(r.kind);
  }
  const auto old = rest_of(before.card, theirs), is = rest_of(now.card, theirs);
  const auto [a, b] = std::ranges::mismatch(old, is);
  if (a != old.end() || b != is.end()) out.touched.push_back("node.ksl: " + (b != is.end() ? *b : *a));
  return out;
}

}  // namespace kk::shop
