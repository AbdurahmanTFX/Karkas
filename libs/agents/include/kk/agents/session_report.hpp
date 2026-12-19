#pragma once
// What the headless session of an AI client wrote when it ended: its words, tokens and cost, and why it failed - a
// limit of the plan, a refusal, no connection.
#include <cstdint>
#include <string>
#include <string_view>

namespace kk::agents {

// What a client's headless session wrote to its stdout, as a result line of Claude Code ("type":"result"): its last words, its
// tokens, its model and cost when it names them. Claude Code's own line as it is; Antigravity, Gemini CLI, Qwen Code,
// Codex and OpenCode in their JSON formats; "" when it reported nothing (docs/adr/0090, 0091).
std::string session_result(const std::string& output);

// What a result line of Claude Code says at its end: of an error the first line (its last one is "Message ID: ..."), of an
// answer the last one; "" when the line is none.
std::string answer_of(const std::string& result_line);

// Why a session failed, from what it wrote to stderr: its last line that is not empty, without terminal colours,
// at most 200 characters ("" when it wrote nothing). OpenCode on a model that is gone: "Error: Model ... deprecated."
std::string error_line(std::string_view text);

// The client's own short text of an error line with JSON ("short_error":"..."), else the whole line.
std::string short_error(std::string_view error_line);

// The text of a session's result line when it ended on the usage limit, empty otherwise.
std::string usage_limit(const std::string& result_line);

// The text of a session's result line when the model's safeguards refused the turn ("Sonnet 5.5's
// safeguards flagged this message ... change your model"), empty otherwise. The run then goes on at
// once with the next tier's model (Endless Sky's C3 run 5: Sonnet refused a fix worker's turn twice,
// Opus served it); the try does not count.
std::string refusal(const std::string& result_line);

// The same in the result line of a Claude Code session, which says it there and nothing on stderr ("API Error: Can't reach the
// API server ... (EAI_AGAIN)", docs/adr/0086); "" for every other end.
std::string connection_failed(const std::string& result_line);

// The line of a session's stderr that says its client has no connection ("no such host", "ECONNREFUSED", "network
// issue"), "" when none does.
std::string network_lost(std::string_view text);

// The error of a session that ended on the limit of its client's subscription or API ("RESOURCE_EXHAUSTED (code
// 429): Individual quota reached ... Resets in 2h1m39s", "429 Too Many Requests", "rate limit"), from its error
// line: the client's own short text when it gives one, "" for any other failure (ADR 0083).
std::string quota_reached(std::string_view error_line);

// In how many seconds that limit resets, as its text says ("Resets in 2h1m39s", "try again in 20s"); 0 = not said.
std::int64_t quota_reset_s(std::string_view text);

// The same for a text that names the time of the day, as Claude Code does ("resets 8:20pm (Asia/Bishkek)", "resets Dec
// 21, 9am"), from `now` (unix seconds) by the clock of this computer, whose zone Claude Code names; 0 = not said.
std::int64_t clock_reset_s(std::string_view text, std::int64_t now);

}  // namespace kk::agents
