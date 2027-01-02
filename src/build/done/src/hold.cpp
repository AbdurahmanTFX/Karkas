#include "kk/build/hold.hpp"

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <nlohmann/json.hpp>
#include <optional>
#include <set>
#include <vector>

#include "chats.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/text.hpp"
#include "kk/build/done.hpp"
#include "kk/edit/snapshot.hpp"

namespace kk::build {

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

constexpr std::size_t kLabel = 80;

json said(std::string_view input) {
  auto j = json::parse(input, nullptr, false);
  return j.is_object() ? j : json::object();
}

// The files of the program that are others since a snapshot.
std::vector<std::string> changed_files(const fs::path& root, const std::string& since) {
  std::vector<std::string> out;
  const auto c = edit::changed_since(root, since);
  if (!c) return out;
  for (const auto* list : {&c->added, &c->edited, &c->removed}) std::ranges::copy_if(*list, std::back_inserter(out), edit::is_of_the_program);
  return out;
}

// Whether the chat `id` is behind any change since a snapshot, by what it did since that time. When nobody knows what it did, it is.
bool did_it(const fs::path& root, const std::string& id, const Chat& chat, const std::string& since, std::int64_t at) {
  const auto files = changed_files(root, since);
  if (files.empty()) return false;
  const auto own = acts_of(chat.transcript, root, at);
  if (!own.known || std::ranges::any_of(files, [&](const auto& f) { return own.files.contains(f); })) return true;
  if (!own.may) return false;
  std::set<std::string> of_others;
  for (const auto& [_, other] : other_chats(root, id)) of_others.merge(acts_of(other.transcript, root, at).files);
  return std::ranges::any_of(files, [&](const auto& f) { return !of_others.contains(f); });
}

std::string to_person(const std::string& text) { return json{{"systemMessage", "Karkas: " + text}}.dump(-1, ' ', false, json::error_handler_t::replace); }

}  // namespace

Hold hold(const HoldInput& in) {
  if (!in.tool || !in.changed || in.passed || in.asked) return Hold::Go;
  return in.held < kMostHeld ? Hold::Keep : Hold::Tell;
}

std::string message_came(const fs::path& root, std::string_view input) {
  const auto j = said(input);
  const auto id = base::json_str(j, "session_id");
  if (id.empty()) return {};
  const auto prompt = std::string(base::trim(base::json_str(j, "prompt")));
  const auto snapshot = edit::take_snapshot(root, base::truncate_utf8(prompt.substr(0, prompt.find('\n')), kLabel), id);
  if (!snapshot) return to_person("the project could not be kept before this message, so karkas undo would go back further than to it: " + snapshot.error().message);
  const auto old = load_chat(root, id);
  const auto now = base::unix_now();
  Chat c{snapshot->id, now, snapshot->id, now, 0, base::json_str(j, "transcript_path")};
  // What the last message left open is still the work: it is not "there before" for the next one.
  if (old && !old->began.empty()) c.began = old->began, c.began_at = old->began_at;
  save_chat(root, id, c);
  return {};
}

std::string turn_ends(const fs::path& root, const project::Config& cfg, std::string_view input) {
  const auto j = said(input);
  const auto id = base::json_str(j, "session_id");
  auto chat = id.empty() || !cfg.tool() ? std::nullopt : load_chat(root, id);
  if (!chat || chat->since.empty()) return {};
  if (const auto file = base::json_str(j, "transcript_path"); !file.empty()) chat->transcript = file;
  const auto nothing_open = [&] {
    if (chat->began.empty()) return;
    chat->began.clear();
    save_chat(root, id, *chat);
  };
  HoldInput in{.tool = true, .changed = did_it(root, id, *chat, chat->since, chat->at), .held = chat->held};
  if (!in.changed) {
    if (chat->began == chat->since || (!chat->began.empty() && !did_it(root, id, *chat, chat->began, chat->began_at))) nothing_open();
    return {};
  }
  if (chat->began.empty()) {  // it went on after a turn that left nothing open
    chat->began = chat->since;
    chat->began_at = chat->at;
    save_chat(root, id, *chat);
  }
  const auto last = last_done(root);
  const auto now = edit::fingerprint(root);
  const bool of_now = last && last->checked && now && last->fingerprint == *now;
  in.passed = of_now && last->missing.empty();
  const auto acts = acts_of(chat->transcript, root, chat->at);
  in.asked = acts.known ? acts.asks : last && !last->ask.empty() && last->at >= chat->at;
  const auto what = hold(in);
  if (in.passed) nothing_open();
  if (what == Hold::Go) return {};
  const auto missing = of_now ? to_text(*last) : std::string();
  if (what == Hold::Tell) {
    return to_person(missing.empty() ? "files were changed, and nobody checked whether the program works (karkas done)" : "the work ended and is not done. " + missing);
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
