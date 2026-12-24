#include "kk/models/chat.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <nlohmann/json.hpp>

#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/platform.hpp"
#include "kk/models/metrics.hpp"
#include "kk/models/tokens.hpp"
#include "kk/project/config.hpp"
#include "kk/project/model.hpp"
#include "kk/project/project_files.hpp"
#include "kk/project/schema.hpp"

namespace kk::models {

using json = nlohmann::json;

namespace {

std::int64_t num(const json& j, const char* key) {
  auto it = j.find(key);
  return it != j.end() && it->is_number_integer() ? it->get<std::int64_t>() : 0;
}

// A line the user wrote: no result of a tool, nothing the program put in.
bool from_user(const json& j) {
  if (j.value("isMeta", false) || j.value("isSidechain", false) || !j.contains("message") || !j["message"].is_object()) return false;
  const auto& m = j["message"];
  if (!m.contains("content")) return false;
  const auto& c = m["content"];
  if (c.is_string()) return true;
  return c.is_array() && std::none_of(c.begin(), c.end(), [](const json& b) { return b.is_object() && b.value("type", "") == "tool_result"; });
}

}  // namespace

std::int64_t ChatUsage::mean() const { return steps == 0 ? 0 : (tokens.input + tokens.cache_read + tokens.cache_write()) / steps; }

Result<ChatUsage> chat_usage(const fs::path& transcript) {
  std::ifstream in(transcript, std::ios::binary);
  if (!in) return kk::fail("chat", "cannot read " + transcript.string());
  ChatUsage u;
  u.file = transcript;
  std::string last_id;
  Tokens last;  // of the step `last_id`: its lines repeat it, the last one is final
  auto close_step = [&] {
    if (last_id.empty()) return;
    u.tokens += last;
    ++u.steps;
    u.size = last.input + last.cache_read + last.cache_write();
    if (u.steps == 1) u.first = u.size;
    last_id.clear();
  };
  for (std::string line; std::getline(in, line);) {
    // A log has megabytes of tool results: only the lines that count are parsed.
    const bool step = line.find("\"type\":\"assistant\"") != std::string::npos;
    if (!step && (line.find("\"tool_result\"") != std::string::npos || line.find("\"type\":\"user\"") == std::string::npos)) continue;
    auto j = json::parse(line, nullptr, false);
    if (!j.is_object()) continue;
    if (j.value("type", "") == "user") {
      if (!from_user(j)) continue;
      close_step();
      u.size_before = u.size;
      continue;
    }
    if (j.value("type", "") != "assistant" || j.value("isSidechain", false) || !j.contains("message") || !j["message"].is_object()) continue;
    const auto& m = j["message"];
    if (!m.contains("usage") || !m["usage"].is_object()) continue;
    const auto& x = m["usage"];
    const auto model = m.value("model", "");
    if (model == "<synthetic>") continue;  // a message of the program, no call
    const auto id = m.value("id", "");
    if (id != last_id) close_step();
    last_id = id.empty() ? "?" : id;
    u.model = model;
    last = Tokens{};
    last.input = num(x, "input_tokens");
    last.output = num(x, "output_tokens");
    last.cache_read = num(x, "cache_read_input_tokens");
    const auto written = num(x, "cache_creation_input_tokens");
    if (auto c = x.find("cache_creation"); c != x.end() && c->is_object()) last.cache_write_1h = num(*c, "ephemeral_1h_input_tokens");
    last.cache_write_5m = std::max<std::int64_t>(0, written - last.cache_write_1h);
  }
  close_step();
  std::error_code ec;
  if (auto t = fs::last_write_time(transcript, ec); !ec) {
    u.at = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::clock_cast<std::chrono::system_clock>(t).time_since_epoch()).count();
  }
  return u;
}

fs::path chats_dir(const fs::path& root, const fs::path& claude_home) {
  fs::path home = claude_home;
  if (home.empty()) {
    const char* dir = std::getenv("CLAUDE_CONFIG_DIR");
    home = dir != nullptr && *dir != '\0' ? fs::path(dir) : base::home_dir() / ".claude";
  }
  std::string name = root.string();
  for (auto& c : name) {
    if (std::isalnum(static_cast<unsigned char>(c)) == 0) c = '-';
  }
  return home / "projects" / name;
}

std::vector<ChatUsage> project_chats(const fs::path& root, const fs::path& claude_home, std::size_t max) {
  std::vector<std::pair<fs::file_time_type, fs::path>> files;
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(chats_dir(root, claude_home), ec)) {
    if (e.path().extension() == ".jsonl") files.emplace_back(e.last_write_time(ec), e.path());
  }
  std::sort(files.rbegin(), files.rend());
  std::vector<ChatUsage> out;
  for (const auto& [_, f] : files) {
    if (out.size() >= max) break;
    if (auto u = chat_usage(f); u && u->steps > 0) out.push_back(std::move(*u));
  }
  return out;
}

std::string chat_line(const project::Config& cfg, const ChatUsage& u) {
  auto out = fmt::format("{} steps, {} tokens a step, now {}; {} read from the cache, {} written, {} output", u.steps, short_count(u.mean()), short_count(u.size),
                         short_count(u.tokens.cache_read), short_count(u.tokens.cache_write()), short_count(u.tokens.output));
  if (auto usd = cost_usd(cfg, "anthropic", u.model, u.tokens)) out += fmt::format(", ${:.2f}", *usd);
  return out;
}

std::string chat_hint(const project::Config& cfg, const ChatUsage& u) {
  const auto limit = static_cast<std::int64_t>(cfg.chat_tokens);
  if (limit <= 0) return {};
  auto stage = [&](std::int64_t size) { return size < limit ? 0 : 1 + (size - limit) / std::max<std::int64_t>(1, limit / 2); };
  if (stage(u.size) <= stage(u.size_before)) return {};
  return fmt::format("Karkas: this chat is {} tokens now, and every step sends all of it again (a new chat started with {}). When the task at hand is done, "
                     "type /clear: the new chat gets where the work stands by itself (karkas now).",
                     short_count(u.size), short_count(u.first));
}

std::string read_hint(const project::Config& cfg, const fs::path& root, const fs::path& file, bool part) {
  if (part || cfg.read_bytes <= 0 || !project::is_code_file(file)) return {};
  std::error_code ec;
  const auto size = fs::file_size(file, ec);
  if (ec || size <= static_cast<std::uintmax_t>(cfg.read_bytes) || !base::is_within(base::normalize(root), base::normalize(file))) return {};
  auto schema = project::load_schema(root);
  if (!schema) return {};
  const auto rel = base::rel_str(root, base::normalize(file));
  std::string block;
  std::size_t longest = 0;
  for (const auto& b : schema->blocks) {
    const bool listed = std::any_of(b.files.begin(), b.files.end(), [&](const project::FilesDecl& f) {
      return std::find(f.paths.begin(), f.paths.end(), rel) != f.paths.end();
    });
    if (listed || (!b.dir.empty() && rel.starts_with(b.dir + "/") && b.dir.size() >= longest)) {
      block = b.id;
      longest = b.dir.size();
      if (listed) break;
    }
  }
  if (block.empty()) return {};
  return fmt::format("{} is {} KB, about {} tokens that every later step of this chat sends again. Read the piece you need: kk_code(block=\"{}\", "
                     "name=\"<function or class>\") (karkas code {} <name>; without a name it lists them), or Read with offset and limit.",
                     rel, size / 1024, short_count(static_cast<std::int64_t>(size / 4)), block, block);
}

}  // namespace kk::models
