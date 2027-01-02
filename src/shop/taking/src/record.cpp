// .karkas/library.json: what the library laid into a project (docs/adr/0112).
#include <fmt/format.h>

#include <charconv>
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

// A name that is no UTF-8 cannot stand in JSON: each byte of it that is no ASCII is written as %e9, among `named`.
constexpr const char* kNamed = "files_named_in_bytes";

bool can_be_json(const std::string& name) { return nlohmann::json::parse(base::dump_json(name)) == name; }

std::string in_bytes(const std::string& name) {
  std::string out;
  for (const char c : name) {
    const auto byte = static_cast<unsigned char>(c);
    out += byte > 127 || c == '%' ? fmt::format("%{:02x}", byte) : std::string(1, c);
  }
  return out;
}

std::string from_bytes(const std::string& said) {
  std::string out;
  for (std::size_t i = 0; i < said.size(); ++i) {
    unsigned byte = 0;
    const auto* at = said.data() + i + 1;
    if (said[i] == '%' && i + 2 < said.size() && std::from_chars(at, at + 2, byte, 16).ptr == at + 2) {
      out += static_cast<char>(byte);
      i += 2;
    } else {
      out += said[i];
    }
  }
  return out;
}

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
    for (const auto* list : {"files", kNamed}) {
      const auto f = x.find(list);
      if (f == x.end() || !f->is_object()) continue;
      for (const auto& [said, sum] : f->items()) {
        const auto path = list == kNamed ? from_bytes(said) : said;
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
    j[block] = {{"node", r.node}, {"version", r.version}, {"variant", r.variant}, {"card", r.card}, {"files", nlohmann::json::object()}};
    for (const auto& [path, sum] : r.files) {
      if (can_be_json(path)) j[block]["files"][path] = sum;
      else j[block][kNamed][in_bytes(path)] = sum;
    }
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
