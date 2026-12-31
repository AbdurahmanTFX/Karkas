#include "store.hpp"

#include <algorithm>
#include <cctype>
#include <nlohmann/json.hpp>
#include <set>
#include <system_error>

#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"

namespace kk::edit {

using json = nlohmann::json;

namespace {

bool is_id(const std::string& s) { return s.size() >= 6 && s.starts_with("S-") && std::all_of(s.begin() + 2, s.end(), [](unsigned char c) { return std::isdigit(c) != 0; }); }

// A path that stays in the folder it is laid into.
bool stays_inside(const std::string& path) {
  if (path.empty() || path.find('\\') != std::string::npos || path.find('\0') != std::string::npos) return false;
  const fs::path p(path);
  if (p.is_absolute() || p.has_root_name()) return false;
  return std::ranges::none_of(p, [](const fs::path& part) { return part == ".." || part == "." || part == ".git"; });
}

}  // namespace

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
  std::ranges::sort(out, {}, [](const std::string& id) { return std::pair(id.size(), id); });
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
      if (!stays_inside(path)) return fail("snapshot", id + " is damaged: it names " + path);
      Kept k{f.value("h", ""), f.value("s", std::uintmax_t{0}), f.value("m", std::int64_t{0}), f.value("x", false), f.value("l", "")};
      if (k.link.empty() && (k.hash.empty() || !std::ranges::all_of(k.hash, [](unsigned char c) { return std::isxdigit(c) != 0; }))) return fail("snapshot", id + " is damaged at " + path);
      m.files.emplace(path, std::move(k));
    }
  } catch (const json::exception& e) {
    return fail("snapshot", id + " is damaged: " + e.what());
  }
  m.is.files = m.files.size();
  return m;
}

VoidResult Store::save(const Manifest& m) const {
  json files = json::array();
  for (const auto& [path, k] : m.files) {
    json f = {{"p", path}, {"m", k.written}};
    if (!k.link.empty()) f["l"] = k.link;
    else f["h"] = k.hash, f["s"] = k.size;
    if (k.runs) f["x"] = true;
    files.push_back(std::move(f));
  }
  json j = {{"label", m.is.label}, {"chat", m.is.chat}, {"at", m.is.at}, {"clock", m.clock}, {"left_out", m.is.left_out}, {"files", std::move(files)}};
  if (!m.is.back_to.empty()) j["back_to"] = m.is.back_to;
  return base::write_file(folder_ / (m.is.id + ".json"), j.dump(-1, ' ', false, json::error_handler_t::replace));
}

VoidResult Store::keep(const std::string& hash, const std::string& bytes) const {
  const auto file = folder_ / "objects" / hash;
  std::error_code ec;
  if (fs::exists(file, ec)) return {};
  return base::write_file(file, bytes);
}

void Store::shorten(std::size_t most, const std::string& spare) const {
  auto all = ids();
  std::vector<std::string> gone;
  for (std::size_t i = 0; all.size() - gone.size() > most && i < all.size(); ++i) {
    if (all[i] != spare) gone.push_back(all[i]);
  }
  if (gone.empty()) return;
  std::set<std::string> maybe, used;
  for (const auto& id : all) {
    const auto m = load(id);
    if (!m) continue;
    auto& into = std::ranges::contains(gone, id) ? maybe : used;
    for (const auto& [path, k] : m->files) into.insert(k.hash);
  }
  std::error_code ec;
  for (const auto& id : gone) fs::remove(folder_ / (id + ".json"), ec);
  for (const auto& hash : maybe) {
    if (!hash.empty() && !used.contains(hash)) fs::remove(folder_ / "objects" / hash, ec);
  }
}

}  // namespace kk::edit
