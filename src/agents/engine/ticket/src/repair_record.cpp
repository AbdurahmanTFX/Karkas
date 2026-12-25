#include "repair_record.hpp"

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <fmt/format.h>
#include <map>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "kk/agents/step_text.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/line_diff.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/project/model.hpp"
#include "kk/project/page.hpp"
#include "kk/project/project_files.hpp"
#include "kk/project/tickets.hpp"

namespace kk::agents {

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

constexpr std::size_t kLongest = 1U << 20;  // longer files are only compared, not kept
constexpr std::size_t kLooks = 12 * 1024;   // of what came of the looks: the last ones

std::string hash_of(std::string_view bytes) { return fmt::format("{:016x}", base::fnv1a64(bytes)); }

bool is_utf8(std::string_view s) {
  for (std::size_t i = 0; i < s.size();) {
    const auto c = static_cast<unsigned char>(s[i]);
    const std::size_t more = c < 0x80U ? 0 : c >= 0xC2U && c < 0xE0U ? 1 : (c & 0xF0U) == 0xE0U ? 2 : c >= 0xF0U && c < 0xF5U ? 3 : s.size();
    if (more >= s.size() - i) return false;
    for (std::size_t k = 1; k <= more; ++k) {
      if ((static_cast<unsigned char>(s[i + k]) & 0xC0U) != 0x80U) return false;
    }
    i += more + 1;
  }
  return true;
}

// The bytes of a file as text JSON can hold; nullopt: it is none, or too long. An old one-byte encoding is read as Latin-1: its letters look
// wrong, its lines still compare.
std::optional<std::string> text_of(std::string_view bytes) {
  if (bytes.size() > kLongest || base::contains(bytes, std::string_view("\0", 1))) return std::nullopt;
  if (is_utf8(bytes)) return std::string(bytes);
  std::string out;
  for (const char ch : bytes) {
    const auto c = static_cast<unsigned char>(ch);
    if (c < 0x80U) {
      out += ch;
    } else {
      out += static_cast<char>(0xC0U | (c >> 6U));
      out += static_cast<char>(0x80U | (c & 0x3FU));
    }
  }
  return out;
}

// The files a repair of the block may change, from the project root: its code and data, no tests.
std::vector<std::string> files_of(const project::Schema& s, const project::Block& b) {
  std::vector<std::string> out;
  if (b.external()) {
    out = b.file_list();
  } else {
    for (const auto& f : project::flat_block_files(s, b)) out.push_back(base::rel_str(s.root, f));
  }
  std::erase_if(out, [](const std::string& f) { return project::is_test_source(fs::path(f)); });
  return out;
}

fs::path folder(const fs::path& root) { return root / ".karkas" / "cache" / "before"; }

}  // namespace

RepairRecord::RepairRecord(const fs::path& root, const std::string& ticket) : root_(root), file_(folder(root) / (ticket + ".json")) {
  const auto text = base::read_file(file_);
  if (!text) return;
  const auto j = json::parse(*text, nullptr, false);
  if (!j.is_object()) return;
  began_ = true;
  for (const auto& b : sarr(j, "blocks")) blocks_.insert(b);
  tests_ = sarr(j, "tests");
  said_ = sget(j, "said");
  author_ = sget(j, "author");
  looks_ = sget(j, "looks");
  how_ = sget(j, "how");
  at_ = sget(j, "at");
  stood_ = sget(j, "stood");
  if (j.contains("waiting") && j["waiting"].is_array()) {
    for (const auto& l : j["waiting"]) waiting_.push_back({sget(l, "key"), sget(l, "text"), {}, 0});
  }
  if (!j.contains("files") || !j["files"].is_object()) return;
  for (const auto& [path, was] : j["files"].items()) files_[path] = {sget(was, "block"), sget(was, "hash"), sget(was, "text"), was.is_object() && was.contains("text")};
}

void RepairRecord::keep(const project::Schema& s, const std::vector<std::string>& blocks) {
  bool more = !std::exchange(began_, true);
  for (const auto& id : blocks) {
    const auto* b = s.find(id);
    if (b == nullptr || !b->has_code() || !blocks_.insert(id).second) continue;
    more = true;
    for (const auto& f : files_of(s, *b)) {
      const auto bytes = base::read_file(root_ / f);
      if (!bytes) continue;
      auto text = text_of(*bytes);
      files_[f] = {id, hash_of(*bytes), text.value_or(""), text.has_value()};
    }
  }
  if (more) save();
}

