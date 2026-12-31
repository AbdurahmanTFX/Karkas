#include "store.hpp"

#include <algorithm>
#include <cctype>
#include <nlohmann/json.hpp>
#include <optional>
#include <set>
#include <system_error>

#include "kk/base/hash.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"

namespace kk::edit {

using json = nlohmann::json;

namespace {

bool is_id(const std::string& s) { return s.size() >= 6 && s.starts_with("S-") && std::all_of(s.begin() + 2, s.end(), [](unsigned char c) { return std::isdigit(c) != 0; }); }

std::pair<std::size_t, std::string> by_number(const std::string& id) { return {id.size(), id}; }

bool is_utf8(const std::string& s) {
  try {
    (void)json(s).dump();
    return true;
  } catch (const json::exception&) {
    return false;
  }
}

}  // namespace

bool can_keep(const std::string& path) {
  if (path.empty() || path.find('\\') != std::string::npos || path.find('\0') != std::string::npos) return false;
  const fs::path p(path);
  if (p.is_absolute() || p.has_root_name()) return false;
  if (std::ranges::any_of(p, [](const fs::path& part) { return part == ".." || part == "." || part == ".git"; })) return false;
  return is_utf8(path);  // the manifest is JSON: another name would come back as a different one
}

VoidResult Store::prepare(const fs::path& root) const {
  std::error_code ec;
  fs::create_directories(folder_ / "objects", ec);
  if (ec) return fail("snapshot", "cannot write to " + folder_.string() + ": " + ec.message());
  fs::permissions(folder_, fs::perms::owner_all, ec);
  if (!fs::exists(folder_ / "project.txt", ec)) return base::write_file(folder_ / "project.txt", root.string() + "\n");
  return {};
}

std::vector<std::string> Store::ids() const {
  std::vector<std::string> out;
  std::error_code ec;
  for (fs::directory_iterator it(folder_, ec), end; !ec && it != end; it.increment(ec)) {
    if (it->path().extension() == ".json" && is_id(it->path().stem().string())) out.push_back(it->path().stem().string());
  }
  std::ranges::sort(out, {}, by_number);
  return out;
}

Result<Manifest> Store::load(const std::string& id) const {
  if (!is_id(id)) return fail("snapshot", "'" + id + "' is no snapshot: karkas undo --list");
  const auto text = base::read_file(folder_ / (id + ".json"));
  if (!text) return fail("snapshot", "there is no snapshot " + id + ": karkas undo --list");
  Manifest m;
  try {
    const auto j = json::parse(*text);
    m.is = {id, j.value("label", ""), j.value("chat", ""), j.value("back_to", ""), j.value("at", std::int64_t{0}), 0, j.value("left_out", std::vector<std::string>{})};
    m.clock = j.value("clock", std::int64_t{0});
    for (const auto& f : j.at("files")) {
      const auto path = f.at("p").get<std::string>();
      if (!can_keep(path)) return fail("snapshot", id + " is damaged: it names " + path);
      Kept k{f.value("h", ""), f.value("s", std::uintmax_t{0}), f.value("m", std::int64_t{0}), f.value("x", false), f.value("o", -1), f.value("l", "")};
      if (k.link.empty() && (k.hash.empty() || !std::ranges::all_of(k.hash, [](unsigned char c) { return std::isxdigit(c) != 0; }))) return fail("snapshot", id + " is damaged at " + path);
      m.files.emplace(path, std::move(k));
    }
  } catch (const json::exception& e) {
    return fail("snapshot", id + " is damaged: " + e.what());
  }
  m.is.files = m.files.size();
  return m;
}

Result<Manifest> Store::load_or_next(const std::string& id) const {
  auto m = load(id);
  if (m || !is_id(id)) return m;
  for (const auto& next : ids()) {
    if (by_number(next) <= by_number(id)) continue;
    if (auto other = load(next)) return other;
  }
  return m;
}

bool Store::has(const Kept& k) const {
  std::error_code ec;
  return fs::file_size(object(k), ec) == k.size && !ec;
}

bool Store::intact(const Kept& k) const {
  const auto bytes = base::read_file(object(k));
  return bytes && base::xxh3_hex(*bytes) == k.hash;
}

VoidResult Store::save(const Manifest& m) const {
  json files = json::array();
  for (const auto& [path, k] : m.files) {
    json f = {{"p", path}, {"m", k.written}};
    if (!k.link.empty()) f["l"] = k.link;
    else f["h"] = k.hash, f["s"] = k.size;
    if (k.runs) f["x"] = true;
    if (k.mode >= 0) f["o"] = k.mode;
    files.push_back(std::move(f));
  }
  json j = {{"label", m.is.label}, {"chat", m.is.chat}, {"at", m.is.at}, {"clock", m.clock}, {"left_out", m.is.left_out}, {"files", std::move(files)}};
  if (!m.is.back_to.empty()) j["back_to"] = m.is.back_to;
  return base::write_file(folder_ / (m.is.id + ".json"), j.dump(-1, ' ', false, json::error_handler_t::replace));
}

VoidResult Store::keep(const std::string& hash, const std::string& bytes) const {
  const auto file = folder_ / "objects" / hash;
  std::error_code ec;
  if (fs::file_size(file, ec) == bytes.size() && !ec) return {};
  return base::write_file(file, bytes);
}

void Store::shorten(std::size_t most, const std::string& spare) const {
  const auto all = ids();
  if (all.size() <= most) return;
  std::vector<std::optional<Manifest>> held;
  for (const auto& id : all) {
    auto m = load(id);
    held.push_back(m ? std::optional(std::move(*m)) : std::nullopt);
  }
  const auto as_next = [&](std::size_t i) {
    if (i + 1 >= all.size() || !held[i] || !held[i + 1] || !held[i]->is.back_to.empty() || !held[i + 1]->is.back_to.empty()) return false;
    return std::ranges::equal(held[i]->files, held[i + 1]->files, [](const auto& a, const auto& b) { return a.first == b.first && a.second.same(b.second); });
  };
  std::vector<bool> gone(all.size());
  auto left = all.size();
  for (const bool any : {false, true}) {
    for (std::size_t i = 0; i < all.size() && left > most; ++i) {
      if (gone[i] || all[i] == spare || (!any && !as_next(i))) continue;
      gone[i] = true;
      --left;
    }
  }
  std::set<std::string> maybe, used;
  for (std::size_t i = 0; i < all.size(); ++i) {
    if (!held[i]) continue;
    for (const auto& [path, k] : held[i]->files) (gone[i] ? maybe : used).insert(k.hash);
  }
  std::error_code ec;
  for (std::size_t i = 0; i < all.size(); ++i) {
    if (gone[i]) fs::remove(folder_ / (all[i] + ".json"), ec);
  }
  for (const auto& hash : maybe) {
    if (!hash.empty() && !used.contains(hash)) fs::remove(folder_ / "objects" / hash, ec);
  }
}

}  // namespace kk::edit
