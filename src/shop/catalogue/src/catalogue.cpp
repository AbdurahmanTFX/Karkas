#include "kk/shop/catalogue.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdlib>
#include <functional>
#include <nlohmann/json.hpp>
#include <set>
#include <system_error>
#include <utility>

#include "kk/base/hash.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/templates.hpp"
#include "kk/base/text.hpp"
#include "kk/project/ksl.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/validate.hpp"
#include "types.hpp"

namespace kk::shop {

namespace fs = std::filesystem;
using nlohmann::json;

namespace {

constexpr std::string_view kNodeFile = "node.ksl";
constexpr std::string_view kExample = "example/";
constexpr std::array<std::string_view, 4> kRights{"net", "files", "process", "env"};

using Files = std::map<std::string, std::string>;  // path from the folder of a node -> text

// 3 of "G3", 0 for anything else.
int guarantee_number(std::string_view s) {
  int n = 0;
  if (s.size() < 2 || s[0] != 'G') return 0;
  const auto [end, error] = std::from_chars(s.data() + 1, s.data() + s.size(), n);
  return error == std::errc() && end == s.data() + s.size() ? n : 0;
}

Result<Checked> parse_checked(const project::Line& line, const std::string& file) {
  const auto bad = [&] { return fail("S04", "expected: checked <variant> code=<hash> all=<share from 0 to 1> G1=<share> ...", SourceLoc{file, line.line, line.text_col}); };
  const auto words = base::split_ws(line.text);
  if (words.size() < 2 || !words[1].starts_with("code=")) return bad();
  Checked out;
  out.variant = words[0];
  out.code = words[1].substr(5);
  for (std::size_t i = 2; i < words.size(); ++i) {
    const auto equals = words[i].find('=');
    if (equals == std::string::npos) return bad();
    const auto name = words[i].substr(0, equals);
    const auto share = words[i].substr(equals + 1);
    char* end = nullptr;
    const double value = std::strtod(share.c_str(), &end);
    if (share.empty() || *end != '\0' || !(value >= 0 && value <= 1)) return bad();
    if (name == "all") out.all = value;
    else if (guarantee_number(name) > 0) out.kill[name] = value;
    else return bad();
  }
  return out;
}

// The program that runs the code, or the language itself: the computer has it or not, it is no library.
bool is_runtime(std::string_view name) {
  constexpr std::array<std::string_view, 9> kMore{"node", "node.js", "deno", "bun", "jdk", ".net", "browser", "cmake", "posix"};
  const auto small = base::to_lower(std::string(name));
  return project::language_by_id(small) != nullptr || std::ranges::find(kMore, small) != kMore.end();
}

// "25.1.0", "v2", ">=6": something with a number in the place of a version.
bool is_version(std::string_view w) {
  const auto at = w.find_first_not_of("<>=~^!v");
  return at != std::string_view::npos && w[at] >= '0' && w[at] <= '9';
}

// "sqlite SQLite: kept in one file": what a variant stands on, its name for people, what that means for the node.
VoidResult read_base(const project::Line& line, const std::string& file, Node& n) {
  const auto text = project::free_text(line, file);
  if (!text) return std::unexpected(text.error());
  const auto end = text->find(' ');
  const auto colon = text->find(": ");
  const auto id = text->substr(0, end);
  if (!base::is_ident(id) || end == std::string::npos || colon == std::string::npos || colon <= end + 1) {
    return fail("S04", fmt::format("expected: {} <name> <Name for people>: <what it means for the node>", line.directive), SourceLoc{file, line.line, line.text_col});
  }
  auto it = std::ranges::find(n.bases, id, &Base::id);
  if (it == n.bases.end()) it = n.bases.insert(it, Base{id, text->substr(end + 1, colon - end - 1), "", ""});
  (line.directive == "base" ? it->text : it->ru) = text->substr(colon + 2);
  return {};
}

// "smooth comes near without jerks": the name of a mode and what it does. The Russian line follows the English one.
VoidResult read_mode(const project::Line& line, const std::string& file, Node& n) {
  const SourceLoc at{file, line.line, line.text_col};
  const auto text = project::free_text(line, file);
  if (!text) return std::unexpected(text.error());
  const auto end = text->find(' ');
  const auto id = text->substr(0, end);
  if (!base::is_ident(id) || end == std::string::npos) return fail("S04", fmt::format("expected: {} <name> <what the node does in it>", line.directive), at);
  const auto it = std::ranges::find(n.modes, id, &Mode::id);
  const auto what = std::string(base::trim(std::string_view(*text).substr(end)));
  if (line.directive == "mode") {
    if (it != n.modes.end()) return fail("S04", fmt::format("the mode {} is there twice", id), at);
    n.modes.push_back({id, what, ""});
  } else if (it == n.modes.end()) {
    return fail("S04", fmt::format("mode_ru {}: no line mode {} before it", id, id), at);
  } else {
    it->ru = what;
  }
  return {};
}

VoidResult read_right(const project::Line& line, const std::string& file, Node& n) {
  const SourceLoc at{file, line.line, line.text_col};
  const auto text = project::free_text(line, file);
  if (!text) return std::unexpected(text.error());
  const auto end = text->find(' ');
  const auto kind = text->substr(0, end);
  if (std::ranges::find(kRights, kind) == kRights.end()) return fail("S04", fmt::format("a right is one of {}, not '{}'", base::join(std::vector<std::string>(kRights.begin(), kRights.end()), ", "), kind), at);
  if (end == std::string::npos) return fail("S04", fmt::format("expected: {} <kind> <what the node needs it for>", line.directive), at);
  const auto why = std::string(base::trim(std::string_view(*text).substr(end)));
  if (line.directive == "right") {
    n.rights.push_back({kind, why, ""});
    return {};
  }
  const auto it = std::ranges::find(n.rights, kind, &Right::kind);
  if (it == n.rights.end()) return fail("S04", fmt::format("right_ru {}: no line right {} before it", kind, kind), at);
  it->ru = why;
  return {};
}

// The Russian line belongs to the English one above it.
VoidResult read_limit(const project::Line& line, const std::string& file, Node& n) {
  auto text = project::free_text(line, file);
  if (!text) return std::unexpected(text.error());
  if (line.directive == "not") {
    n.limits.push_back({std::move(*text), ""});
    return {};
  }
  if (n.limits.empty()) return fail("S04", "not_ru: no line not before it", SourceLoc{file, line.line, line.text_col});
  n.limits.back().ru = std::move(*text);
  return {};
}

// "cpp SDL3 SDL3::SDL3". It gets into the CMake of whoever takes the node: names, and nothing CMake could read as more than a name.
VoidResult read_link(const project::Line& line, const std::string& file, Node& n) {
  const SourceLoc at{file, line.line, line.text_col};
  const auto words = base::split_ws(line.text);
  const auto name = [](std::string_view w) {
    return std::ranges::all_of(w, [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '+' || c == ':' || c == '.'; }) &&
           !w.starts_with('-') && !w.starts_with('.');
  };
  if (words.size() < 3 || !std::ranges::all_of(words, name)) return fail("S04", "expected: link cpp <package of CMake> <target> [<target>]", at);
  if (language_of(words[0]) != "cpp") return fail("S04", fmt::format("only C++ is linked: what {} needs is said by a line install", words[0]), at);
  n.links[words[0]].push_back({words[1], {words.begin() + 2, words.end()}});
  return {};
}

// "argon2-cffi 25.1.0 MIT import=argon2" is a library, "Node 22.13+" the program that runs the code. Of a library that is not said whole, what
// can be read; check_node tells the rest.
void read_lib(const std::string& variant, const std::string& text, Node& n) {
  Lib l{.variant = variant, .name = {}, .version = {}, .licence = {}, .import = {}, .from = {}};
  std::vector<std::string> licence;
  for (const auto& w : base::split_ws(text)) {
    if (l.name.empty()) l.name = w;
    else if (w.starts_with("import=")) l.import = w.substr(7);
    else if (w.starts_with("from=")) l.from = w.substr(5);
    else if (l.version.empty() && licence.empty() && is_version(w)) l.version = w;
    else licence.push_back(w);
  }
  if (is_runtime(l.name)) return;
  l.licence = base::join(licence, " ");
  n.libs.push_back(std::move(l));
}

// "passwords sessions@2": the nodes it works with, and the oldest version of each it works with.
VoidResult read_takes(const project::Line& line, const std::string& file, Node& n) {
  for (const auto& w : base::split_ws(line.text)) {
    const auto at = w.find('@');
    const auto id = w.substr(0, at);
    if (at != std::string::npos) {
      int version = 0;
      const auto [stop, error] = std::from_chars(w.data() + at + 1, w.data() + w.size(), version);
      if (error != std::errc() || stop != w.data() + w.size() || version < 1) return fail("S04", fmt::format("expected: take <node>[@<version from 1 on>], not '{}'", w), SourceLoc{file, line.line, line.text_col});
      n.takes_version[id] = version;
    }
    n.takes.push_back(id);
  }
  return {};
}

VoidResult read_lines(const project::Record& rec, Node& n) {
  for (const auto& line : rec.lines) {
    const SourceLoc at{rec.file, line.line, line.col};
    if (line.directive == "ru" || line.directive == "purpose") {
      auto text = project::free_text(line, rec.file);
      if (!text) return std::unexpected(text.error());
      (line.directive == "ru" ? n.ru : n.purpose) = *text;
    } else if (line.directive == "find") {
      for (auto& w : base::split_ws(line.text)) n.find.push_back(std::move(w));
    } else if (line.directive == "take") {
      if (auto r = read_takes(line, rec.file, n); !r) return r;
    } else if (line.directive == "mode" || line.directive == "mode_ru") {
      if (auto r = read_mode(line, rec.file, n); !r) return r;
    } else if (line.directive == "link") {
      if (auto r = read_link(line, rec.file, n); !r) return r;
    } else if (line.directive == "right" || line.directive == "right_ru") {
      if (auto r = read_right(line, rec.file, n); !r) return r;
    } else if (line.directive == "not" || line.directive == "not_ru") {
      if (auto r = read_limit(line, rec.file, n); !r) return r;
    } else if (line.directive == "in" || line.directive == "out" || line.directive == "turn") {
      if (auto r = read_spoken(line, rec.file, n); !r) return r;
    } else if (line.directive == "by") {
      if (!base::is_ident(line.text)) return fail("S04", fmt::format("expected: by <author>, letters, digits and _, not '{}'", line.text), at);
      n.author = line.text;
    } else if (line.directive == "group") {
      n.group = line.text;
    } else if (line.directive == "version") {
      const auto* end = line.text.data() + line.text.size();
      const auto [stop, error] = std::from_chars(line.text.data(), end, n.version);
      if (error != std::errc() || stop != end || n.version < 1) return fail("S04", fmt::format("version is a number from 1 on, not '{}'", line.text), at);
    } else if (line.directive == "base" || line.directive == "base_ru") {
      if (auto r = read_base(line, rec.file, n); !r) return r;
    } else if (line.directive == "variant") {
      const auto words = base::split_ws(line.text);
      if (words.size() != 3 || words[1] != "by" || !base::is_ident(words[2])) return fail("S04", "expected: variant <variant> by <who wrote it>", at);
      n.writers[words[0]] = words[2];
    } else if (line.directive == "install") {
      const auto words = base::split_ws(line.text);
      if (words.size() < 2) return fail("S04", "expected: install <variant> <what has to be there for it>", at);
      n.install[words[0]].emplace_back(base::trim(std::string_view(line.text).substr(line.text.find(words[0]) + words[0].size())));
      read_lib(words[0], n.install[words[0]].back(), n);
    } else if (line.directive == "checked") {
      auto c = parse_checked(line, rec.file);
      if (!c) return std::unexpected(c.error());
      n.checked.push_back(std::move(*c));
    } else if (const int id = guarantee_number(line.directive); id > 0) {
      auto text = project::free_text(line, rec.file);
      if (!text) return std::unexpected(text.error());
      n.gives_ru[id] = *text;
    } else {
      return fail("S03", fmt::format("unknown directive '{}' in @node", line.directive), at);
    }
  }
  return {};
}

}  // namespace

Result<Node> read_node(const std::string& id, Files files, const std::string& where) {
  const auto file = where + "/" + std::string(kNodeFile);
  auto records = project::parse_records(files[std::string(kNodeFile)], file);
  if (!records) return std::unexpected(records.error());
  Node n;
  n.card = std::move(files[std::string(kNodeFile)]);
  files.erase(std::string(kNodeFile));
  n.id = id;
  n.files = std::move(files);
  if (records->empty() || (*records)[0].kind != "node") return fail("S01", "the first record of a node is @node", SourceLoc{file, 1, 1});
  if ((*records)[0].id != id) return fail("S06", fmt::format("@node '{}' lies in the folder {}", (*records)[0].id, id), SourceLoc{file, (*records)[0].line, 1});
  if (auto r = read_lines((*records)[0], n); !r) return std::unexpected(r.error());
  for (std::size_t i = 1; i < records->size(); ++i) {
    const auto& rec = (*records)[i];
    const SourceLoc at{file, rec.line, 1};
    if (rec.kind != "block" || i > 1) return fail("S01", "after @node comes one @block, or nothing in a kit", at);
    if (rec.id != id) return fail("S06", fmt::format("the block of a node has its name: {}, not '{}'", id, rec.id), at);
    auto b = project::parse_block(rec);
    if (!b) return std::unexpected(b.error());
    if (b->parts.empty()) b->parts.push_back({id, "", {}, {}, 0, 0});
    n.purpose = b->purpose.value;
    n.block = std::move(*b);
  }
  if (!n.block && n.takes.empty()) return fail("S01", "a node has neither a block nor a line take", SourceLoc{file, 1, 1});
  return n;
}

namespace {

void put(Catalogue& c, Node n) {
  const auto at = std::ranges::lower_bound(c.nodes, n.id, {}, &Node::id);
  if (at != c.nodes.end() && at->id == n.id) *at = std::move(n);
  else c.nodes.insert(at, std::move(n));
}

void put(Catalogue& c, const std::string& id, Files files, const std::string& where, const std::string& folder) {
  auto n = read_node(id, std::move(files), where);
  if (!n) return c.problems.push_back(n.error().str());
  n->folder = folder;
  put(c, std::move(*n));
}

void put_words(Catalogue& c, std::string_view text, const std::string& file) {
  auto more = project::parse_words(text, file);
  if (!more) return c.problems.push_back(more.error().str());
  auto all = c.words.own();
  if (all.project.empty()) all.project = "shop";
  for (const auto& x : project::merge_words(all, more->words)) {
    c.problems.push_back(fmt::format("{}: '{}' is known as \"{}\", here it is \"{}\"", file, x.name, x.have, x.got));
  }
  for (auto& p : more->predicates) {
    if (c.words.predicate(p.name) == nullptr) all.predicates.push_back(std::move(p));
  }
  c.words = project::Words(std::move(all));
}

}  // namespace

std::string language_of(std::string_view variant) { return std::string(variant.substr(0, variant.find('.'))); }

std::string base_of(std::string_view variant) {
  const auto dot = variant.find('.');
  return dot == std::string_view::npos ? "" : std::string(variant.substr(dot + 1));
}

std::vector<std::string> Node::variants() const { return block ? folders() : std::vector<std::string>(); }

std::vector<std::string> Node::folders() const {
  std::set<std::pair<std::string, std::string>> out;
  for (const auto& [path, text] : files) {
    if (const auto slash = path.find('/'); slash != std::string::npos) out.emplace(language_of(path.substr(0, slash)), path.substr(0, slash));
  }
  std::vector<std::string> names;
  for (const auto& [language, variant] : out) names.push_back(variant);
  return names;
}

std::vector<std::string> Node::languages() const {
  std::vector<std::string> out;
  for (const auto& v : variants()) {
    if (out.empty() || out.back() != language_of(v)) out.push_back(language_of(v));
  }
  return out;
}

std::string Node::full_name() const { return author.empty() ? id : author + "/" + id; }

std::string Node::about(bool russian) const {
  const auto it = files.find(russian ? "about.ru.md" : "about.md");
  return it == files.end() ? "" : it->second;
}

std::map<std::string, std::string> Node::example(std::string_view variant) const {
  std::map<std::string, std::string> out;
  const auto from = std::string(variant) + "/" + std::string(kExample);
  for (const auto& [path, text] : files) {
    if (path.starts_with(from)) out[path.substr(from.size())] = text;
  }
  return out;
}

std::vector<std::string> Node::examples() const {
  std::vector<std::string> out;
  for (const auto& v : folders()) {
    if (!example(v).empty()) out.push_back(v);
  }
  return out;
}

const Base* Node::stands_on(std::string_view base) const {
  const auto it = std::ranges::find(bases, base, &Base::id);
  return it == bases.end() ? nullptr : &*it;
}

std::map<std::string, std::string> Node::files_of(std::string_view variant) const {
  std::map<std::string, std::string> out;
  const auto add = [&](const std::string& from, std::string_view only) {
    for (const auto& [path, text] : files) {
      if (path.starts_with(from + std::string(only)) && !path.starts_with(from + std::string(kExample))) out[path.substr(from.size())] = text;
    }
  };
  const auto own = std::string(variant) + "/";
  if (!base_of(variant).empty() && std::ranges::any_of(files, [&](const auto& f) { return f.first.starts_with(own); })) add(language_of(variant) + "/", "tests/");
  add(own, "");
  return out;
}

std::string Node::hash(std::string_view variant) const {
  std::string all;
  for (const auto& [path, text] : files_of(variant)) all += path + "\n" + base::replace_all(text, "\r\n", "\n") + "\n";
  return base::xxh3_hex(all);
}

const Checked* Node::measured(std::string_view variant) const {
  const auto it = std::ranges::find(checked, variant, &Checked::variant);
  return it == checked.end() || it->code != hash(variant) ? nullptr : &*it;
}

double Node::kill(std::string_view variant, int guarantee) const {
  const auto* c = measured(variant);
  if (c == nullptr) return -1;
  const auto share = c->kill.find(fmt::format("G{}", guarantee));
  return share == c->kill.end() ? -1 : share->second;
}

double Node::noticed(std::string_view variant) const {
  const auto* c = measured(variant);
  return c == nullptr ? -1 : c->all;
}

const Node* Catalogue::find(std::string_view id) const {
  const auto at = std::ranges::lower_bound(nodes, id, {}, &Node::id);
  return at != nodes.end() && at->id == id ? &*at : nullptr;
}

Catalogue dictionary() {
  Catalogue c;
  const auto text = [](std::string_view name) { return base::templates::get(fmt::format("shop/{}", name)).value_or(""); };
  put_words(c, text(project::kWordsFile), "shop/" + std::string(project::kWordsFile));
  put_types(c, text(kTypesFile), "shop/" + std::string(kTypesFile));
  return c;
}

namespace {

// Every node of a folder, as `add` takes it.
void nodes_of(Catalogue& c, const fs::path& folder, const std::function<void(const std::string& id, Files files, const std::string& where)>& add) {
  std::error_code ec;
  const auto name = folder.generic_string();
  std::vector<fs::path> found;
  for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
    if (std::error_code ignored; fs::is_regular_file(it->path() / kNodeFile, ignored)) found.push_back(it->path());
  }
  if (ec) return c.problems.push_back(fmt::format("the folder {} of [shop] cannot be read: {}", name, ec.message()));
  std::ranges::sort(found);
  if (const auto words = base::read_file(folder / project::kWordsFile)) put_words(c, *words, name + "/" + std::string(project::kWordsFile));
  if (const auto types = base::read_file(folder / kTypesFile)) put_types(c, *types, name + "/" + std::string(kTypesFile));
  for (const auto& dir : found) {
    Files files;
    std::error_code walk;
    for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, walk), end; !walk && it != end; it.increment(walk)) {
      const auto file = it->path().filename().generic_string();
      if (it->is_directory(walk)) {
        if (file.starts_with(".") || file == "__pycache__" || file == "node_modules") it.disable_recursion_pending();
      } else if (auto text = base::read_file(it->path()); text && !file.starts_with(".")) {
        files[base::rel_str(dir, it->path())] = std::move(*text);
      }
    }
    const auto id = dir.filename().generic_string();
    add(id, std::move(files), name + "/" + id);
  }
}

