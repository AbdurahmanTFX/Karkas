#pragma once
// Pins (docs/adr/0059): standing instructions on a block for whoever works in it, the AI included.
// <block folder>/pins.ksl for a block, pins.ksl next to project.ksl for the project; no approval needed.
#include <cstddef>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/project/schema.hpp"

namespace kk::project {

struct PinEntry {
  int n = 0;            // P<n>, unique in its file
  std::string by;       // who pinned it ("me" when one person works alone)
  std::string since;    // YYYY-MM-DD
  bool nested = false;  // also for the blocks inside a group
  std::string until;    // "T-NNNN" (unpinned when it closes), "YYYY-MM-DD" or ""
  std::string text;     // one line
  std::string tool;     // a project command (relative path) the agents of the block may run (docs/adr/0068), or ""
  int line = 0;         // where the record starts in its file
};

inline constexpr std::size_t kMaxPins = 5;
inline constexpr std::size_t kMaxPinText = 400;

// The pins file of `block` ("" or "root" = the project).
std::filesystem::path pins_file(const Schema& schema, std::string_view block);

Result<std::vector<PinEntry>> parse_pins(std::string_view text, std::string_view file);
std::string write_pins(const std::vector<PinEntry>& pins);
// No file: no pins.
Result<std::vector<PinEntry>> load_pins(const Schema& schema, std::string_view block);
// No pins: the file is removed.
VoidResult save_pins(const Schema& schema, std::string_view block, const std::vector<PinEntry>& pins);

// "<block>#P<n>"; "#P<n>" for the project.
std::string pin_ref(std::string_view block, int n);
// "<block>#P<n>", "#P<n>" or "root#P<n>" → (block, n), block "" for the project.
std::optional<std::pair<std::string, int>> parse_pin_ref(std::string_view ref);

// Why a text cannot be a pin ("" = it can): empty, more than one line, longer than kMaxPinText.
std::string pin_text_problem(std::string_view text);
// Adds a pin with the next free number (since = today when empty); fails over kMaxPins or on a bad text.
Result<PinEntry> add_pin(const Schema& schema, std::string_view block, PinEntry pin);
Result<PinEntry> edit_pin(const Schema& schema, std::string_view block, int n, std::string_view text);
VoidResult remove_pin(const Schema& schema, std::string_view block, int n);

struct ScopedPin {
  std::string block;  // "" = the project
  PinEntry pin;
};
// What an agent working on `block` gets ("" or "root" = the project): the block's own pins, then the
// nested pins of the groups above it (nearest first) and of the project. Unreadable files are skipped.
std::vector<ScopedPin> pins_for(const Schema& schema, std::string_view block);
// The context section of an agent ("" without pins).
std::string pinned_section(std::string_view block, const std::vector<ScopedPin>& pins);

// Removes every pin whose `until` is `ticket`; returns their refs.
std::vector<std::string> release_pins(const Schema& schema, std::string_view ticket);

// E11 (a pins file that does not parse), W10 (over kMaxPins or kMaxPinText), W11 (until names a closed
// ticket or a date before `today`), W13 (a pinned tool that is not an executable file inside the project).
// `ticket_closed` may be empty (then tickets are not looked at).
std::vector<Issue> check_pins(const Schema& schema, const std::function<bool(std::string_view)>& ticket_closed,
                              std::string_view today);

// Why a pinned tool cannot be run ("" = it can): not a relative path inside the project, missing, not executable.
std::string pin_tool_problem(const std::filesystem::path& root, std::string_view tool);

// Today as YYYY-MM-DD (UTC).
std::string today_date();

}  // namespace kk::project
