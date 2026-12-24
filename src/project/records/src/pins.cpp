// Pins (docs/adr/0059).
#include "kk/project/pins.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <set>

#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/project/ksl.hpp"
#include "kk/project/schema.hpp"

namespace kk::project {

namespace fs = std::filesystem;

namespace {

std::string project_or(std::string_view block) { return block == "root" ? std::string() : std::string(block); }

std::optional<int> pin_number(std::string_view id) {
  if (id.size() < 2 || id[0] != 'P') return std::nullopt;
  int n = 0;
  auto [p, ec] = std::from_chars(id.data() + 1, id.data() + id.size(), n);
  if (ec != std::errc() || p != id.data() + id.size() || n <= 0) return std::nullopt;
  return n;
}

bool is_date(std::string_view s) {
  if (s.size() != 10 || s[4] != '-' || s[7] != '-') return false;
  for (std::size_t i = 0; i < s.size(); ++i) {
    if (i == 4 || i == 7) continue;
    if (s[i] < '0' || s[i] > '9') return false;
  }
  return true;
}

bool is_ticket(std::string_view s) { return s.size() > 2 && s.starts_with("T-"); }

}  // namespace

fs::path pins_file(const Schema& schema, std::string_view block) {
  const auto id = project_or(block);
  if (id.empty()) return schema.root / "pins.ksl";
  if (const auto* b = schema.find(id); b != nullptr && !b->dir.empty()) return schema.root / b->dir / "pins.ksl";
  return schema.block_dir(id) / "pins.ksl";
}

Result<std::vector<PinEntry>> parse_pins(std::string_view text, std::string_view file) {
  auto recs = parse_records(text, file);
  if (!recs) return fail("E11", recs.error().message, recs.error().loc);  // a pins file that does not parse
  std::vector<PinEntry> out;
  std::set<int> seen;
  for (const auto& r : *recs) {
    SourceLoc loc{std::string(file), r.line, 1};
    if (r.kind != "pin") return fail("E11", fmt::format("a pins file holds @pin records, not @{}", r.kind), loc);
    auto n = pin_number(r.id);
    if (!n) return fail("E11", fmt::format("pin id must be P<number>, got '{}'", r.id), loc);
    if (!seen.insert(*n).second) return fail("E11", fmt::format("pin P{} appears twice", *n), loc);
    PinEntry p;
    p.n = *n;
    p.line = r.line;
    bool has_text = false;
    for (const auto& l : r.lines) {
      SourceLoc at{std::string(file), l.line, l.col};
      auto value = free_text(l, file);
      if (!value) return fail("E11", value.error().message, value.error().loc);
      if (l.directive == "by") {
        p.by = *value;
      } else if (l.directive == "since") {
        p.since = *value;
      } else if (l.directive == "nested") {
        if (*value != "yes" && *value != "no") return fail("E11", "nested is yes or no", at);
        p.nested = *value == "yes";
      } else if (l.directive == "until") {
        if (!is_ticket(*value) && !is_date(*value)) return fail("E11", "until is a ticket T-NNNN or a date YYYY-MM-DD", at);
        p.until = *value;
      } else if (l.directive == "text") {
        p.text = *value;
        has_text = true;
      } else if (l.directive == "tool") {
        p.tool = *value;
      } else {
        return fail("E11", fmt::format("unknown pin directive '{}' (by, since, nested, until, tool, text)", l.directive), at);
      }
    }
    if (!has_text || base::trim(p.text).empty()) return fail("E11", fmt::format("pin P{} has no text", p.n), loc);
    out.push_back(std::move(p));
  }
  std::sort(out.begin(), out.end(), [](const PinEntry& a, const PinEntry& b) { return a.n < b.n; });
  return out;
}

std::string write_pins(const std::vector<PinEntry>& pins) {
  std::string out;
  for (std::size_t i = 0; i < pins.size(); ++i) {
    const auto& p = pins[i];
    if (i > 0) out += '\n';
    out += fmt::format("@pin P{}\n", p.n);
    if (!p.by.empty()) out += format_line("by", format_free_text(p.by)) + "\n";
    if (!p.since.empty()) out += format_line("since", p.since) + "\n";
    out += format_line("nested", p.nested ? "yes" : "no") + "\n";
    if (!p.until.empty()) out += format_line("until", p.until) + "\n";
    if (!p.tool.empty()) out += format_line("tool", format_free_text(p.tool)) + "\n";
    out += format_line("text", format_free_text(p.text)) + "\n";
  }
  return out;
}

Result<std::vector<PinEntry>> load_pins(const Schema& schema, std::string_view block) {
  const auto path = pins_file(schema, block);
  std::error_code ec;
  if (!fs::exists(path, ec)) return std::vector<PinEntry>{};
  auto text = base::read_file(path);
  if (!text) return std::unexpected(text.error());
  return parse_pins(*text, base::rel_str(schema.root, path));
}

VoidResult save_pins(const Schema& schema, std::string_view block, const std::vector<PinEntry>& pins) {
  const auto path = pins_file(schema, block);
  std::error_code ec;
  if (pins.empty()) {
    fs::remove(path, ec);
    return {};
  }
  return base::write_file(path, write_pins(pins));
}

std::string pin_ref(std::string_view block, int n) { return fmt::format("{}#P{}", project_or(block), n); }

std::optional<std::pair<std::string, int>> parse_pin_ref(std::string_view ref) {
  auto hash = ref.rfind('#');
  if (hash == std::string_view::npos) return std::nullopt;
  auto n = pin_number(ref.substr(hash + 1));
  if (!n) return std::nullopt;
  return std::make_pair(project_or(ref.substr(0, hash)), *n);
}

std::string pin_text_problem(std::string_view text) {
  if (base::trim(text).empty()) return "a pin needs a text";
  if (text.find('\n') != std::string_view::npos || text.find('\r') != std::string_view::npos) return "a pin is one line";
  if (text.size() > kMaxPinText) return fmt::format("a pin is at most {} characters (this one has {})", kMaxPinText, text.size());
  return {};
}

Result<PinEntry> add_pin(const Schema& schema, std::string_view block, PinEntry pin) {
  const auto id = project_or(block);
  if (!id.empty() && schema.find(id) == nullptr) return fail("pin", "no block " + id);
  if (auto why = pin_text_problem(pin.text); !why.empty()) return fail("pin", why);
  if (!pin.until.empty() && !is_ticket(pin.until) && !is_date(pin.until)) return fail("pin", "until is a ticket T-NNNN or a date YYYY-MM-DD");
  auto pins = load_pins(schema, id);
  if (!pins) return std::unexpected(pins.error());
  if (pins->size() >= kMaxPins) return fail("pin", fmt::format("{} has {} pins already (at most {})", id.empty() ? "the project" : id, pins->size(), kMaxPins));
  int next = 1;
  for (const auto& p : *pins) next = std::max(next, p.n + 1);
  pin.n = next;
  pin.text = std::string(base::trim(pin.text));
  if (pin.since.empty()) pin.since = today_date();
  if (pin.by.empty()) pin.by = "me";
  pins->push_back(pin);
  if (auto r = save_pins(schema, id, *pins); !r) return std::unexpected(r.error());
  return pin;
}

Result<PinEntry> edit_pin(const Schema& schema, std::string_view block, int n, std::string_view text) {
  if (auto why = pin_text_problem(text); !why.empty()) return fail("pin", why);
  auto pins = load_pins(schema, block);
  if (!pins) return std::unexpected(pins.error());
  for (auto& p : *pins) {
    if (p.n != n) continue;
    p.text = std::string(base::trim(text));
    if (auto r = save_pins(schema, block, *pins); !r) return std::unexpected(r.error());
    return p;
  }
  return fail("pin", "no pin " + pin_ref(block, n));
}

VoidResult remove_pin(const Schema& schema, std::string_view block, int n) {
  auto pins = load_pins(schema, block);
  if (!pins) return std::unexpected(pins.error());
  auto before = pins->size();
  std::erase_if(*pins, [&](const PinEntry& p) { return p.n == n; });
  if (pins->size() == before) return fail("pin", "no pin " + pin_ref(block, n));
  return save_pins(schema, block, *pins);
}

std::vector<ScopedPin> pins_for(const Schema& schema, std::string_view block) {
  std::vector<ScopedPin> out;
  const auto id = project_or(block);
  auto add = [&](const std::string& b, bool only_nested) {
    auto pins = load_pins(schema, b);
    if (!pins) return;
    for (auto& p : *pins) {
      if (!only_nested || p.nested) out.push_back({b, std::move(p)});
    }
  };
  add(id, false);
  if (!id.empty()) {
    for (const auto& a : schema.ancestors(id)) add(a, true);
    add("", true);
  }
  return out;
}

std::string pinned_section(std::string_view block, const std::vector<ScopedPin>& pins) {
  if (pins.empty()) return {};
  const auto id = project_or(block);
  std::string out = fmt::format("--- pinned for {} (standing instructions of the people responsible for this block; follow them in every step)\n",
                                id.empty() ? std::string("the project") : id);
  for (const auto& sp : pins) {
    std::string where = sp.block == id ? std::string() : fmt::format(" (on {})", sp.block.empty() ? std::string("the project") : sp.block);
    out += fmt::format("P{} by {}{}: {}\n", sp.pin.n, sp.pin.by.empty() ? std::string("someone") : sp.pin.by, where, sp.pin.text);
    if (!sp.pin.tool.empty()) out += fmt::format("  (run it with the tool run_tool: {})\n", sp.pin.tool);
  }
  out += "If a pinned instruction contradicts the card, the contract or the task, do not guess: report needs_info and name the pin.\n";
  return out;
}

std::vector<std::string> release_pins(const Schema& schema, std::string_view ticket) {
  std::vector<std::string> released;
  if (ticket.empty()) return released;
  std::vector<std::string> blocks = {""};
  for (const auto& b : schema.blocks) blocks.push_back(b.id);
  for (const auto& b : blocks) {
    auto pins = load_pins(schema, b);
    if (!pins || pins->empty()) continue;
    auto before = pins->size();
    for (const auto& p : *pins) {
      if (p.until == ticket) released.push_back(pin_ref(b, p.n));
    }
    std::erase_if(*pins, [&](const PinEntry& p) { return p.until == ticket; });
    if (pins->size() != before) (void)save_pins(schema, b, *pins);
  }
  return released;
}

std::vector<Issue> check_pins(const Schema& schema, const std::function<bool(std::string_view)>& ticket_closed, std::string_view today) {
  std::vector<Issue> out;
  std::vector<std::string> blocks = {""};
  for (const auto& b : schema.blocks) blocks.push_back(b.id);
  for (const auto& b : blocks) {
    const auto path = pins_file(schema, b);
    std::error_code ec;
    if (!fs::exists(path, ec)) continue;
    const auto rel = base::rel_str(schema.root, path);
    auto pins = load_pins(schema, b);
    if (!pins) {
      auto loc = pins.error().loc;
      if (loc.file.empty()) loc.file = rel;
      out.push_back(Issue{"E11", 'E', b, pins.error().message, loc});
      continue;
    }
    if (pins->size() > kMaxPins) {
      out.push_back(Issue{"W10", 'W', b, fmt::format("{} pins (at most {}): agents still get all of them", pins->size(), kMaxPins),
                          SourceLoc{rel, 1, 1}});
    }
    for (const auto& p : *pins) {
      SourceLoc loc{rel, p.line, 1};
      if (p.text.size() > kMaxPinText) {
        out.push_back(Issue{"W10", 'W', b, fmt::format("pin P{} has {} characters (at most {})", p.n, p.text.size(), kMaxPinText), loc});
      }
      if (is_date(p.until) && !today.empty() && p.until < today) {
        out.push_back(Issue{"W11", 'W', b, fmt::format("pin P{} was pinned until {}", p.n, p.until), loc});
      } else if (is_ticket(p.until) && ticket_closed && ticket_closed(p.until)) {
        out.push_back(Issue{"W11", 'W', b, fmt::format("pin P{} was pinned until {}, which is closed", p.n, p.until), loc});
      }
      if (!p.tool.empty()) {  // W13 (docs/adr/0068): the agents could not run it
        if (auto why = pin_tool_problem(schema.root, p.tool); !why.empty()) {
          out.push_back(Issue{"W13", 'W', b, fmt::format("pin P{}: the tool {}", p.n, why), loc});
        }
      }
    }
  }
  return out;
}

std::string pin_tool_problem(const std::filesystem::path& root, std::string_view tool) {
  namespace fs = std::filesystem;
  if (tool.empty()) return "no tool named";
  const fs::path rel(tool);
  // On Windows \x and C:x are no absolute paths and lead out of the project all the same.
  if (rel.has_root_path() || tool.find("..") != std::string_view::npos) return fmt::format("{} is not a path inside the project", tool);
  std::error_code ec;
  const auto st = fs::status(root / rel, ec);
  if (ec || !fs::is_regular_file(st)) return fmt::format("{} does not exist", tool);
  if ((st.permissions() & fs::perms::owner_exec) == fs::perms::none) return fmt::format("{} is not executable (chmod +x)", tool);
  return {};
}

std::string today_date() {
  const auto days = std::chrono::floor<std::chrono::days>(std::chrono::system_clock::now());
  const std::chrono::year_month_day ymd{days};
  return fmt::format("{:04}-{:02}-{:02}", static_cast<int>(ymd.year()), static_cast<unsigned>(ymd.month()), static_cast<unsigned>(ymd.day()));
}

}  // namespace kk::project