// What library.json says of versions nobody shall take: they go, whoever brought them.
void take_back(Catalogue& c, const fs::path& file) {
  std::error_code none;
  if (!fs::is_regular_file(file, none)) return;
  const auto text = base::read_file(file);
  const auto j = json::parse(text.value_or(""), nullptr, false);
  if (!j.is_object()) return c.problems.push_back(fmt::format("{} cannot be read: karkas shop update writes it anew", file.generic_string()));
  for (const auto& w : j.value("withdrawn", json::array())) {
    if (!w.is_object()) continue;
    const auto version = w.find("version");
    Withdrawn x{base::json_str(w, "id"), version != w.end() && version->is_number_integer() ? version->get<int>() : 0, base::json_str(w, "why")};
    std::erase_if(c.nodes, [&](const Node& n) { return n.id == x.id && n.version == x.version; });
    c.withdrawn.push_back(std::move(x));
  }
}

}  // namespace

void add_folder(Catalogue& c, const fs::path& folder) {
  nodes_of(c, folder, [&](const std::string& id, Files files, const std::string& where) { put(c, id, std::move(files), where, folder.generic_string()); });
}

fs::path library_store() {
  if (const char* own = std::getenv("KARKAS_LIBRARY"); own != nullptr && *own != '\0') return fs::path(own);
  return base::data_home() / "karkas" / "library";
}

