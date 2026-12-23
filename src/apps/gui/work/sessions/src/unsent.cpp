// The messages that wait their turn, kept until they went out (docs/adr/0099): .karkas/cache/unsent.json, never in git. Every window of
// the project writes its own there; what a window that is gone has left, the next one shows.
#include <algorithm>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <string>
#include <system_error>
#include <utility>

#include "kk/base/json_text.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/platform.hpp"
#include "kk/gui/chat.hpp"

namespace kk::gui {

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

fs::path file_of(const fs::path& root) { return root / ".karkas" / "cache" / "unsent.json"; }
// Held from the reading to the writing: another window has its messages in the same file.
fs::path lock_of(const fs::path& root) { return root / ".karkas" / "cache" / "unsent.lock"; }

json load(const fs::path& root) {
  const auto text = base::read_file(file_of(root));
  auto j = text ? json::parse(*text, nullptr, false) : json();
  return j.is_array() ? j : json::array();
}

void save(const fs::path& root, const json& list) {
  std::error_code ec;
  if (list.empty()) {
    fs::remove(file_of(root), ec);
  } else {
    (void)base::write_file(file_of(root), base::dump_json(list, 1) + "\n");
  }
}

int window_of(const json& j) { return j.contains("window") && j["window"].is_number_integer() ? j["window"].get<int>() : 0; }

}  // namespace

void Chat::take_left() {
  std::error_code ec;
  if (!fs::exists(file_of(root_), ec)) return;
  {
    const base::FileLock lock(lock_of(root_));
    json others = json::array();
    for (const auto& j : load(root_)) {
      const int window = window_of(j);
      if (window != base::current_pid() && base::pid_alive(window)) {
        others.push_back(j);
        continue;
      }
      Message m{.text = base::json_str(j, "text"), .scope = {}, .approve = base::json_str(j, "approve"), .held = true};
      if (const auto ticket = base::json_str(j, "ticket"); !ticket.empty()) m.scope = {ChatScope::Kind::Ticket, ticket};
      if (const auto block = base::json_str(j, "block"); !block.empty()) m.scope = {ChatScope::Kind::Block, block};
      if (!m.text.empty()) unsent_.push_back(std::move(m));
    }
    if (unsent_.empty()) return;
    save(root_, others);
  }
  keep_unsent();
}

void Chat::keep_unsent() const {
  std::error_code ec;
  if (unsent_.empty() && !fs::exists(file_of(root_), ec)) return;
  const base::FileLock lock(lock_of(root_));
  auto list = load(root_);
  std::erase_if(list.get_ref<json::array_t&>(), [](const json& j) { return window_of(j) == base::current_pid(); });
  for (const auto& m : unsent_) {
    json j = {{"window", base::current_pid()}, {"text", m.text}};
    if (!m.approve.empty()) j["approve"] = m.approve;
    if (m.scope.kind != ChatScope::Kind::Project) j[m.scope.kind == ChatScope::Kind::Block ? "block" : "ticket"] = m.scope.id;
    list.push_back(std::move(j));
  }
  save(root_, list);
}

}  // namespace kk::gui
