// .karkas/library.json: what the library laid into a project (docs/adr/0112).
#include <fmt/format.h>

#include <nlohmann/json.hpp>
#include <system_error>

#include "kk/base/hash.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "pieces.hpp"

namespace kk::shop {

namespace fs = std::filesystem;

namespace {

fs::path record_file(const fs::path& root) { return root / ".karkas" / "library.json"; }
std::string sum_of(const std::string& text) { return base::xxh3_hex(base::replace_all(text, "\r\n", "\n")); }  // git may change the ends of lines

}  // namespace

std::set<std::string> Received::paths() const {
  std::set<std::string> out;
  for (const auto& [path, sum] : files) out.insert(path);
  return out;
}

Record read_record(const fs::path& root) {
  Record out;
  const auto text = base::read_file(record_file(root));
  const auto j = text ? nlohmann::json::parse(*text, nullptr, false) : nlohmann::json();
  if (!j.is_object()) return out;
  for (const auto& [block, x] : j.items()) {
    if (!x.is_object()) continue;
    Received r{.node = base::json_str(x, "node"), .variant = base::json_str(x, "variant"), .card = base::json_str(x, "card"), .files = {}};
    if (const auto v = x.find("version"); v != x.end() && v->is_number_integer()) r.version = v->get<int>();
    if (const auto v = x.find("forced"); v != x.end() && v->is_number_integer()) r.forced = v->get<int>();
    if (const auto v = x.find("along"); v != x.end() && v->is_boolean()) r.along = v->get<bool>();
    if (const auto f = x.find("files"); f != x.end() && f->is_object()) {
      for (const auto& [path, sum] : f->items()) {
        if (sum.is_string() && base::is_within(root, root / path)) r.files[path] = sum.get<std::string>();
      }
    }
    out[block] = std::move(r);
  }
  return out;
}

VoidResult write_record(const fs::path& root, const Record& record) {
  if (record == read_record(root)) return {};
  auto j = nlohmann::json::object();
  for (const auto& [block, r] : record) {
    j[block] = {{"node", r.node}, {"version", r.version}, {"variant", r.variant}, {"card", r.card}, {"files", r.files}};
    if (r.along) j[block]["along"] = true;
    if (r.forced != 0) j[block]["forced"] = r.forced;
  }
  return base::write_file(record_file(root), base::dump_json(j, 1) + "\n");
}

Received received(const project::Schema& s, const project::Block& b, const Node& n, const std::string& variant) {
  Received r{.node = n.id, .variant = variant, .version = n.version, .along = came_along(b), .card = plain_card(card_of(s, n, b.id, variant)), .files = {}};
  for (const auto& [path, text] : files_in(s, b.id, n, variant)) r.files[path] = sum_of(text);
  return r;
}

Received as_it_stands(const fs::path& root, Received r) {
  for (auto& [path, sum] : r.files) {
    if (const auto there = base::read_file(root / path)) sum = sum_of(*there);
  }
  return r;
}

std::string changed_since(const fs::path& root, const Received& r) {
  for (const auto& [path, sum] : r.files) {
    const auto there = base::read_file(root / path);
    if (!there) return path + " is gone";
    if (sum_of(*there) != sum) return path + " was changed since it was taken";
  }
  return "";
}

}  // namespace kk::shop