fs::path own_blocks() { return library_store().parent_path() / "my_blocks"; }

void add_library(Catalogue& c, const fs::path& store) {
  const auto blocks = store / "blocks";
  if (std::error_code none; fs::is_directory(blocks, none)) {
    nodes_of(c, blocks, [&](const std::string& id, Files files, const std::string& where) {
      auto n = read_node(id, std::move(files), where);
      if (!n) return c.problems.push_back(n.error().str());
      if (const auto* there = c.find(id); there != nullptr && there->version >= n->version) return;
      n->folder = blocks.generic_string();
      n->online = true;
      put(c, std::move(*n));
    });
  }
  take_back(c, store / "library.json");
}

Catalogue open_shop(const fs::path& root, const project::Config& cfg) {
  auto c = dictionary();
  add_library(c, library_store());
  if (std::error_code ec; fs::is_directory(own_blocks(), ec)) add_folder(c, own_blocks());
  for (const auto& folder : cfg.shop.folders) add_folder(c, (root / folder).lexically_normal());
  return c;
}

Catalogue open_shop(const fs::path& root) {
  const auto cfg = project::load_config(root);
  auto c = open_shop(root, cfg ? *cfg : project::Config{});
  if (!cfg) c.problems.push_back(cfg.error().str());
  return c;
}

