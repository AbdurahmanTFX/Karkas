#include "kk/shop/online.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <map>
#include <nlohmann/json.hpp>
#include <optional>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>

#include "kk/base/json_text.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/seal.hpp"
#include "kk/base/text.hpp"
#include "kk/base/zip.hpp"
#include "kk/project/words.hpp"
#include "kk/shop/rules.hpp"

namespace kk::shop {

namespace fs = std::filesystem;
using nlohmann::json;

namespace {

constexpr int kFormat = 2;  // 2: a block is a zip archive (docs/adr/0117)
constexpr std::string_view kCatalogue = "catalogue.json";
constexpr std::string_view kState = "library.json";
constexpr std::string_view kLooked = "looked.json";          // when the address was asked last, and what came of it
constexpr std::chrono::seconds kAfterFailure{60};
constexpr std::string_view kCard = "node.ksl";
constexpr std::size_t kMostCatalogue = 8ull * 1024 * 1024;
constexpr std::size_t kMostBlock = 512ull * 1024;            // its archive
constexpr base::UnzipMost kMostInside;                       // and what comes out of it

// One version of a block as the catalogue names it.
struct Entry {
  std::string id, name;  // "camera_2d", "karkas/camera_2d"
  int version = 0;
  std::string file, sha256;
  std::size_t size = 0;
  json all;              // with what only people and a site read
};

struct Contents {
  int serial = 0;
  std::string date, words;
  std::vector<Entry> blocks;
  std::vector<Withdrawn> withdrawn;
  [[nodiscard]] bool gone(const std::string& id, int version) const {
    return std::ranges::any_of(withdrawn, [&](const auto& w) { return w.id == id && w.version == version; });
  }
  // The version people take: the highest one that was not withdrawn.
  [[nodiscard]] std::map<std::string, const Entry*> newest() const {
    std::map<std::string, const Entry*> out;
    for (const auto& b : blocks) {
      if (gone(b.id, b.version)) continue;
      auto& best = out[b.id];
      if (best == nullptr || best->version < b.version) best = &b;
    }
    return out;
  }
};

int number(const json& j, const char* key) {
  const auto it = j.is_object() ? j.find(key) : j.end();
  return it != j.end() && it->is_number_integer() ? it->get<int>() : 0;
}

json list_of(const json& j, const char* key) {
  const auto it = j.is_object() ? j.find(key) : j.end();
  return it != j.end() && it->is_array() ? *it : json::array();
}

bool plain(std::string_view s, std::string_view more) {
  return !s.empty() && std::ranges::all_of(s, [&](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || more.contains(c); });
}

// "python/tests/unit/test_steps.py": names of files, one below the other, nothing hidden and no way up.
bool inside(std::string_view path) {
  if (path.empty() || path.size() > 200) return false;
  return std::ranges::all_of(base::split(path, '/', false), [](std::string_view part) { return plain(part, "-.") && !part.starts_with(".") && !part.ends_with("."); });
}

Result<Contents> contents_of(std::string_view text) {
  const auto j = json::parse(text, nullptr, false);
  if (!j.is_object()) return fail("library", "the catalogue is no JSON");
  if (const auto f = number(j, "format"); f != kFormat) return fail("library", fmt::format("the catalogue has the format {}, a newer Karkas reads it", f));
  Contents out{.serial = number(j, "serial"), .date = base::json_str(j, "date"), .words = base::json_str(j, "words"), .blocks = {}, .withdrawn = {}};
  for (const auto& b : list_of(j, "blocks")) {
    out.blocks.push_back({.id = base::json_str(b, "id"),
                          .name = base::json_str(b, "name"),
                          .version = number(b, "version"),
                          .file = base::json_str(b, "file"),
                          .sha256 = base::json_str(b, "sha256"),
                          .size = static_cast<std::size_t>(std::max(0, number(b, "size"))),
                          .all = b});
  }
  for (const auto& w : list_of(j, "withdrawn")) out.withdrawn.push_back({base::json_str(w, "id"), number(w, "version"), base::json_str(w, "why")});
  return out;
}

json as_json(const std::vector<Withdrawn>& all) {
  auto out = json::array();
  for (const auto& w : all) out.push_back({{"id", w.id}, {"version", w.version}, {"why", w.why}});
  return out;
}

// The catalogue of an answer, when one of the keys signed it.
Result<Contents> opened(std::string_view answer, const std::vector<std::string>& keys) {
  const auto j = json::parse(answer, nullptr, false);
  const auto text = base::json_str(j, "catalogue");
  const auto signature = base::json_str(j, "signature");
  if (std::ranges::none_of(keys, [&](const auto& k) { return base::signed_by(k, text, signature); })) {
    return fail("library", "the catalogue is not signed with the key of the library, nothing was brought");
  }
  return contents_of(text);
}

std::string file_of(const Node& n) { return fmt::format("blocks/{}/{}.zip", n.full_name(), n.version); }

bool is_text(const std::string& s) {
  try {
    (void)json(s).dump();
    return true;
  } catch (const json::exception&) {
    return false;
  }
}

Result<std::string> packed(const Node& n) {
  std::map<std::string, std::string> files{{std::string(kCard), n.card}};
  for (const auto& [path, text] : n.files) {
    if (!inside(path)) return fail("library", fmt::format("{}: the library has no file with the name '{}'", n.id, path));
    files[path] = text;
  }
  for (const auto& [path, text] : files) {
    if (!is_text(text)) return fail("library", fmt::format("{}: {} is no text in UTF-8", n.id, path));
  }
  auto archive = base::zip_text(files);
  if (archive.size() > kMostBlock) return fail("library", fmt::format("{} is larger than a block of the library", n.id));
  if (const auto back = base::read_zip(archive, kMostInside); !back) return fail("library", fmt::format("{} cannot be handed in: {}", n.id, back.error().message));
  return archive;
}

// What a person or a site reads of a block before it is brought: enough to draw its card and to find it.
json told(const Node& n, const std::string& date) {
  json out{{"purpose", n.purpose}, {"ru", n.ru}, {"group", n.group}, {"languages", n.languages()}, {"rights", json::array()}};
  for (const auto& r : n.rights) out["rights"].push_back(r.kind);
  out["date"] = date;
  out["takes"] = n.takes;
  out["find"] = n.find;
  out["bases"] = json::array();
  for (const auto& b : n.bases) out["bases"].push_back({{"id", b.id}, {"name", b.name}});
  if (!n.block) return out;
  auto functions = json::array();
  for (const auto& p : n.block->ports) functions.push_back(p.signature());
  out["functions"] = std::move(functions);
  out["guarantees"] = n.block->gives.size();
  out["promises"] = json::array();
  for (const auto& i : n.block->invs) out["promises"].push_back(i.text);
  out["promises_ru"] = json::array();
  for (const auto& [_, text] : n.gives_ru) out["promises_ru"].push_back(text);
  double noticed = 1;
  for (const auto& v : n.variants()) noticed = std::min(noticed, n.noticed(v));
  out["noticed"] = noticed;
  return out;
}

// Adds a node with its archive to the catalogue; false when this version is there already.
Result<bool> add(Contents& all, const Catalogue& c, const Node& n, const std::string& archive, const std::string& date) {
  if (const auto lacks = lacking(c, n); !lacks.empty()) return fail("library", fmt::format("{} lacks: {}", n.id, base::join(lacks, "; ")));
  if (all.gone(n.id, n.version)) return fail("library", fmt::format("version {} of {} was withdrawn: give it a higher version", n.version, n.id));
  const auto sum = base::sha256_hex(archive);
  for (const auto& b : all.blocks) {
    if (b.id != n.id) continue;
    if (b.name != n.full_name()) return fail("library", fmt::format("{} cannot be published as {}: the name is taken by {}", n.id, n.full_name(), b.name));
    if (b.version == n.version && b.sha256 == sum) return false;
    if (b.version >= n.version) {
      return fail("library", fmt::format("the library has version {} of {}, and what was published is never changed: give it a higher version", b.version, n.id));
    }
  }
  Entry e{.id = n.id, .name = n.full_name(), .version = n.version, .file = file_of(n), .sha256 = sum, .size = archive.size(), .all = told(n, date)};
  e.all.update({{"id", e.id}, {"name", e.name}, {"version", e.version}, {"file", e.file}, {"sha256", e.sha256}, {"size", e.size}});
  all.blocks.push_back(std::move(e));
  return true;
}

// A node of one's own, packed here; its archive, nothing when this version is there already.
Result<std::optional<std::string>> add(Contents& all, const Catalogue& c, const Node& n, const std::string& date) {
  auto archive = packed(n);
  if (!archive) return std::unexpected(archive.error());
  const auto added = add(all, c, n, *archive, date);
  if (!added) return std::unexpected(added.error());
  if (!*added) return std::nullopt;
  return std::optional(std::move(*archive));
}

Result<Contents> of_site(const fs::path& site, const std::string& key, int after) {
  std::error_code none;
  if (!fs::exists(site / kCatalogue, none)) return Contents{.serial = after};
  const auto text = base::read_file(site / kCatalogue);
  if (!text) return std::unexpected(text.error());
  auto all = opened(*text, {key});
  if (!all) return fail("library", fmt::format("{} was not signed with this key: the library goes on with the key it was begun with", (site / kCatalogue).generic_string()));
  return all;
}

// The files of the archive of a block.
Result<std::map<std::string, std::string>> files_of(const std::string& archive) {
  auto files = base::read_zip(archive, kMostInside);
  if (!files) return files;
  for (const auto& [path, text] : *files) {
    if (!inside(path) || !is_text(text)) return fail("library", fmt::format("no block has a file '{}'", path));
  }
  if (!files->contains(std::string(kCard))) return fail("library", fmt::format("the card is missing: {}", kCard));
  return files;
}

// The same, checked: the archive is the one the catalogue names, and the block is the one it speaks of.
Result<std::map<std::string, std::string>> unpacked(const Entry& e, const std::string& archive) {
  if (archive.size() != e.size || base::sha256_hex(archive) != e.sha256) return fail("library", "its file is not the one that was signed");
  auto out = files_of(archive);
  if (!out) return out;
  auto n = read_node(e.id, *out, e.name);
  if (!n) return fail("library", n.error().str() + " (a newer Karkas may read it)");
  if (n->version != e.version || n->full_name() != e.name) return fail("library", fmt::format("its card speaks of {} {}", n->full_name(), n->version));
  return out;
}

// Puts a block where the old one was; until the last step the old one is whole.
VoidResult lay(const fs::path& store, const std::string& id, const std::map<std::string, std::string>& files) {
  const auto fresh = store / fmt::format("new-{}-{}", id, base::current_pid());
  std::error_code ec;
  fs::remove_all(fresh, ec);
  for (const auto& [path, text] : files) {
    if (auto w = base::write_file(fresh / fs::path(path), text); !w) {
      fs::remove_all(fresh, ec);
      return w;
    }
  }
  const auto place = store / "blocks" / id;
  fs::create_directories(place.parent_path(), ec);
  fs::remove_all(place, ec);
  fs::rename(fresh, place, ec);
  if (!ec) return {};
  const auto why = ec.message();
  fs::remove_all(fresh, ec);
  return fail("library", fmt::format("{} cannot be written: {}", place.generic_string(), why));
}

json state_of(const fs::path& store) {
  const auto text = base::read_file(store / kState);
  auto j = json::parse(text.value_or("{}"), nullptr, false);
  return j.is_object() ? j : json::object();
}

// "https://library.example" without a line at its end; an error for one that is not encrypted.
Result<std::string> address_of(std::string address) {
  while (address.ends_with("/")) address.pop_back();
  if (address.starts_with("https://") || address.starts_with("http://127.0.0.1:") || address.starts_with("http://localhost:")) return address;
  return fail("library", fmt::format("the address of the library begins with https://, this one is '{}': [shop] library of karkas.toml", address));
}

VoidResult withdraw(Contents& all, const std::vector<Withdrawn>& versions) {
  for (const auto& w : versions) {
    const bool there = std::ranges::any_of(all.blocks, [&](const auto& b) { return b.id == w.id && b.version == w.version; });
    if (!there || all.gone(w.id, w.version)) return fail("library", fmt::format("the library has no version {} of {}", w.version, w.id));
    if (base::trim(w.why).empty()) return fail("library", fmt::format("say why {} {} is withdrawn: whoever took it reads it", w.id, w.version));
    all.withdrawn.push_back(w);
  }
  return {};
}

VoidResult has_what_it_takes(const Contents& all, const Node& n) {
  const auto offered = all.newest();
  for (const auto& t : n.takes) {
    if (!offered.contains(t)) return fail("library", fmt::format("{} takes {}, and the library does not have it: publish both", n.id, t));
  }
  return {};
}

// A node where the one of its name was; by name, as find() needs them.
void put_in(Catalogue& c, Node n) {
  std::erase_if(c.nodes, [&](const Node& x) { return x.id == n.id; });
  c.nodes.insert(std::ranges::upper_bound(c.nodes, n.id, {}, &Node::id), std::move(n));
}

VoidResult all_hold(const Holds& holds, const Catalogue& then, const std::vector<std::string>& fresh) {
  for (const auto& id : fresh) {
    const auto* n = then.find(id);
    if (n == nullptr || !holds) continue;
    if (auto h = holds(then, *n); !h) return h;
  }
  return {};
}

struct Signed {
  std::string catalogue, signature;
};
Result<Signed> sealed(const Contents& all, const std::string& date, const std::string& secret) {
  json inner{{"format", kFormat}, {"serial", all.serial}, {"date", date}, {"licence", "MIT"}, {"blocks", json::array()}, {"withdrawn", as_json(all.withdrawn)}, {"words", all.words}};
  for (const auto& b : all.blocks) inner["blocks"].push_back(b.all);
  auto text = base::dump_json(inner);
  auto signature = base::sign(secret, text);
  if (!signature) return std::unexpected(signature.error());
  return Signed{.catalogue = std::move(text), .signature = std::move(*signature)};
}

// A folder that is gone when the work is done.
struct Workshop {
  fs::path dir = fs::temp_directory_path() / fmt::format("karkas-release-{}", base::new_secret().substr(0, 16));
  Workshop() { clear(); }
  Workshop(const Workshop&) = delete;
  Workshop& operator=(const Workshop&) = delete;
  ~Workshop() { clear(); }
  void clear() const {
    std::error_code ec;
    fs::remove_all(dir, ec);
  }
};

}  // namespace

const std::vector<std::string>& library_keys() {
  static const std::vector<std::string> keys{"6b0e97cf9c04867f6709b1fbd9e86139e3c837460292fd2ae352ad6d8401148b"};
  return keys;
}

Result<Published> publish(const Catalogue& c, const PublishOptions& o) {
  const auto key = base::public_key(o.secret);
  if (!key) return std::unexpected(key.error());
  auto all = of_site(o.site, *key, o.after);
  if (!all) return std::unexpected(all.error());

  Published out{.serial = all->serial, .blocks = {}, .changed = false};
  std::map<std::string, std::string> files;
  std::vector<const Node*> nodes;
  for (const auto& id : o.nodes) {
    const auto n = node_named(c, id);
    if (!n) return std::unexpected(n.error());
    auto text = add(*all, c, **n, o.date);
    if (!text) return std::unexpected(text.error());
    nodes.push_back(*n);
    if (!*text) continue;
    files[file_of(**n)] = std::move(**text);
    out.blocks.push_back(fmt::format("{} {}", (*n)->full_name(), (*n)->version));
  }
  if (const auto w = withdraw(*all, o.withdraw); !w) return std::unexpected(w.error());
  for (const auto* n : nodes) {
    if (const auto t = has_what_it_takes(*all, *n); !t) return std::unexpected(t.error());
  }
  if (files.empty() && o.withdraw.empty()) return out;
  if (o.holds && !files.empty()) {
    Catalogue then{.nodes = {}, .words = c.words, .problems = {}, .withdrawn = {}, .types = c.types};
    std::vector<std::string> fresh;
    for (const auto& [id, e] : all->newest()) {
      const auto here = files.find(e->file);
      if (here != files.end()) fresh.push_back(id);
      const auto text = here != files.end() ? Result<std::string>(here->second) : base::read_file(o.site / e->file);
      if (!text) return std::unexpected(text.error());
      const auto parts = unpacked(*e, *text);
      if (!parts) return std::unexpected(parts.error());
      auto n = read_node(id, *parts, e->name);
      if (!n) return std::unexpected(n.error());
      put_in(then, std::move(*n));
    }
    if (const auto h = all_hold(o.holds, then, fresh); !h) return std::unexpected(h.error());
  }

  all->serial = ++out.serial;
  if (!o.nodes.empty()) all->words = project::write_words(c.words.own());
  const auto text = sealed(*all, o.date, o.secret);
  if (!text) return std::unexpected(text.error());
  for (const auto& [file, content] : files) {
    if (auto w = base::write_file(o.site / file, content); !w) return std::unexpected(w.error());
  }
  // The last one: until it is there nobody hears of the others.
  if (auto w = base::write_file(o.site / kCatalogue, base::dump_json({{"signature", text->signature}, {"catalogue", text->catalogue}}) + "\n"); !w) return std::unexpected(w.error());
  out.changed = true;
  return out;
}

namespace {

// What update() does, by whoever holds the lock of the store.
Result<Updated> brought(const Get& get, const fs::path& store, const UpdateOptions& o) {
  const auto address = address_of(o.address);
  if (!address) return std::unexpected(address.error());
  const auto answer = get(fmt::format("{}/{}", *address, kCatalogue), kMostCatalogue);
  if (!answer) return fail(answer.error().code, "the library cannot be read, the blocks on this computer stay: " + answer.error().message);
  const auto all = opened(*answer, o.keys);
  if (!all) return std::unexpected(all.error());
  auto state = state_of(store);
  if (all->serial < number(state, "serial")) {
    return fail("library", fmt::format("the address gave an older catalogue ({}) than the last one ({}), nothing was changed", all->serial, number(state, "serial")));
  }
  // From here on the store is seen to be a library, also when this ends before it is done.
  std::error_code ec;
  if (!fs::exists(store / kState, ec)) {
    if (auto w = base::write_file(store / kState, "{}\n"); !w) return std::unexpected(w.error());
  }

  Updated out{.serial = all->serial, .date = all->date, .added = {}, .renewed = {}, .removed = {}, .problems = {}};
  const auto had = state.value("blocks", json::object());
  json have = json::object();
  const auto newest = all->newest();
  struct Wanted {
    const Entry* e;
    bool there;
    VoidResult done;
  };
  std::vector<Wanted> wanted;
  for (const auto& [id, e] : newest) {
    const auto before = had.is_object() ? had.find(id) : had.end();
    const bool there = before != had.end() && fs::is_directory(store / "blocks" / id, ec);
    if (there) have[id] = *before;
    if (!there || base::json_str(*before, "sha256") != e->sha256) wanted.push_back({e, there, {}});
  }
  const auto bring = [&](const Entry& e) -> VoidResult {
    if (!plain(e.id, "") || !inside(e.file)) return fail("library", "the catalogue names no block and no file with it");
    if (e.size > kMostBlock) return fail("library", "it is larger than a block of the library");
    const auto text = get(fmt::format("{}/{}", *address, e.file), kMostBlock);
    if (!text) return std::unexpected(text.error());
    const auto files = unpacked(e, *text);
    if (!files) return std::unexpected(files.error());
    return lay(store, e.id, *files);
  };
  std::atomic<std::size_t> next{0};
  const auto work = [&] {
    for (auto i = next++; i < wanted.size(); i = next++) wanted[i].done = bring(*wanted[i].e);
  };
  {
    std::vector<std::jthread> others;
    for (std::size_t i = 1; i < std::min(wanted.size(), static_cast<std::size_t>(std::max(o.at_once, 1))); ++i) others.emplace_back(work);
    work();
  }
  for (const auto& [e, there, done] : wanted) {
    if (!done) {
      out.problems.push_back(fmt::format("{} {}: {}", e->id, e->version, done.error().message));
      continue;
    }
    have[e->id] = {{"name", e->name}, {"version", e->version}, {"sha256", e->sha256}};
    (there ? out.renewed : out.added).push_back(fmt::format("{} {}", e->id, e->version));
  }
  for (const auto& [id, was] : had.items()) {
    if (newest.contains(id) || !plain(id, "")) continue;
    fs::remove_all(store / "blocks" / id, ec);
    out.removed.push_back(fmt::format("{} {}", id, number(was, "version")));
  }

  if (!all->words.empty()) {
    if (auto w = base::write_file(store / "blocks" / project::kWordsFile, all->words); !w) return std::unexpected(w.error());
  }
  const json now{{"serial", all->serial}, {"date", all->date}, {"blocks", have}, {"withdrawn", as_json(all->withdrawn)}};
  if (auto w = base::write_file(store / kState, base::dump_json(now, 1) + "\n"); !w) return std::unexpected(w.error());
  return out;
}

// Blocks a person or a repository put there would be written over.
VoidResult may_fill(const fs::path& store) {
  std::error_code ec;
  if (fs::exists(store / kState, ec) || !fs::exists(store / "blocks", ec)) return {};
  return fail("library", fmt::format("the blocks in {} were not brought from the library, they stay as they are", store.generic_string()));
}

Result<Updated> bring_and_note(const Get& get, const fs::path& store, const UpdateOptions& o, std::chrono::seconds every) {
  auto out = brought(get, store, o);
  const auto rest = out && out->problems.empty() ? every : std::min(every, kAfterFailure);
  const json looked{{"address", o.address}, {"until", base::unix_now() + rest.count()}, {"error", out ? "" : out.error().message}};
  (void)base::write_file(store / kLooked, base::dump_json(looked) + "\n");  // where it cannot be written it is asked again, no more
  return out;
}

constexpr std::chrono::seconds kEvery = std::chrono::minutes(10);

}  // namespace

Result<Updated> update(const Get& get, const fs::path& store, const UpdateOptions& o) {
  if (const auto may = may_fill(store); !may) return std::unexpected(may.error());
  const base::FileLock lock(store / "lock");  // the window, the chat and an agent may all want the same at once
  return bring_and_note(get, store, o, kEvery);
}

Result<Updated> freshen(const Get& get, const fs::path& store, const UpdateOptions& o, std::chrono::seconds every) {
  if (const auto may = may_fill(store); !may) return std::unexpected(may.error());
  const base::FileLock lock(store / "lock");
  const auto looked = json::parse(base::read_file(store / kLooked).value_or(""), nullptr, false);
  if (looked.is_object() && base::json_str(looked, "address") == o.address) {
    const auto until = looked.value("until", json()).is_number_integer() ? looked["until"].get<std::int64_t>() : 0;
    const auto now = base::unix_now();
    if (now < until && until <= now + every.count()) {  // one that lies further ahead comes from a clock that was wrong
      if (const auto why = base::json_str(looked, "error"); !why.empty()) return fail("library", why);
      const auto state = state_of(store);
      return Updated{.serial = number(state, "serial"), .date = base::json_str(state, "date"), .added = {}, .renewed = {}, .removed = {}, .problems = {}};
    }
  }
  return bring_and_note(get, store, o, every);
}

Result<std::string> unpack(const std::string& archive, const fs::path& folder) {
  if (archive.size() > kMostBlock) return fail("library", "it is larger than a block of the library");
  const auto files = files_of(archive);
  if (!files) return std::unexpected(files.error());
  std::string id;
  for (const auto& line : base::split(files->at(std::string(kCard)), '\n', false)) {
    if (line.starts_with("@node")) id = base::trim(std::string_view(line).substr(5));
    if (!id.empty()) break;
  }
  if (!plain(id, "")) return fail("library", "its card names no block: @node <name>");
  if (const auto n = read_node(id, *files, id); !n) return std::unexpected(n.error());
  for (const auto& [path, content] : *files) {
    if (auto w = base::write_file(folder / id / fs::path(path), content); !w) return std::unexpected(w.error());
  }
  return id;
}

Result<std::string> bundle(const Catalogue& library, const Node& n) {
  if (const auto lacks = lacking(library, n); !lacks.empty()) return fail("library", fmt::format("{} lacks: {}", n.id, base::join(lacks, "; ")));
  return packed(n);
}

Result<Released> release(Catalogue c, const Get& get, const Post& post, const ReleaseOptions& o) {
  const auto key = base::public_key(o.secret);
  if (!key) return std::unexpected(key.error());
  const auto address = address_of(o.address);
  if (!address) return std::unexpected(address.error());
  // The catalogue is read once: what is continued is what this computer has just compared with the last one it knew.
  const auto last = get(fmt::format("{}/{}", *address, kCatalogue), kMostCatalogue);
  if (!last) return fail(last.error().code, "the library cannot be read, nothing was signed: " + last.error().message);
  const Get here = [&](const std::string& url, std::size_t most) { return url.ends_with(fmt::format("/{}", kCatalogue)) ? last : get(url, most); };
  if (const auto u = update(here, o.store, {.address = *address, .keys = {*key}}); !u) return std::unexpected(u.error());
  auto all = opened(*last, {*key});
  if (!all) return std::unexpected(all.error());
  Catalogue known;  // what the library has now
  add_library(known, o.store);
  add_library(c, o.store);

  Released out{.serial = all->serial, .blocks = {}, .left = {}};
  json files = json::object();
  auto then = known;
  then.words = c.words;
  then.types = c.types;
  std::vector<std::string> fresh;
  for (const auto& id : o.nodes) {
    const auto n = node_named(c, id);
    if (!n) return std::unexpected(n.error());
    auto text = add(*all, c, **n, o.date);
    if (!text) return std::unexpected(text.error());
    if (const auto t = has_what_it_takes(*all, **n); !t) return std::unexpected(t.error());
    if (!*text) continue;
    files[file_of(**n)] = base::base64(**text);
    out.blocks.push_back(fmt::format("{} {}", (*n)->full_name(), (*n)->version));
    put_in(then, **n);
    fresh.push_back((*n)->id);
  }
  if (const auto h = all_hold(o.holds, then, fresh); !h) return std::unexpected(h.error());
  if (const auto w = withdraw(*all, o.withdraw); !w) return std::unexpected(w.error());

  const auto list = get(fmt::format("{}/api/approved", *address), kMostCatalogue);
  if (!list) return std::unexpected(list.error());
  const auto approved = json::parse(*list, nullptr, false);
  if (!approved.is_array()) return fail("library", "the address does not say what was approved");
  const Workshop work;
  for (const auto& a : approved) {
    Entry e{.id = {}, .name = base::json_str(a, "name"), .version = number(a, "version"), .file = {}, .sha256 = base::json_str(a, "sha256"), .size = static_cast<std::size_t>(std::max(0, number(a, "size"))), .all = {}};
    e.id = e.name.substr(e.name.find('/') + 1);
    // Whether it may be signed: every check before the person is asked, nothing is kept of one that fails.
    const auto take = [&]() -> VoidResult {
      if (!plain(e.id, "") || !plain(e.sha256, "") || e.size > kMostBlock) return fail("library", "the address names no block with it");
      const auto text = get(fmt::format("{}/api/approved/{}", *address, e.sha256), kMostBlock);
      if (!text) return std::unexpected(text.error());
      const auto parts = unpacked(e, *text);
      if (!parts) return std::unexpected(parts.error());
      const auto n = read_node(e.id, *parts, e.name);
      if (!n) return std::unexpected(n.error());
      auto next = *all;
      const auto added = add(next, c, *n, *text, o.date);
      if (!added) return std::unexpected(added.error());
      if (!*added) return fail("library", "the library has it already");
      if (const auto t = has_what_it_takes(next, *n); !t) return t;
      if (const auto l = lay(work.dir, e.id, *parts); !l) return l;
      if (!o.agree || !o.agree({.node = *n, .before = known.find(e.id), .code = work.dir / "blocks" / e.id, .sha256 = e.sha256})) return fail("library", "it was not agreed to");
      all = std::move(next);
      files[file_of(*n)] = base::base64(*text);
      out.blocks.push_back(fmt::format("{} {}", e.name, e.version));
      add_folder(c, work.dir / "blocks");  // another one may take it
      return {};
    };
    if (const auto t = take(); !t) out.left.push_back(fmt::format("{} {}: {}", e.name, e.version, t.error().message));
  }
  if (files.empty() && o.withdraw.empty()) return out;

  all->serial = ++out.serial;
  if (!o.nodes.empty()) all->words = project::write_words(c.words.own());
  const auto text = sealed(*all, o.date, o.secret);
  if (!text) return std::unexpected(text.error());
  if (const auto sent = post(fmt::format("{}/api/release", *address), base::dump_json({{"signature", text->signature}, {"catalogue", text->catalogue}, {"files", files}})); !sent) {
    return fail(sent.error().code, "the library did not take the new catalogue, everything stays as it was: " + sent.error().message);
  }
  return out;
}

std::string to_text(const Updated& u) {
  auto text = fmt::format("the library of {}", u.date);
  std::string more;
  const auto line = [&](const char* what, const std::vector<std::string>& items) {
    if (!items.empty()) more += fmt::format("  {}: {}\n", what, base::join(items, ", "));
  };
  line("new", u.added);
  line("newer version", u.renewed);
  line("gone", u.removed);
  for (const auto& p : u.problems) more += fmt::format("  not brought: {}\n", p);
  return text + (more.empty() ? ": nothing new\n" : "\n" + more);
}

std::string to_json(const Updated& u) {
  return base::dump_json({{"serial", u.serial}, {"date", u.date}, {"added", u.added}, {"renewed", u.renewed}, {"removed", u.removed}, {"problems", u.problems}});
}

Updated updated_from(std::string_view text) {
  const auto j = json::parse(text, nullptr, false);
  const auto lines = [&](const char* key) {
    std::vector<std::string> out;
    for (const auto& x : list_of(j, key)) out.push_back(x.is_string() ? x.get<std::string>() : "");
    return out;
  };
  return {.serial = number(j, "serial"), .date = base::json_str(j, "date"), .added = lines("added"), .renewed = lines("renewed"), .removed = lines("removed"), .problems = lines("problems")};
}

std::string waiting_json(const Waiting& w) {
  auto blocks = json::array();
  for (const auto& b : w.blocks) {
    blocks.push_back({{"name", b.name}, {"version", b.version}, {"before", b.before}, {"sha256", b.sha256}, {"purpose", b.purpose}, {"ru", b.ru}, {"rights", b.rights}, {"files", b.files}, {"changed", b.changed}, {"tests", b.tests}, {"by", b.by}, {"adds", b.adds}, {"touched", b.touched}});
  }
  return base::dump_json({{"blocks", blocks}, {"left", w.left}, {"done", w.done}});
}

Waiting waiting_from(std::string_view text) {
  const auto j = json::parse(text, nullptr, false);
  const auto lines = [](const json& in, const char* key) {
    std::vector<std::string> out;
    for (const auto& x : list_of(in, key)) out.push_back(x.is_string() ? x.get<std::string>() : "");
    return out;
  };
  Waiting out{.blocks = {}, .left = lines(j, "left"), .done = lines(j, "done")};
  for (const auto& b : list_of(j, "blocks")) {
    out.blocks.push_back({.name = base::json_str(b, "name"), .version = number(b, "version"), .before = number(b, "before"), .sha256 = base::json_str(b, "sha256"), .purpose = base::json_str(b, "purpose"),
                          .ru = base::json_str(b, "ru"), .rights = lines(b, "rights"), .files = number(b, "files"), .changed = number(b, "changed"), .tests = base::json_str(b, "tests"),
                          .by = base::json_str(b, "by"), .adds = lines(b, "adds"), .touched = lines(b, "touched")});
  }
  return out;
}

std::vector<News> news(const std::vector<project::Block>& blocks, const Catalogue& c) {
  std::vector<News> out;
  for (const auto& b : blocks) {
    const auto from = b.from_shop();
    if (!from || from->version == 0) continue;
    News x{.block = b.id, .node = from->node, .version = from->version, .newer = 0, .withdrawn = ""};
    if (const auto* n = c.find(from->node); n != nullptr && n->version > from->version) x.newer = n->version;
    for (const auto& w : c.withdrawn) {
      if (w.id == from->node && w.version == from->version) x.withdrawn = w.why;
    }
    if (x.newer != 0 || !x.withdrawn.empty()) out.push_back(std::move(x));
  }
  return out;
}

std::string to_text(const News& n) {
  auto text = n.block + ":";
  if (!n.withdrawn.empty()) text += fmt::format(" version {} of {} was withdrawn: {}", n.version, n.node, n.withdrawn);
  if (n.newer != 0) text += fmt::format("{0} the library has version {1} of {2}, this is version {3}: karkas shop renew {4}", n.withdrawn.empty() ? "" : ".", n.newer, n.node, n.version, n.block);
  return text;
}

}  // namespace kk::shop
