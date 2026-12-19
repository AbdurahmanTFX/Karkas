#include "feed.hpp"

#include <fstream>
#include <nlohmann/json.hpp>

#include "kk/llm/mcp_queue.hpp"

#include "kk/core/json_text.hpp"

namespace kk::gui {

namespace {

using json = nlohmann::json;

std::int64_t num(const json& j, const char* k) {
  if (!j.is_object() || !j.contains(k) || !j[k].is_number()) return 0;
  return j[k].get<std::int64_t>();
}

// The arguments of a tool call as a person reads them: the path of a file tool, the block of a
// dispatch with its reason, otherwise compact JSON.
std::string args_text(const std::string& name, const json& in) {
  if (!in.is_object()) return in.dump();
  if (name == "read_file" || name == "list_dir") {
    std::string s = core::json_text(in, "path");
    if (in.contains("offset") || in.contains("limit")) s += " [" + core::json_text(in, "offset") + "+" + core::json_text(in, "limit") + "]";
    return s.empty() ? "." : s;
  }
  if (name == "write_file") return core::json_text(in, "path") + " (" + std::to_string(core::json_text(in, "content").size()) + " bytes)\n" + core::json_text(in, "content");
  if (name == "edit_file") return core::json_text(in, "path") + "\n- " + core::json_text(in, "old") + "\n+ " + core::json_text(in, "new");
  if (name == "grep") return "/" + core::json_text(in, "pattern") + "/ in " + (core::json_text(in, "path").empty() ? "." : core::json_text(in, "path"));
  if (name == "dispatch") return "→ " + core::json_text(in, "block") + " (" + core::json_text(in, "difficulty") + "): " + core::json_text(in, "why");
  if (name == "report") {
    std::string s = core::json_text(in, "status");
    for (const char* k : {"cause", "fix", "files", "tests", "api"}) {
      auto v = core::json_text(in, k);
      if (!v.empty()) s += std::string("\n") + k + ": " + v;
    }
    if (auto p = core::json_text(in, "proposal"); !p.empty()) s += "\nproposal:\n" + p;
    return s;
  }
  if (name == "propose_change") return core::json_text(in, "reason") + "\n" + core::json_text(in, "diff");
  if (name == "ask") return core::json_text(in, "block") + ": " + core::json_text(in, "question");
  if (name == "answer") return core::json_text(in, "text");
  if (name == "close" || name == "escalate") return core::json_text(in, "verdict") + (core::json_text(in, "note").empty() ? "" : " " + core::json_text(in, "note"));
  return in.dump();
}

}  // namespace

void feed_line(FeedRun& run, const std::string& line) {
  auto j = json::parse(line, nullptr, false);
  if (!j.is_object()) return;
  auto type = core::json_text(j, "type");
  if (type == "run_start") {
    run.ticket = core::json_text(j, "ticket");
    run.role = core::json_text(j, "role");
    run.block = core::json_text(j, "block");
    run.model = core::json_text(j, "model");
    run.tier = core::json_text(j, "tier");
    run.attempt = static_cast<int>(num(j, "attempt"));
    run.start = num(j, "ts");
    return;
  }
  if (type == "run_end") {
    run.end = num(j, "ts");
    run.outcome = core::json_text(j, "outcome");
    run.cost = j.value("cost_usd", 0.0);
    run.in_tokens = num(j, "input_tokens");
    run.out_tokens = num(j, "output_tokens");
    run.cache_read = num(j, "cache_read_tokens");
    return;
  }
  if (type != "step") return;
  auto kind = core::json_text(j, "kind");
  const json& d = j.contains("data") ? j["data"] : json::object();
  FeedStep base;
  base.n = static_cast<int>(num(j, "n"));
  base.ts = num(j, "ts");
  if (kind == "start") {
    run.task = core::json_text(d, "task");
    FeedStep s = base;
    s.kind = FeedStep::Kind::Start;
    s.title = core::json_text(d, "role");
    s.text = run.task;
    run.steps.push_back(std::move(s));
  } else if (kind == "response") {
    std::int64_t out = d.contains("usage") ? num(d["usage"], "output") : 0;
    std::int64_t reasoning = d.contains("usage") ? num(d["usage"], "reasoning") : 0;
    bool first = true;
    for (const auto& c : d.value("content", json::array())) {
      FeedStep s = base;
      if (first) {
        s.out_tokens = out;
        s.reasoning_tokens = reasoning;
        first = false;
      }
      auto t = core::json_text(c, "type");
      if (t == "reasoning" || t == "thinking") {
        s.kind = FeedStep::Kind::Think;
        s.text = core::json_text(c, t == "thinking" ? "thinking" : "text");
      } else if (t == "text") {
        s.kind = FeedStep::Kind::Text;
        s.text = core::json_text(c, "text");
      } else if (t == "tool_use") {
        s.kind = FeedStep::Kind::Call;
        s.title = core::json_text(c, "name");
        s.text = args_text(s.title, c.contains("input") ? c["input"] : json::object());
      } else {
        continue;
      }
      if (s.text.empty() && s.kind != FeedStep::Kind::Call) continue;
      run.steps.push_back(std::move(s));
    }
  } else if (kind == "tool") {
    FeedStep s = base;
    s.kind = FeedStep::Kind::Result;
    s.title = core::json_text(d, "name");
    s.text = core::json_text(d, "result");
    s.error = d.value("is_error", false);
    run.steps.push_back(std::move(s));
  } else if (kind == "end") {
    FeedStep s = base;
    s.kind = FeedStep::Kind::End;
    s.title = core::json_text(d, "outcome");
    s.text = core::json_text(d, "terminal");
    run.steps.push_back(std::move(s));
  } else if (kind == "error") {
    FeedStep s = base;
    s.kind = FeedStep::Kind::Error;
    s.text = core::json_text(d, "message");
    run.steps.push_back(std::move(s));
  } else if (kind == "cancelled") {
    FeedStep s = base;
    s.kind = FeedStep::Kind::Cancelled;
    s.text = core::json_text(d, "message");
    run.steps.push_back(std::move(s));
  }
}

const FeedRun& JournalFeed::load(const std::string& journal) {
  auto& e = cache_[journal];
  e.run.journal = journal;
  auto path = dir_ / journal;
  std::error_code ec;
  auto size = std::filesystem::file_size(path, ec);
  if (ec || size <= e.offset) return e.run;  // nothing new (or gone)
  std::ifstream in(path, std::ios::binary);
  if (!in) return e.run;
  in.seekg(static_cast<std::streamoff>(e.offset));
  std::string chunk(static_cast<std::size_t>(size - e.offset), '\0');
  in.read(chunk.data(), static_cast<std::streamsize>(chunk.size()));
  chunk.resize(static_cast<std::size_t>(in.gcount()));
  e.offset += chunk.size();
  std::string buf = std::move(e.partial) + chunk;
  e.partial.clear();
  std::size_t pos = 0;
  while (true) {
    auto nl = buf.find('\n', pos);
    if (nl == std::string::npos) {
      e.partial = buf.substr(pos);  // completed by a later append
      break;
    }
    if (nl > pos) feed_line(e.run, buf.substr(pos, nl - pos));
    pos = nl + 1;
  }
  return e.run;
}

const llm::McpTurn* waiting_turn(const std::vector<llm::McpTurn>& waiting, std::string_view journal) {
  for (const auto& t : waiting) {
    if (t.run == journal && !t.taken) return &t;
  }
  return nullptr;
}

}  // namespace kk::gui