std::string case_name(std::string_view language, const project::Proof& p) {
  if (language != "python") return fmt::format("{} {}", p.ref(), p.test);
  std::string out = fmt::format("test_{}_G{}_", p.part, p.id);
  for (const char c : p.test) {
    const bool letter = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z');
    if (letter) out += c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    else if (out.back() != '_') out += '_';
  }
  return out;
}

namespace {

// A library is said whole: one version, so that everybody gets what was tested, and its licence, so that nobody is surprised by it.
void check_lib(const Lib& l, std::vector<std::string>& out) {
  std::vector<std::string> words{"install", l.variant, l.name};
  for (const auto& w : {l.version, l.licence}) {
    if (!w.empty()) words.push_back(w);
  }
  const auto line = base::join(words, " ");
  if (l.version.empty() || l.licence.empty()) {
    out.push_back(fmt::format("{}: it says {}", line, !l.version.empty() ? "no licence" : l.licence.empty() ? "no version and no licence" : "no version"));
  } else if (l.version.find_first_of("<>=~^!*") != std::string::npos || l.version.ends_with('+')) {
    out.push_back(line + ": the version is one, not a range: everybody gets what was tested");
  } else if (sharing(l.licence) == Sharing::Unknown) {
    out.push_back(fmt::format("{}: nobody knows the licence {}: write its name of spdx.org/licenses", line, l.licence));
  }
  if (!l.from.empty() && !l.from.starts_with("https://")) out.push_back(fmt::format("{}: from= is an address that begins with https://", line));
}

}  // namespace