void RepairRecord::settle(const project::Schema& s) {
  std::set<std::string> changed;
  for (const auto& c : changes(s)) changed.insert(c.block);
  if (changed == blocks_) return;
  blocks_ = std::move(changed);
  std::erase_if(files_, [&](const auto& f) { return !blocks_.contains(f.second.block); });
  save();
}

std::vector<RepairRecord::Change> RepairRecord::changes(const project::Schema& s) const {
  std::vector<Change> out;
  std::map<std::string, std::string> now;  // the files there are, by path -> block
  for (const auto& id : blocks_) {
    const auto* b = s.find(id);
    if (b == nullptr) continue;
    for (auto& f : files_of(s, *b)) now.emplace(std::move(f), id);
  }
  for (const auto& [f, was] : files_) {  // it was removed, or its card names it no more
    if (s.find(was.block) != nullptr) now.emplace(f, was.block);
  }
  for (const auto& [f, block] : now) {
    const auto bytes = base::read_file(root_ / f);
    const auto was = files_.find(f);
    const bool fresh = was == files_.end();
    const auto hash = bytes ? hash_of(*bytes) : std::string();
    if (hash == (fresh ? std::string() : was->second.hash)) continue;
    const auto text = bytes ? text_of(*bytes) : std::optional<std::string>("");
    std::string diff;
    if (!text || (!fresh && !was->second.shown)) diff = fmt::format("{}; it is no text, or too long to be shown\n", !bytes ? "removed" : fresh ? "new" : "changed");
    else diff = std::string(!bytes ? "(removed)\n" : fresh ? "(new)\n" : "") + base::line_diff(fresh ? std::string() : was->second.text, *text);
    out.push_back({f, block, std::move(diff), hash});
  }
  return out;
}

void RepairRecord::add_tests(const std::vector<std::string>& files) {
  for (const auto& f : files) {
    if (std::ranges::find(tests_, f) == tests_.end()) tests_.push_back(f);
  }
  std::erase_if(tests_, [&](const std::string& f) {
    std::error_code ec;
    return !fs::is_regular_file(root_ / f, ec);
  });
  save();
}

void RepairRecord::written_by(const std::string& tier) {
  author_ = tier;
  save();
}

void RepairRecord::add_look(const std::string& what) {
  looks_ += "- " + what + "\n";
  while (looks_.size() > kLooks) {  // the first of them goes
    const auto next = looks_.find("\n- ");
    if (next == std::string::npos) break;
    looks_.erase(0, next + 1);
  }
  save();
}

namespace {

std::string mark_of(const std::vector<RepairRecord::Change>& changes) {
  std::string all;
  for (const auto& c : changes) all += c.file + " " + c.now + "\n";
  return hash_of(all);
}

}  // namespace

void RepairRecord::waits(const std::vector<project::ResultLine>& lines, const std::string& said) {
  waiting_ = lines;
  said_ = said;
  how_.clear();
  save();
}

void RepairRecord::broke(const std::string& block, const std::string& how) {
  at_ = block;
  how_ = how;
  waiting_.clear();
  save();
}

void RepairRecord::stands(const std::vector<Change>& changes) {
  stood_ = mark_of(changes);
  how_.clear();
  waiting_.clear();
  save();
}

bool RepairRecord::stood(const std::vector<Change>& changes) const { return !stood_.empty() && stood_ == mark_of(changes); }

void RepairRecord::forget() {
  std::error_code ec;
  fs::remove(file_, ec);
}

void RepairRecord::drop_closed(const fs::path& root, const project::TicketStore& tickets) {
  std::vector<fs::path> gone;
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(folder(root), ec)) {
    const auto t = tickets.load(e.path().stem().string());
    if (!t || t->status.value == "closed") gone.push_back(e.path());
  }
  for (const auto& f : gone) fs::remove(f, ec);
}

void RepairRecord::save() const {
  json files = json::object();
  for (const auto& [path, was] : files_) {
    files[path] = {{"block", was.block}, {"hash", was.hash}};
    if (was.shown) files[path]["text"] = was.text;
  }
  json waiting = json::array();
  for (const auto& l : waiting_) waiting.push_back({{"key", l.key}, {"text", l.text}});
  const json j = {{"blocks", blocks_}, {"files", std::move(files)}, {"tests", tests_}, {"waiting", std::move(waiting)}, {"said", said_},
                  {"author", author_}, {"looks", looks_},           {"at", at_},       {"how", how_},                   {"stood", stood_}};
  (void)base::write_file(file_, base::dump_json(j));
}

}  // namespace kk::agents
