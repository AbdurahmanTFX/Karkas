#include "kk/models/mcp_queue.hpp"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fmt/format.h>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"

namespace kk::models {

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

// Written whole or not at all: the reader never sees half a file.
VoidResult write_atomic(const fs::path& path, const std::string& text) {
  auto tmp = path;
  tmp += ".tmp";
  if (auto r = base::write_file(tmp, text); !r) return r;
  std::error_code ec;
  fs::rename(tmp, path, ec);
  if (ec) return kk::fail("io", fmt::format("cannot write {}: {}", path.string(), ec.message()));
  return {};
}

}  // namespace

McpQueue::McpQueue(fs::path dir) : dir_(std::move(dir)) {}

std::vector<McpTurn> McpQueue::waiting() const {
  std::vector<McpTurn> out;
  std::error_code ec;
  auto dir = turns_dir();
  if (!fs::is_directory(dir, ec)) return out;
  for (const auto& e : fs::directory_iterator(dir, ec)) {
    auto name = e.path().filename().string();
    if (!name.ends_with(".meta.json")) continue;
    std::string id = name.substr(0, name.size() - std::string(".meta.json").size());
    if (fs::exists(dir / (id + ".resp.json"), ec) || fs::exists(dir / (id + ".failed"), ec)) continue;
    if (auto t = turn(id)) out.push_back(std::move(*t));
  }
  std::sort(out.begin(), out.end(), [](const McpTurn& a, const McpTurn& b) { return a.ts != b.ts ? a.ts < b.ts : a.id < b.id; });
  return out;
}

std::optional<McpTurn> McpQueue::turn(const std::string& id) const {
  auto text = base::read_file(turns_dir() / (id + ".meta.json"));
  if (!text) return std::nullopt;
  auto j = json::parse(*text, nullptr, false);
  if (!j.is_object()) return std::nullopt;
  McpTurn t;
  t.id = id;
  t.run = base::json_str(j, "run");
  t.ticket = base::json_str(j, "ticket");
  t.role = base::json_str(j, "role");
  t.block = base::json_str(j, "block");
  t.tier = base::json_str(j, "tier");
  t.model = base::json_str(j, "model");
  t.subagent = base::json_str(j, "subagent");
  t.client = base::json_str(j, "client");
  t.effort = base::json_str(j, "effort");
  t.seq = j.value("seq", 0);
  t.ts = j.value("ts", static_cast<std::int64_t>(0));
  std::error_code ec;
  auto taken = turns_dir() / (id + ".taken");
  if (fs::exists(taken, ec)) {
    t.taken = true;
    if (auto tt = base::read_file(taken)) t.taken_ts = std::atoll(tt->c_str());
  }
  return t;
}

Result<std::string> McpQueue::request(const std::string& id) const { return base::read_file(turns_dir() / (id + ".req.json")); }

void McpQueue::take(const std::string& id) const { (void)write_atomic(turns_dir() / (id + ".taken"), std::to_string(base::unix_now())); }

void McpQueue::release(const std::string& id) const {
  std::error_code ec;
  fs::remove(turns_dir() / (id + ".taken"), ec);
}

void McpQueue::fail(const std::string& id, const std::string& why) const { (void)write_atomic(turns_dir() / (id + ".failed"), why); }

std::optional<std::string> McpQueue::failure(const std::string& id) const {
  std::error_code ec;
  auto p = turns_dir() / (id + ".failed");
  if (!fs::exists(p, ec)) return std::nullopt;
  return base::read_file(p).value_or("the turn failed");
}

void McpQueue::pause_until(std::int64_t ts, const std::string& client) const {
  std::error_code ec;
  const auto file = dir_ / "paused" / (client.empty() ? std::string("any") : client);
  if (ts <= 0) {
    fs::remove(file, ec);
    return;
  }
  fs::create_directories(file.parent_path(), ec);
  (void)write_atomic(file, std::to_string(ts));
}

std::int64_t McpQueue::paused_until(const std::string& client) const {
  std::int64_t until = 0;
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(dir_ / "paused", ec)) {
    const auto name = e.path().filename().string();
    if (e.path().extension() == ".tmp" || (!client.empty() && name != client && name != "any")) continue;
    if (auto t = base::read_file(e.path())) until = std::max(until, static_cast<std::int64_t>(std::atoll(t->c_str())));
  }
  return until;
}

void McpQueue::allow_client() const {
  std::error_code ec;
  fs::create_directories(dir_, ec);
  (void)write_atomic(dir_ / "client_allowed", std::to_string(base::unix_now()));
}

std::int64_t McpQueue::client_allowed_at() const {
  auto t = base::read_file(dir_ / "client_allowed");
  return t ? std::atoll(t->c_str()) : 0;
}

VoidResult McpQueue::answer(const std::string& id, const std::string& answer_json) const {
  std::error_code ec;
  if (!fs::exists(turns_dir() / (id + ".req.json"), ec)) return kk::fail("mcp", "no turn " + id + " waits (answered already, or its run ended)");
  return write_atomic(turns_dir() / (id + ".resp.json"), answer_json);
}

VoidResult McpQueue::put(const McpTurn& meta, const std::string& request_json) const {
  std::error_code ec;
  fs::create_directories(turns_dir(), ec);
  json m = {{"run", meta.run},     {"ticket", meta.ticket}, {"role", meta.role},         {"block", meta.block},
            {"tier", meta.tier},   {"model", meta.model},   {"subagent", meta.subagent}, {"seq", meta.seq},
            {"ts", meta.ts}};
  if (!meta.client.empty()) m["client"] = meta.client;
  if (!meta.effort.empty()) m["effort"] = meta.effort;
  if (auto r = write_atomic(turns_dir() / (meta.id + ".req.json"), request_json); !r) return r;
  return write_atomic(turns_dir() / (meta.id + ".meta.json"), base::dump_json(m));
}

std::optional<std::string> McpQueue::response(const std::string& id) const {
  std::error_code ec;
  auto p = turns_dir() / (id + ".resp.json");
  if (!fs::exists(p, ec)) return std::nullopt;
  auto text = base::read_file(p);
  if (!text) return std::nullopt;
  return *text;
}

void McpQueue::remove(const std::string& id) const {
  std::error_code ec;
  for (const char* ext : {".meta.json", ".req.json", ".taken", ".resp.json", ".failed"}) fs::remove(turns_dir() / (id + ext), ec);
}

}  // namespace kk::models