std::vector<std::string> check_node(const Catalogue& c, const Node& n) {
  std::vector<std::string> out;
  for (const auto& other : n.takes) {
    if (other == n.id) out.push_back(fmt::format("{} takes itself", n.id));
    else if (const auto* t = c.find(other); t == nullptr) out.push_back(fmt::format("{} takes {}, which is no node", n.id, other));
    else if (const auto v = n.takes_version.find(other); v != n.takes_version.end() && t->version < v->second) out.push_back(fmt::format("{} takes {}@{}, here is version {}", n.id, other, v->second, t->version));
    else if (std::ranges::any_of(with_taken(c, *t), [&](const Node* x) { return x->id == n.id; })) out.push_back(fmt::format("{} and {} take each other", n.id, other));
  }
  if (!n.block) {
    const auto expected = [](const auto& file) {
      const auto& path = file.first;
      const auto slash = std::min(path.find('/'), path.size());
      return path == "about.md" || path == "about.ru.md" || (path.substr(slash).starts_with("/" + std::string(kExample)) && project::language_by_id(path.substr(0, slash)) != nullptr);
    };
    if (!std::ranges::all_of(n.files, expected)) out.push_back(fmt::format("{} has files and no block", n.id));
    return out;
  }
  const auto& b = *n.block;
  project::Schema alone;  // the card as a project would have it
  alone.blocks.push_back(b);
  alone.words = c.words;
  for (const auto& i : project::validate(alone)) {
    if (!i.block.empty()) out.push_back(fmt::format("line {}: {} {}", i.loc.line, i.code, i.message));
  }
  if (!b.uses.empty() || !b.calls.empty()) out.push_back(fmt::format("{} has links: what a node needs of others is handed to it", n.id));
  if (b.gives.size() != b.invs.size()) {
    out.push_back(fmt::format("{} guarantee{}, {} inv lines: each guarantee is said in words, in the same order", b.gives.size(), b.gives.size() == 1 ? "" : "s", b.invs.size()));
  }
  std::set<std::string> functions;
  for (const auto& p : b.ports) functions.insert(p.name);
  check_spoken(c, n, out);
  check_answers(c, n, out);
  int next = 0;
  for (const auto& g : b.gives) {
    if (g.id != ++next) out.push_back(fmt::format("{} stands where G{} is expected: they are numbered in their order", g.ref(), next));
    if (std::ranges::none_of(b.proofs, [&](const project::Proof& p) { return p.ref() == g.ref(); })) out.push_back(fmt::format("{} has no case", g.ref()));
    if (g.evidence.empty()) out.push_back(fmt::format("{} names no function that gives it (ev=)", g.ref()));
    for (const auto& f : g.evidence) {
      if (!functions.contains(f)) out.push_back(fmt::format("{} names the function {}, which has no fn line", g.ref(), f));
    }
  }
  const auto variants = n.variants();
  for (const auto& variant : variants) {
    const auto language = language_of(variant);
    if (project::language_by_id(language) == nullptr) {
      out.push_back(fmt::format("{} is no language Karkas knows", language));
      continue;
    }
    if (const auto on = base_of(variant); variant != language && n.stands_on(on) == nullptr) {
      out.push_back(fmt::format("{}: no line base says what {} is", variant, on.empty() ? "nothing" : on));
    }
    std::string tests;
    const auto own = n.files_of(variant);
    if (language == "cpp" && std::ranges::none_of(own, [](const auto& f) { return f.first.starts_with("impl/"); })) {
      out.push_back(fmt::format("{}: no file in impl/: a block without one counts as still to be written. A template has one that includes its header", variant));
    }
    for (const auto& [path, text] : own) {
      if (path.starts_with("tests/")) tests += text;
      else if (language == "cpp" && !path.starts_with("api/") && !path.starts_with("impl/")) out.push_back(fmt::format("{}: {} lies outside api/, impl/ and tests/", variant, path));
    }
    for (const auto& i : hidden_imports(n, variant)) {
      out.push_back(fmt::format("{0}: {1}:{2} imports {3}, the card does not say so: install {0} <package> <version> <licence> import={3}", variant, i.file, i.line, i.module));
    }
    for (const auto& p : b.proofs) {
      if (const auto name = case_name(language, p); !base::contains(tests, name)) out.push_back(fmt::format("{}: no test \"{}\"", variant, name));
    }
  }
  for (const auto& x : n.bases) {
    if (std::ranges::none_of(variants, [&](const std::string& v) { return base_of(v) == x.id; })) out.push_back(fmt::format("no code stands on {}", x.id));
    if (x.text.empty()) out.push_back(fmt::format("what {} means for the node is not said in English (base)", x.id));
  }
  for (const auto& [variant, what] : n.install) {
    if (std::ranges::find(variants, variant) == variants.end()) out.push_back(fmt::format("install names {}, which is no variant of it", variant));
  }
  for (const auto& [variant, writer] : n.writers) {
    if (!std::ranges::contains(variants, variant)) out.push_back(fmt::format("the card says {} wrote {}, which is no variant of it", writer, variant));
  }
  for (const auto& l : n.libs) check_lib(l, out);
  for (const auto& [variant, links] : n.links) {
    for (const auto& l : links) {
      const auto same = [&](const std::string& name) { return base::to_lower(name) == base::to_lower(l.package); };
      const bool said = std::ranges::any_of(n.libs, [&](const Lib& x) { return x.variant == variant && (same(x.name) || same(x.import)); });
      if (said || l.package == "Threads") continue;  // that one comes with the system
      out.push_back(fmt::format("link {0} {1}: the card does not say which version and licence it has: install {0} {1} <version> <licence>", variant, l.package));
    }
  }
  return out;
}

std::vector<const Node*> with_taken(const Catalogue& c, const Node& n) {
  std::vector<const Node*> out;
  std::set<std::string> seen;
  const std::function<void(const Node&)> add = [&](const Node& at) {
    if (!seen.insert(at.id).second) return;
    for (const auto& other : at.takes) {
      if (const auto* t = c.find(other)) add(*t);
    }
    if (at.block) out.push_back(&at);
  };
  add(n);
  return out;
}

}  // namespace kk::shop
