#include "kk/project/conversation.hpp"

#include <array>
#include <nlohmann/json.hpp>
#include <string_view>
#include <system_error>
#include <utility>

#include "kk/base/error.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"

namespace kk::project {

namespace fs = std::filesystem;
using json = nlohmann::json;
using Kind = ConversationLine::Kind;

namespace {

constexpr std::array<std::pair<Kind, std::string_view>, 7> kKinds = {{{Kind::User, "user"},
                                                                      {Kind::Progress, "progress"},
                                                                      {Kind::Log, "log"},
                                                                      {Kind::Said, "said"},
                                                                      {Kind::Result, "result"},
                                                                      {Kind::Error, "error"},
                                                                      {Kind::Info, "info"}}};

std::string_view name_of(Kind kind) {
  for (const auto& [k, name] : kKinds) {
    if (k == kind) return name;
  }
  return "info";
}

Kind kind_of(std::string_view name) {
  for (const auto& [k, n] : kKinds) {
    if (n == name) return k;
  }
  return Kind::Info;
}

}  // namespace

fs::path conversation_file(const fs::path& root) { return root / ".karkas" / "chat.jsonl"; }

std::vector<ConversationLine> load_conversation(const fs::path& root) {
  std::vector<ConversationLine> out;
  const auto text = base::read_file(conversation_file(root));
  if (!text) return out;
  for (const auto& line : base::split(*text, '\n')) {
    const auto j = json::parse(line, nullptr, false);
    if (!j.is_object() || !j.contains("text") || !j["text"].is_string()) continue;
    ConversationLine l{kind_of(base::json_str(j, "kind")), base::json_str(j, "text"), base::json_str(j, "mode"), base::json_str(j, "ticket"), 0,
                       base::json_str(j, "scope"), base::json_str(j, "agent")};
    if (j.contains("ts") && j["ts"].is_number()) l.ts = j["ts"].get<std::int64_t>();
    out.push_back(std::move(l));
  }
  return out;
}

VoidResult add_to_conversation(const fs::path& root, const ConversationLine& line) {
  json j = {{"kind", name_of(line.kind)}, {"text", line.text}, {"ts", line.ts != 0 ? line.ts : base::unix_now()}};
  if (!line.mode.empty()) j["mode"] = line.mode;
  if (!line.ticket.empty()) j["ticket"] = line.ticket;
  if (!line.scope.empty()) j["scope"] = line.scope;
  if (!line.agent.empty()) j["agent"] = line.agent;
  return base::append_file(conversation_file(root), base::dump_json(j) + "\n");
}

void clear_conversation(const fs::path& root) {
  std::error_code ec;
  fs::remove(conversation_file(root), ec);
}

}  // namespace kk::project
