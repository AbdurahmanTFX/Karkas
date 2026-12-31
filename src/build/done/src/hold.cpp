#include "kk/build/hold.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cstdint>
#include <nlohmann/json.hpp>
#include <optional>
#include <system_error>

#include "kk/base/hash.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/build/done.hpp"
#include "kk/edit/snapshot.hpp"

namespace kk::build {

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

constexpr std::size_t kLabel = 80;
constexpr std::int64_t kForgotten = 14 * 24 * 60 * 60;  // seconds: a chat nobody wrote in for so long

std::int64_t number(const json& j, const char* key) { return j.contains(key) && j[key].is_number() ? j[key].get<std::int64_t>() : 0; }

// What is known of a chat, beside the snapshots.
struct Chat {
  std::string since;    // the snapshot of the last message
  std::int64_t at = 0;  // when it came
  int held = 0;
};

// The name of a chat comes from outside: its hash is the name of the file.
fs::path chat_file(const fs::path& root, const std::string& chat) { return edit::snapshot_folder(root) / ("chat-" + base::xxh3_hex(chat) + ".json"); }

std::optional<Chat> load_chat(const fs::path& root, const std::string& chat) {
  const auto text = base::read_file(chat_file(root, chat));
  const auto j = text ? json::parse(*text, nullptr, false) : json();
  if (!j.is_object()) return std::nullopt;
  return Chat{base::json_str(j, "since"), number(j, "at"), static_cast<int>(number(j, "held"))};
}

void save_chat(const fs::path& root, const std::string& chat, const Chat& c) {
  (void)base::write_file(chat_file(root, chat), json{{"since", c.since}, {"at", c.at}, {"held", c.held}}.dump() + "\n");
}

void forget_old_chats(const fs::path& root) {
  std::error_code ec;
  std::vector<fs::path> gone;
  for (const auto& e : fs::directory_iterator(edit::snapshot_folder(root), ec)) {
    const auto name = e.path().filename().string();
    if (!name.starts_with("chat-") || !name.ends_with(".json")) continue;
    const auto text = base::read_file(e.path());
    const auto j = text ? json::parse(*text, nullptr, false) : json();
    if (!j.is_object() || base::unix_now() - number(j, "at") > kForgotten) gone.push_back(e.path());
  }
  for (const auto& f : gone) fs::remove(f, ec);
}

json said(std::string_view input) {
  auto j = json::parse(input, nullptr, false);
  return j.is_object() ? j : json::object();
}

// Whether a file can make the program another one: no text about it and none of the records of Karkas.
bool of_the_program(const std::string& file) {
  if (file.starts_with(".karkas/")) return false;
  const auto ext = base::to_lower(fs::path(file).extension().string());
  return ext != ".md" && ext != ".txt" && ext != ".rst";
}

bool changed_the_program(const fs::path& root, const std::string& since) {
  const auto c = edit::changed_since(root, since);
  if (!c) return false;
  return std::ranges::any_of(c->added, of_the_program) || std::ranges::any_of(c->edited, of_the_program) || std::ranges::any_of(c->removed, of_the_program);
}

}  // namespace

Hold hold(const HoldInput& in) {
  if (!in.tool || !in.changed || in.passed || in.asked) return Hold::Go;
  return in.held < kMostHeld ? Hold::Keep : Hold::Tell;
}

void message_came(const fs::path& root, std::string_view input) {
  const auto j = said(input);
  const auto chat = base::json_str(j, "session_id");
  if (chat.empty()) return;
  const auto prompt = std::string(base::trim(base::json_str(j, "prompt")));
  const auto snapshot = edit::take_snapshot(root, base::truncate_utf8(prompt.substr(0, prompt.find('\n')), kLabel), chat);
  if (!snapshot) return;
  forget_old_chats(root);
  save_chat(root, chat, {snapshot->id, base::unix_now(), 0});
}

std::string turn_ends(const fs::path& root, const project::Config& cfg, std::string_view input) {
  const auto id = base::json_str(said(input), "session_id");
  auto chat = id.empty() || !cfg.tool() ? std::nullopt : load_chat(root, id);
  if (!chat || chat->since.empty()) return {};
  HoldInput in{.tool = true, .changed = changed_the_program(root, chat->since), .held = chat->held};
  if (!in.changed) return {};
  const auto last = last_done(root);
  const auto now = edit::fingerprint(root);
  const bool of_now = last && last->checked && now && last->fingerprint == *now;
  in.passed = of_now && last->missing.empty();
  in.asked = last && !last->ask.empty() && last->at >= chat->at;
  const auto what = hold(in);
  if (what == Hold::Go) return {};
  const auto missing = of_now ? to_text(*last) : std::string();
  if (what == Hold::Tell) {
    return json{{"systemMessage", missing.empty() ? "Karkas: files were changed, and nobody checked whether the program works (karkas done)"
                                                  : "Karkas: the work ended and is not done. " + missing}}
        .dump(-1, ' ', false, json::error_handler_t::replace);
  }
  ++chat->held;
  save_chat(root, id, *chat);
  return json{{"decision", "block"},
              {"reason", missing.empty() ? "You changed the program and nobody has looked whether it works: call kk_done(summary) and repair what it names. When only the "
                                           "user can decide how to go on, kk_done(ask) with the question, then ask."
                                         : "The work is not done yet. " + missing +
                                               "Repair this, then kk_done(summary) again. When only the user can decide, or the same thing failed three times: kk_done(ask)."}}
      .dump(-1, ' ', false, json::error_handler_t::replace);
}

}  // namespace kk::build
