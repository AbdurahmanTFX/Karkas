// The chat of karkas-gui (docs/adr/0019, 0021, 0071), laid out like the chat of an AI in a browser: the
// conversation in a column, one box to write in, its settings in one menu. Two views:
// - Dialog: a message becomes `karkas task` / `karkas debug` / `karkas design` / a "/command" run by the Chat
//   (chat.hpp). Its progress is one line that opens; the answer is read from the ticket it ends with, with the
//   next steps under it (continue, approve or reject a change of the schema).
// - Agents: every step of the agents (orchestrator, navigators, workers, testers) read from the run journals as
//   they are written, also for commands started from a terminal.
// Texts are selected with the mouse like in a browser (selectable.hpp) and copied with Ctrl+C
// or the context menu.
#include <fmt/format.h>
#include <imgui.h>

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

#include "anim.hpp"
#include "brand.hpp"
#include "i18n.hpp"
#include "icons.hpp"
#include "kk/code/init.hpp"
#include "kk/core/paths.hpp"
#include "kk/core/config.hpp"
#include "kk/core/text.hpp"
#include "kk/core/tickets.hpp"
#include "theme.hpp"
#include "kk/agents/notes_agent.hpp"
#include "ui.hpp"
#include "selectable.hpp"
#include "widgets.hpp"

namespace kk::gui {

namespace {

constexpr double kKillAfterS = 5.0;

const theme::Ink kAgent{theme::kTeal};
const theme::Ink kThink{theme::kTextMuted};
const theme::Ink kCall{theme::kAccentSoft};
const theme::Ink kResult{theme::kTextMuted};

// The first `n` lines of a text (and whether there is more).
std::pair<std::string, bool> head_lines(const std::string& s, int n) {
  std::size_t pos = 0;
  for (int i = 0; i < n; ++i) {
    pos = s.find('\n', pos);
    if (pos == std::string::npos) return {s, false};
    ++pos;
  }
  return {s.substr(0, pos > 0 ? pos - 1 : 0), true};
}

}  // namespace

// --- shared -----------------------------------------------------------------------------------

void Ui::set_auto(bool on) {
  auto r = core::write_config_value(root_, "agents", "auto_approve", std::optional<std::string>(on ? "true" : "false"));
  reload_models();
  w_.reload_config();
  (void)r;
}

void Ui::set_agent_on(const char* role, bool on) {
  auto r = core::write_config_value(root_, "agents", role, std::optional<std::string>(on ? "true" : "false"));
  reload_models();
  w_.reload_config();
  (void)r;
}

void Ui::set_mode(const std::string& mode) {
  auto r = core::write_config_value(root_, "agents", "mode", std::optional<std::string>(mode));
  reload_models();
  w_.reload_config();
  // Sync Claude Code subagents only when client = "claude" or .claude/agents/ already exists (ADR 0055).
  if (r && (cfg_.mcp_claude_only() || std::filesystem::exists(root_ / ".claude" / "agents"))) (void)code::write_claude_agents(root_, cfg_);
  ai_result(r);
  start_ai_scan();
}

void Ui::fit_mcp_models() {
  auto text = core::read_file(root_ / "karkas.toml");
  kk::Result<std::string> out = text ? core::write_mcp_maps(*text, core::mcp_maps_from_api(cfg_)) : kk::Result<std::string>(std::unexpected(text.error()));
  if (out) {
    auto w = core::write_file(root_ / "karkas.toml", *out);
    if (w) {
      ai_say(tr("The MCP models follow the API ones now"));
    } else {
      ai_result(w);
    }
  } else {
    ai_result(std::unexpected(out.error()));
  }
  reload_models();
  w_.reload_config();
}

const std::vector<llm::McpTurn>& Ui::mcp_waiting() {
  if (pulse_ - mcp_polled_ >= 1.0) {
    mcp_polled_ = pulse_;
    mcp_waiting_ = root_.empty() ? std::vector<llm::McpTurn>{} : llm::McpQueue(root_ / ".karkas" / "mcp").waiting();
  }
  return mcp_waiting_;
}

void Ui::open_live(const std::string& journal) {
  show_chat_ = true;
  chat_tab_select_ = 1;
  chat_window_focus_ = true;
  live_journal_ = journal;
  live_follow_ = journal.empty();
  live_seen_ = 0;
}

// --- scope of a message (ADR 0034) -------------------------------------------------------------

void Ui::update_chat_scope(const Model& m) {
  // The last block or ticket the user selected is what a message is about; the whole project when
  // the project itself is selected (an empty place of the top level, the top level entered).
  // Blocks selected with Ctrl+Shift come first: a message stays inside them until Esc (docs/adr/0072).
  std::erase_if(picked_, [&](const std::string& id) { return m.snap->block(id) == nullptr; });
  const bool picks_changed = picked_ != scope_seen_picks_;
  if (picks_changed || req_.selected != scope_seen_block_) {
    scope_seen_picks_ = picked_;
    scope_seen_block_ = req_.selected;
    if (picks_changed && !picked_.empty()) {
      chat_scope_ = {ChatScope::Kind::Block, core::join(picked_, ", ")};
    } else if (picked_.empty()) {
      chat_scope_ = req_.selected.empty() ? ChatScope{} : ChatScope{ChatScope::Kind::Block, req_.selected};
    }
  }
  if (req_.ticket != scope_seen_ticket_) {
    scope_seen_ticket_ = req_.ticket;
    if (!req_.ticket.empty()) chat_scope_ = {ChatScope::Kind::Ticket, req_.ticket};
  }
  // Gone (removed block, cleared ticket): the whole project.
  bool known = true;
  if (chat_scope_.kind == ChatScope::Kind::Block) {
    for (const auto& id : core::scope_blocks(chat_scope_.id)) known = known && m.snap->block(id) != nullptr;
  }
  if (chat_scope_.kind == ChatScope::Kind::Ticket) {
    known = std::any_of(m.snap->tickets.begin(), m.snap->tickets.end(), [&](const index::TicketRow& t) { return t.id == chat_scope_.id; });
  }
  if (!known) chat_scope_ = {};
}

// --- the conversation ---------------------------------------------------------------------------

namespace {

// The name a person reads for a key of a ticket's result.
std::string answer_label(const std::string& key) {
  if (key == "fix") return tr("Done");
  if (key == "cause") return tr("Cause");
  if (key == "files") return tr("Files");
  if (key == "tests") return tr("Tests");
  if (key == "note") return tr("Remark");
  if (key == "api") return "API";
  if (key == "verify") return tr("Check");
  return key;
}

// What the button of a next step says.
std::string next_label(const std::string& command) {
  if (command == "/approve L0") return tr("Approve the schema");
  if (command == "/approve api") return tr("Approve the api");
  if (command == "/expand --all") return tr("Open up the groups");
  if (command == "/implement all") return tr("Write the code");
  return command.substr(1);
}

// A row that opens and closes what is under it: a chevron and a word. True = open.
bool fold(const char* id, const std::string& text, bool by_default = false) {
  bool* open = ImGui::GetStateStorage()->GetBoolRef(ImGui::GetID(id), by_default);
  const float fs = ImGui::GetFontSize();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const ImVec2 size(ImGui::CalcTextSize(text.c_str()).x + fs * 1.4f, std::round(fs * 1.6f));
  if (ImGui::InvisibleButton(id, size)) *open = !*open;
  ui::hand_on_hover();
  const float h = anim::on(ImGui::GetItemID(), ImGui::IsItemHovered(), 0.12f);
  const float o = anim::on(ImHashStr("open", 0, ImGui::GetItemID()), *open, 0.16f);
  const ImU32 col = ImGui::GetColorU32(theme::col(theme::mix(theme::kTextMuted, theme::kText, h)));
  auto* dl = ImGui::GetWindowDrawList();
  ui::chevron(dl, ImVec2(p.x + fs * 0.45f, p.y + size.y * 0.5f), fs * 0.8f, o, col);
  dl->AddText(ImVec2(p.x + fs * 1.15f, p.y + (size.y - fs) * 0.5f), col, text.c_str());
  return *open;
}

constexpr std::size_t kLongOutput = 14;  // lines of a command's output shown before "Show all"

}  // namespace

void Ui::sync_chat() {
  if (chat_colors_ != theme::version()) {  // another palette: the colored outputs take its colors
    chat_colors_ = theme::version();
    for (std::size_t i = 0; i < chat_shown_.size() && i < chat_cache_.size(); ++i) {
      if (!chat_shown_[i].spans.empty()) chat_shown_[i].spans = ui::ksl_spans(chat_cache_[i].text);
    }
  }
  if (chat_->serial() == chat_serial_) return;
  chat_serial_ = chat_->serial();
  chat_cache_ = chat_->entries();
  chat_turns_ = chat_turns(chat_cache_);
  chat_shown_.assign(chat_cache_.size(), {});
  std::string mode;
  for (std::size_t i = 0; i < chat_cache_.size(); ++i) {
    const auto& e = chat_cache_[i];
    if (e.kind == ChatEntry::Kind::User) mode = e.mode;
    if (e.kind != ChatEntry::Kind::Result) continue;
    auto& s = chat_shown_[i];
    s.answer = read_answer(e.text);
    s.next = next_commands(e.text);
    s.changes = changes_in(e.text);
    s.proposals = agents::proposals_in(e.text);
    s.prose = mode == "notes";
    if (e.text.starts_with('@')) s.spans = ui::ksl_spans(e.text);  // KSL; other output keeps one color
  }
  chat_scroll_ = 4;
}

void Ui::chat_user(const Model* m, const ChatEntry& e, float x, float col) {
  const float fs = ImGui::GetFontSize();
  const bool command = e.mode == "command";
  // What it was about, over the message: only when it is not the whole project.
  std::string about;
  if (e.mode == "bug") about = with_icon(Icon::Warning, tr("Bug"));
  if (!e.agent.empty()) about += (about.empty() ? "" : "   ") + with_icon(Icon::Agent, agent_title(e.agent));
  if (e.scope.starts_with("block ")) {
    about += (about.empty() ? "" : "   ") + with_icon(notes_ ? Icon::File : Icon::Cube, blocks_title(m, e.scope.substr(6), true));
  } else if (e.scope.starts_with("ticket ")) {
    about += (about.empty() ? "" : "   ") + with_icon(Icon::Ticket, e.scope.substr(7));
  }
  auto* dl = ImGui::GetWindowDrawList();
  if (!about.empty()) {
    about = ui::ellipsize(about, col);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    dl->AddText(ImVec2(x + col - ImGui::CalcTextSize(about.c_str()).x - 2, p.y), ImGui::GetColorU32(theme::col(theme::kTextMuted)), about.c_str());
    ImGui::Dummy(ImVec2(1, fs * 1.15f));
  }
  ImFont* font = command ? theme::mono_font() : ImGui::GetFont();
  const ImVec2 pad(std::round(fs * 0.9f), std::round(fs * 0.6f));
  const float most = std::floor(col * 0.84f - pad.x * 2);
  ImGui::PushFont(font);
  const float lh = std::round(fs * 1.4f);
  const auto lines = ui::wrap_lines(e.text, font, ImGui::GetFontSize(), most);
  float tw = 0;
  for (const auto& [b, end] : lines) tw = std::max(tw, ImGui::CalcTextSize(e.text.data() + b, e.text.data() + end).x);
  ImGui::PopFont();
  const ImVec2 size(std::ceil(tw) + pad.x * 2, lh * static_cast<float>(std::max<std::size_t>(1, lines.size())) + pad.y * 2);
  const ImVec2 a(x + col - size.x, ImGui::GetCursorScreenPos().y);
  const ImVec2 b(a.x + size.x, a.y + size.y);
  dl->AddRectFilled(a, b, ImGui::GetColorU32(theme::col(command ? theme::mix(theme::kSideBg, theme::kCardBg, 0.6f) : theme::kCardHead)), fs * 0.9f, ImDrawFlags_RoundCornersAll);
  if (ImGui::IsMouseHoveringRect(a, b) && ImGui::IsWindowHovered()) ImGui::SetItemTooltip("%s", when(e.ts).c_str());
  ImGui::SetCursorScreenPos(ImVec2(a.x + pad.x, a.y + pad.y));
  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + most + 1);
  chat_sel_.set_leading(1.4f);
  chat_sel_.text("msg", e.text, theme::col(theme::kText), font);
  chat_sel_.set_leading(1.0f);
  ImGui::PopTextWrapPos();
  ImGui::SetCursorScreenPos(ImVec2(x, b.y));
  ImGui::Dummy(ImVec2(1, 0));
}

void Ui::chat_steps(const ChatTurn& t, float col, bool running) {
  const float fs = ImGui::GetFontSize();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  bool* open = ImGui::GetStateStorage()->GetBoolRef(ImGui::GetID("steps"), false);
  const float h = std::round(fs * 1.9f);
  if (ImGui::InvisibleButton("steps", ImVec2(col, h)) && !t.steps.empty()) *open = !*open;
  if (!t.steps.empty()) ui::hand_on_hover();
  const float hot = anim::on(ImGui::GetItemID(), ImGui::IsItemHovered() && !t.steps.empty(), 0.12f);
  const float o = anim::on(ImHashStr("open", 0, ImGui::GetItemID()), *open, 0.16f);
  // While it runs: the step it is at. Then: how many there were, and how long it took.
  std::string text = tr("Thinking...");
  for (std::size_t i : t.steps) {
    if (chat_cache_[i].kind == ChatEntry::Kind::Progress) text = chat_cache_[i].text;
  }
  if (!running) {
    text = fmt::format(fmt::runtime(tr("Steps: {}")), t.steps.size());
    const std::int64_t from = chat_cache_[t.user == ChatTurn::kNone ? t.steps.front() : t.user].ts;
    const std::int64_t to = chat_cache_[t.answers.empty() ? t.steps.back() : std::max(t.steps.back(), t.answers.back())].ts;
    if (from > 0 && to - from >= 2) text += ", " + duration_text(to - from);
  }
  auto* dl = ImGui::GetWindowDrawList();
  const ImVec2 c(p.x + fs * 0.8f, p.y + h * 0.5f);
  if (running) {
    draw_logo(dl, c, fs * 1.5f, static_cast<float>(std::fmod(pulse_ * 0.45, 1.0)));
  } else {
    const ImVec2 is = ImGui::CalcTextSize(icon(Icon::Check));
    dl->AddText(ImVec2(c.x - is.x * 0.5f, c.y - fs * 0.5f), ImGui::GetColorU32(theme::col(theme::kTextFaint)), icon(Icon::Check));
  }
  const float tx = p.x + fs * 2.0f;
  const std::string line = ui::ellipsize(text, col - fs * 3.4f);
  const ImU32 tc = theme::mix(theme::kTextMuted, theme::kText, std::max(hot, running ? static_cast<float>(0.35 + 0.35 * std::sin(pulse_ * 4.0)) : 0.0f));
  dl->AddText(ImVec2(tx, c.y - fs * 0.5f), ImGui::GetColorU32(theme::col(tc)), line.c_str());
  if (!t.steps.empty()) {
    ui::chevron(dl, ImVec2(tx + ImGui::CalcTextSize(line.c_str()).x + fs * 0.9f, c.y + 1), fs * 0.8f, o, ImGui::GetColorU32(theme::col(tc)));
  }
  if (!*open) return;
  const ImVec2 top = ImGui::GetCursorScreenPos();
  ImGui::Indent(fs * 2.0f);
  for (std::size_t i : t.steps) {
    const auto& e = chat_cache_[i];
    ImGui::PushID(static_cast<int>(i));
    if (e.kind == ChatEntry::Kind::Progress) {
      chat_sel_.text("prog", e.text, theme::col(theme::kTextMuted));
    } else {
      const bool warn = core::contains(e.text, " warn") || core::contains(e.text, " error");
      chat_sel_.text("log", e.text, theme::col(warn ? theme::kOrange : theme::kTextFaint), theme::mono_font());
    }
    ImGui::PopID();
  }
  ImGui::Unindent(fs * 2.0f);
  dl->AddLine(ImVec2(c.x, top.y), ImVec2(c.x, ImGui::GetCursorScreenPos().y - 4), ImGui::GetColorU32(theme::col(theme::kBorder)));
}

void Ui::chat_output(const std::string& text, const std::vector<ui::TextSpan>& spans, float col, bool whole) {
  // The output of a command as it is, in the font of code; a long one is cut until it is asked for.
  const float fs = ImGui::GetFontSize();
  auto [head, more] = head_lines(text, static_cast<int>(kLongOutput));
  bool* all = ImGui::GetStateStorage()->GetBoolRef(ImGui::GetID("all"), whole);
  ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::col(theme::kEditorBg));
  ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 8.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(std::round(fs * 0.8f), std::round(fs * 0.6f)));
  ImGui::BeginChild("output", ImVec2(col, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_Borders);
  chat_sel_.set_leading(1.2f);
  chat_sel_.text("out", more && !*all ? head : text, theme::col(theme::kText), theme::mono_font(), &spans);
  chat_sel_.set_leading(1.0f);
  ImGui::EndChild();
  ImGui::PopStyleVar(2);
  ImGui::PopStyleColor();
  if (more && !whole && ImGui::TextLink(*all ? tr("Less") : tr("Show all"))) *all = !*all;
}

void Ui::chat_change(const Model* m, const std::string& id, float col) {
  // A change of the schema that waits for the human: what it is for, and what can be done with it.
  const core::Change* change = nullptr;
  if (m != nullptr) {
    for (const auto& c : m->changes) {
      if (c.id == id) change = &c;
    }
  }
  if (change == nullptr) return;  // named, but gone
  const bool pending = change->status.value == "pending";
  const float fs = ImGui::GetFontSize();
  ImGui::PushID(id.c_str());
  ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::col(theme::kCardBg));
  ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 10.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(std::round(fs * 0.9f), std::round(fs * 0.7f)));
  ImGui::BeginChild("change", ImVec2(col, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_Borders);
  ImGui::TextColored(theme::col(pending ? theme::kOrange : theme::kTextMuted), "%s", with_icon(Icon::Changes, id).c_str());
  if (!pending) {
    ImGui::SameLine();
    ui::muted("%s", change->status.value == "rejected" ? tr("rejected") : tr("approved"));
  }
  if (!change->reason.value.empty()) {
    ImGui::PushTextWrapPos(0);
    ImGui::TextUnformatted(change->reason.value.c_str());
    ImGui::PopTextWrapPos();
  }
  auto show = [&] {
    side_ = SideView::Changes;
    settings_.show_side = true;
    req_.change = id;
    ghost_on_ = true;
    ghost_shown_.clear();
  };
  if (pending) {
    ImGui::Spacing();
    if (ui::primary_button(with_icon(Icon::Check, tr("Approve")))) w_.approve_change(id);
    ui::same_line_if_fits(ui::icon_button_width(Icon::Close, tr("Reject")), 6);
    if (ui::icon_button("reject_c", Icon::Close, nullptr, false, tr("Reject"))) w_.reject_change(id);
    ui::same_line_if_fits(ui::icon_button_width(Icon::Schema, nullptr) + ui::icon_button_width(Icon::Pencil, nullptr) + 2, 6);
  }
  if (ui::icon_button("show_c", Icon::Schema, tr("Show on the schema"))) show();
  if (pending) {
    ImGui::SameLine(0, 2);
    if (ui::icon_button("edit_c", Icon::Pencil, tr("Edit"))) {
      show();
      edit_change_next_ = id;
    }
  }
  ImGui::EndChild();
  ImGui::PopStyleVar(2);
  ImGui::PopStyleColor();
  ImGui::PopID();
}

void Ui::chat_answer(const Model* m, std::size_t i, float col, bool last) {
  const ChatEntry& e = chat_cache_[i];
  const float fs = ImGui::GetFontSize();
  auto* dl = ImGui::GetWindowDrawList();
  if (e.kind != ChatEntry::Kind::Result) {  // an error or a notice: a tinted box
    const bool error = e.kind == ChatEntry::Kind::Error;
    const ImU32 c = error ? theme::kRed : theme::kOrange;
    // Kept in English (chat.jsonl): translated here, a message with parts filled in too (ADR 0076).
    std::string text = tr(e.text.c_str());
    for (const char* f : kFilledMessages) {
      if (auto t = tr_filled(e.text, f); !t.empty()) {
        text = std::move(t);
        break;
      }
    }
    const ImVec2 pad(std::round(fs * 0.8f), std::round(fs * 0.6f));
    const ImVec2 a = ImGui::GetCursorScreenPos();
    const float wrap = col - pad.x * 2 - fs * 1.6f;
    const float lh = std::round(fs * 1.3f);
    const float h = lh * static_cast<float>(std::max<std::size_t>(1, ui::wrap_lines(text, ImGui::GetFont(), fs, wrap).size())) + pad.y * 2;
    dl->AddRectFilled(a, ImVec2(a.x + col, a.y + h), ImGui::GetColorU32(theme::col(c, 0.09f)), 8.0f);
    dl->AddRect(a, ImVec2(a.x + col, a.y + h), ImGui::GetColorU32(theme::col(c, 0.30f)), 8.0f);
    dl->AddText(ImVec2(a.x + pad.x, a.y + pad.y + (lh - fs) * 0.5f), ImGui::GetColorU32(theme::col(c)), icon(error ? Icon::Error : Icon::Info));
    ImGui::SetCursorScreenPos(ImVec2(a.x + pad.x + fs * 1.6f, a.y + pad.y));
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + wrap);
    chat_sel_.set_leading(1.3f);
    chat_sel_.text("err", text, theme::col(theme::kText));
    chat_sel_.set_leading(1.0f);
    ImGui::PopTextWrapPos();
    ImGui::SetCursorScreenPos(ImVec2(a.x, a.y + h));
    ImGui::Dummy(ImVec2(1, 1));
    // A ticket the engine would not run again because nothing changed since (ADR 0020): the human may still want it.
    if (error && last && !chat_->busy() && !e.ticket.empty() && core::contains(e.text, "nothing changed since")) {
      ImGui::Dummy(ImVec2(1, fs * 0.2f));
      if (ui::icon_button("force", Icon::Play, tr("Run the ticket again although nothing changed since its last run"), false, tr("Run anyway"))) {
        (void)chat_->send(ChatMode::Task, "/ticket run " + e.ticket + " --force");
      }
    }
    return;
  }
  const auto& s = chat_shown_[i];
  const bool busy = chat_->busy();
  if (!s.answer.ticket.empty()) {
    // A ticket: its state now (it may have gone on since), then what was done, in words.
    std::string status = s.answer.status;
    if (m != nullptr) {
      for (const auto& t : m->snap->tickets) {
        if (t.id == s.answer.ticket) status = t.status;
      }
    }
    ui::chip("status", tr_ticket_status(status), ImGui::ColorConvertFloat4ToU32(ticket_status_color(status)));
    ImGui::SameLine(0, 6);
    if (ui::chip("ticket", with_icon(Icon::Ticket, s.answer.ticket), theme::kTextMuted, tr("Open the ticket"))) {
      req_.ticket = s.answer.ticket;
      bottom_select_ = "tickets";
      settings_.show_bottom = true;
    }
    if (!s.answer.cost.empty()) {
      ImGui::SameLine(0, 10);
      ImGui::SetCursorPosY(ImGui::GetCursorPosY() + std::round(fs * 0.3f));
      ui::muted("%s", s.answer.cost.c_str());
    }
    if (!s.answer.lines.empty()) ImGui::Dummy(ImVec2(1, fs * 0.2f));
    float key_w = 0;
    for (const auto& [k, v] : s.answer.lines) key_w = std::max(key_w, ImGui::CalcTextSize(answer_label(k).c_str()).x);
    const bool narrow = col < fs * 24;
    const float left = ImGui::GetCursorPosX();
    int n = 0;
    for (const auto& [k, v] : s.answer.lines) {
      ImGui::PushID(n++);
      ImGui::SetCursorPosY(ImGui::GetCursorPosY() + std::round(fs * 0.2f));
      ui::muted("%s", answer_label(k).c_str());
      if (!narrow) {
        ImGui::SameLine(left + key_w + fs);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() - std::round(fs * 0.2f));
      }
      ImGui::PushTextWrapPos(left + col);
      chat_sel_.set_leading(1.4f);
      chat_sel_.text("v", v, theme::col(theme::kText));
      chat_sel_.set_leading(1.0f);
      ImGui::PopTextWrapPos();
      ImGui::PopID();
    }
    if (fold("raw", tr("Details"))) chat_output(e.text, s.spans, col, true);
  } else if (s.prose) {
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + col);
    chat_sel_.set_leading(1.45f);
    chat_sel_.text("prose", e.text, theme::col(theme::kText));
    chat_sel_.set_leading(1.0f);
    ImGui::PopTextWrapPos();
  } else {
    chat_output(e.text, s.spans, col, false);
  }
  for (const auto& c : s.changes) chat_change(m, c, col);
  for (const auto& p : s.proposals) proposal_buttons(m, p);  // the notes assistant (ADR 0039)
  // What can be done next, then the quiet tools of the answer.
  const std::string& ticket = !s.answer.ticket.empty() ? s.answer.ticket : e.ticket;
  bool any = false;
  auto place = [&](float w) {
    if (any) ui::same_line_if_fits(w, 6);
    any = true;
  };
  if (last && !busy) {
    for (const auto& cmd : s.next) {
      if (cmd == "/ticket run " + ticket) continue;
      const std::string label = next_label(cmd);
      place(ImGui::CalcTextSize(label.c_str()).x + 24);
      if (ui::primary_button(label)) (void)chat_->send(ChatMode::Task, cmd);
    }
    std::string status;
    if (m != nullptr && !ticket.empty()) {
      for (const auto& t : m->snap->tickets) {
        if (t.id == ticket) status = t.status;
      }
    }
    if (!status.empty() && status != "closed") {
      // Its last agent ran on an AI the agents no longer go to (ADR 0081): said, and the button says what it does.
      const std::string was = last_ticket_model(e.text);
      const bool other_ai = ai_changed(was, cfg_);
      if (other_ai) {
        ImGui::PushStyleColor(ImGuiCol_Text, theme::col(theme::kOrange));
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + col);
        ImGui::TextWrapped("%s %s", icon(Icon::Info), other_ai_text(was).c_str());
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
        any = false;
      }
      const char* label = other_ai ? tr("Continue with the new AI") : tr("Continue");
      place(ui::icon_button_width(Icon::Play, label));
      if (ui::icon_button("cont", Icon::Play, other_ai ? tr("The agents take the ticket up again on the AI connected now") : nullptr, false,
                          label)) {
        (void)chat_->send(ChatMode::Task, "/ticket run " + ticket);
      }
    }
  }
  place(ui::icon_button_width(Icon::Copy, ""));
  ui::copy_button("rcopy", e.text);
}

std::string Ui::other_ai_text(const std::string& was) const {
  const auto now = current_models(cfg_);
  return fmt::format(fmt::runtime(tr("This ticket was worked on by another AI ({}); the agents now go to {}.")), was,
                     now.empty() ? std::string("auto") : core::join(now, ", "));
}

// --- the box a message is written in --------------------------------------------------------------

std::string Ui::chat_scope_name(const Model* m) const {
  if (chat_scope_.kind == ChatScope::Kind::Ticket) return chat_scope_.id;
  if (chat_scope_.kind == ChatScope::Kind::Project) return notes_ ? tr("All notes") : tr("Whole project");
  return blocks_title(m, chat_scope_.id, false);
}

std::string Ui::blocks_title(const Model* m, const std::string& ids, bool full) const {
  std::vector<std::string> names;
  for (const auto& id : core::scope_blocks(ids)) {
    const auto* b = notes_ && m != nullptr ? m->snap->block(id) : nullptr;  // a note by its title (ADR 0039)
    names.push_back(b != nullptr ? b->purpose : full ? id : std::string(core::last_segment(id)));
  }
  return core::join(names, ", ");
}

void Ui::chat_scope_menu(const Model* m) {
  auto item = [&](Icon ic, const std::string& label, const ChatScope& scope) {
    if (ImGui::MenuItem(with_icon(ic, ui::ellipsize(label, ImGui::GetFontSize() * 22)).c_str(), nullptr, chat_scope_ == scope)) {
      chat_scope_ = scope;
      chat_focus_ = true;
    }
  };
  item(Icon::Home, notes_ ? tr("All notes") : tr("Whole project"), {});
  // The blocks selected with Ctrl+Shift, the block selected on the schema (or the one the scope names), the ticket.
  if (!picked_.empty()) {
    const auto ids = core::join(picked_, ", ");
    item(Icon::CheckCircle, blocks_title(m, ids, true), {ChatScope::Kind::Block, ids});
  }
  const std::string block = chat_scope_.kind == ChatScope::Kind::Block && core::scope_blocks(chat_scope_.id).size() == 1 ? chat_scope_.id : req_.selected;
  const auto* b = m != nullptr && !block.empty() ? m->snap->block(block) : nullptr;
  if (b != nullptr) {
    item(notes_ ? (b->kind == "group" ? Icon::Folder : Icon::File) : Icon::Cube, notes_ ? b->purpose : block, {ChatScope::Kind::Block, block});
  }
  const std::string ticket = chat_scope_.kind == ChatScope::Kind::Ticket ? chat_scope_.id : req_.ticket;
  if (!notes_ && !ticket.empty()) {
    std::string title = ticket;
    if (m != nullptr) {
      for (const auto& t : m->snap->tickets) {
        if (t.id == ticket && !t.title.empty()) title += "  " + t.title;
      }
    }
    item(Icon::Ticket, title, {ChatScope::Kind::Ticket, ticket});
  }
  if (b == nullptr && ticket.empty()) ImGui::TextDisabled("%s", notes_ ? tr("Select a note to limit it") : tr("Select a block to limit it"));
}

void Ui::chat_options_menu(bool inside_editor) {
  if (!notes_) {
    const bool fixed = chat_scope_.kind == ChatScope::Kind::Ticket;  // a message about a ticket keeps the ticket's kind
    if (ImGui::MenuItem(with_icon(Icon::Plus, tr("Feature or change")).c_str(), nullptr, chat_mode_ == 0, !fixed)) chat_mode_ = 0;
    if (ImGui::MenuItem(with_icon(Icon::Warning, tr("Bug")).c_str(), nullptr, chat_mode_ == 1, !fixed)) chat_mode_ = 1;
    ImGui::Separator();
    if (ImGui::BeginMenu(with_icon(Icon::Agent, tr("Give it to")).c_str())) {
      const auto now = named_agent(chat_field_.text());
      for (const char* a : {"worker", "tester", "architect"}) {
        if (ImGui::MenuItem(agent_title(a).c_str(), fmt::format("/{}", a).c_str(), now.agent == a)) {
          chat_field_.set(fmt::format("/{} {}", a, now.agent.empty() ? std::string(core::trim(chat_field_.text())) : now.text));
          chat_focus_ = true;
        }
      }
      ImGui::EndMenu();
    }
    // The agents that check the work, each switched off for tasks that do not need it (docs/adr/0093).
    if (ImGui::BeginMenu(with_icon(Icon::CheckCircle, tr("Agents")).c_str())) {
      if (ImGui::MenuItem(tr("Tester"), nullptr, cfg_.tester_on)) set_agent_on("tester", !cfg_.tester_on);
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", tr("Writes tests of new code; existing tests run anyway"));
      if (ImGui::MenuItem(tr("Designer"), nullptr, cfg_.designer_on)) set_agent_on("designer", !cfg_.designer_on);
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", tr("Looks at screenshots of the result and sends back what is wrong"));
      ImGui::EndMenu();
    }
    ImGui::Separator();
  }
  if (ImGui::MenuItem(with_icon(Icon::Bolt, tr("Approve changes by itself")).c_str(), nullptr, cfg_.auto_approve)) set_auto(!cfg_.auto_approve);
  if (ImGui::MenuItem(with_icon(Icon::Chip, tr("AI settings...")).c_str())) open_ai_settings();
  ImGui::Separator();
  if (!inside_editor && ImGui::BeginMenu(with_icon(Icon::Dock, tr("Place of the chat")).c_str())) {
    tile_menu_items(Tile::Chat);
    ImGui::EndMenu();
  }
  if (ImGui::MenuItem(with_icon(Icon::Trash, tr("Clear the conversation")).c_str(), nullptr, false, !chat_cache_.empty() && !chat_->busy())) chat_->clear();
}

bool Ui::chat_slash_menu(ImVec2 box, float w, bool enter) {
  const std::string typed = chat_field_.text();
  const auto items = slash_items(typed, notes_);
  if (items.empty() || (!chat_field_.active() && !enter && !slash_open_)) {
    slash_at_ = 0;
    slash_open_ = false;
    return false;
  }
  const int n = static_cast<int>(items.size());
  if (chat_field_.active()) {
    if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) ++slash_at_;
    if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) --slash_at_;
  }
  slash_at_ = (slash_at_ % n + n) % n;
  auto take = [&](const SlashItem& i) {
    chat_field_.set("/" + i.word + " ");
    chat_focus_ = true;
    slash_at_ = 0;
    slash_open_ = false;
  };
  const auto& at = items[static_cast<std::size_t>(slash_at_)];
  if (enter) {
    if (!at.agent && typed == "/" + at.word) return false;  // a whole command: it runs
    take(at);
    return true;
  }
  if (chat_field_.active() && ImGui::IsKeyPressed(ImGuiKey_Tab, false)) {
    take(at);
    return false;
  }
  // Over the box, without the focus: the typing goes on.
  const float fs = ImGui::GetFontSize();
  const float rh = std::round(fs * 2.0f);
  const float pad = std::round(fs * 0.4f);
  const float width = std::min(w, fs * 30);
  const float height = rh * static_cast<float>(n) + pad * 2;
  ImGui::SetNextWindowPos(ImVec2(box.x, box.y - 6 - height));
  ImGui::SetNextWindowSize(ImVec2(width, height));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(pad, pad));
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 10.0f);
  ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::col(theme::kCardBg));
  ImGui::Begin("##slash", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                   ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoDocking);
  ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
  slash_open_ = ImGui::IsWindowHovered();  // a click on a line takes the focus from the field first
  auto* dl = ImGui::GetWindowDrawList();
  for (int k = 0; k < n; ++k) {
    const auto& i = items[static_cast<std::size_t>(k)];
    ImGui::PushID(k);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float rw = ImGui::GetContentRegionAvail().x;
    const bool pressed = ImGui::InvisibleButton("item", ImVec2(rw, rh));
    if (ImGui::IsItemHovered() && (ImGui::GetIO().MouseDelta.x != 0 || ImGui::GetIO().MouseDelta.y != 0)) slash_at_ = k;
    ui::hand_on_hover();
    ui::row_highlight(dl, ImGui::GetItemID(), p, ImVec2(p.x + rw, p.y + rh), false, k == slash_at_);
    const float ty = std::round(p.y + (rh - fs) * 0.5f);
    const std::string word = "/" + i.word;
    dl->AddText(ImVec2(p.x + fs * 0.5f, ty), ImGui::GetColorU32(theme::col(i.agent ? theme::kAccentSoft : theme::kText)), word.c_str());
    const float x = p.x + fs * 6.5f;
    dl->AddText(ImVec2(x, ty), ImGui::GetColorU32(theme::col(theme::kTextMuted)), ui::ellipsize(tr(i.about.c_str()), rw - (x - p.x) - fs * 0.5f).c_str());
    ImGui::PopID();
    if (pressed) take(i);
  }
  ImGui::End();
  ImGui::PopStyleColor();
  ImGui::PopStyleVar(3);
  return false;
}

void Ui::chat_box(const Model* m, ImVec2 a, float w, float h, bool inside_editor) {
  const float fs = ImGui::GetFontSize();
  const float edge = std::round(fs * 0.6f);
  const float row = std::round(fs * 2.1f);
  const ImVec2 b(a.x + w, a.y + h);
  const bool busy = chat_->busy();
  const bool idea = m != nullptr && m->snap->blocks.empty() && !notes_;
  auto* dl = ImGui::GetWindowDrawList();
  const float f = anim::on(ImGui::GetID("box_focus"), chat_field_.active(), 0.18f);
  ui::glow(dl, a, b, 14.0f, theme::kAccentSoft, f * 0.55f, 9.0f);
  dl->AddRectFilled(a, b, ImGui::GetColorU32(theme::col(theme::kCardBg)), 14.0f);
  dl->AddRect(a, b, ImGui::GetColorU32(theme::col(theme::mix(theme::kBorderStrong, theme::kAccentSoft, f))), 14.0f);
  // A click anywhere on the box is a click into the text.
  ImGui::SetCursorScreenPos(a);
  ImGui::SetNextItemAllowOverlap();
  ImGui::InvisibleButton("box", ImVec2(w, h));
  if (ImGui::IsItemClicked()) chat_focus_ = true;
  if (chat_focus_) {
    ImGui::SetKeyboardFocusHere();
    chat_focus_ = false;
  }
  const bool ticket = chat_scope_.kind == ChatScope::Kind::Ticket;
  const std::string hint = notes_   ? std::string(tr("Ask about your notes"))
                           : idea   ? std::string(tr("Describe your idea"))
                           : ticket ? fmt::format(fmt::runtime(tr("Add to {}")), chat_scope_.id)
                           : chat_mode_ == 1 ? std::string(tr("What is broken?"))
                                             : std::string(tr("What should be done?"));
  ImGui::SetCursorScreenPos(ImVec2(a.x + edge, a.y + edge * 0.6f));
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(std::round(fs * 0.4f), std::round(fs * 0.5f)));
  const bool enter = chat_field_.draw("##msg", w - edge * 2, 9, hint.c_str());
  ImGui::PopStyleVar();
  const bool chosen = !notes_ && !idea && chat_slash_menu(a, w, enter);
  const NamedAgent named = notes_ || idea ? NamedAgent{} : named_agent(chat_field_.text());
  const bool empty = core::trim(chat_field_.text()).empty() || (!named.agent.empty() && named.text.empty());

  // Under the text: the settings in one menu, what the message is about, and Send.
  const float y = b.y - edge * 0.8f - row;
  const float mid = y + (row - ImGui::GetTextLineHeight() - 8) * 0.5f;
  ImGui::SetCursorScreenPos(ImVec2(a.x + edge, mid));
  const float right = b.x - edge - row - fs * 0.6f;
  if (ui::icon_button("chat_more", Icon::Sliders, tr("Options"))) ImGui::OpenPopup("chat_options");
  const ImVec2 up(ImGui::GetItemRectMin().x, a.y - 6);
  ImGui::SetNextWindowPos(up, ImGuiCond_Appearing, ImVec2(0, 1));
  if (ImGui::BeginPopup("chat_options")) {
    chat_options_menu(inside_editor);
    ImGui::EndPopup();
  }
  auto left = [&] { return right - ImGui::GetItemRectMax().x - fs * 0.4f; };
  if (!idea) {
    const Icon ic = ticket ? Icon::Ticket : chat_scope_.kind == ChatScope::Kind::Project ? Icon::Home : notes_ ? Icon::File : Icon::Cube;
    const std::string name = ui::ellipsize(chat_scope_name(m), std::min(left() - fs * 3.0f, fs * 14));
    ImGui::SameLine(0, 4);
    if (ui::icon_button("chat_about", ic, tr("What the message is about"), chat_scope_.kind != ChatScope::Kind::Project, name.c_str())) {
      ImGui::OpenPopup("chat_about_menu");
    }
    const ImVec2 at(ImGui::GetItemRectMin().x, a.y - 6);
    ImGui::SetNextWindowPos(at, ImGuiCond_Appearing, ImVec2(0, 1));
    if (ImGui::BeginPopup("chat_about_menu")) {
      chat_scope_menu(m);
      ImGui::EndPopup();
    }
  }
  // What is switched on shows as a chip; a click switches it off.
  if (!notes_ && !idea && chat_mode_ == 1 && !ticket) {
    const std::string t = with_icon(Icon::Warning, tr("Bug"));
    if (left() > ui::chip_width(t)) {
      ImGui::SameLine(0, 6);
      if (ui::chip("bug_on", t, theme::kOrange, nullptr, ImGui::GetTextLineHeight() + 8)) chat_mode_ = 0;
    }
  }
  if (!named.agent.empty()) {
    const std::string t = with_icon(Icon::Agent, agent_title(named.agent));
    if (left() > ui::chip_width(t)) {
      ImGui::SameLine(0, 6);
      if (ui::chip("agent_on", t, theme::kAccentSoft, tr("The orchestrator picks the block"), ImGui::GetTextLineHeight() + 8)) {
        chat_field_.set(named.text);
        chat_focus_ = true;
      }
    }
  }
  // An agent switched off shows as a chip too; a click switches it on again (docs/adr/0093). Both off are one chip, shorter
  // where the box is narrow.
  if (!notes_ && !idea && (!cfg_.tester_on || !cfg_.designer_on)) {
    const bool both = !cfg_.tester_on && !cfg_.designer_on;
    std::string t = with_icon(Icon::Minus, both ? tr("Without the tester and the designer") : cfg_.tester_on ? tr("Without the designer") : tr("Without the tester"));
    if (both && left() <= ui::chip_width(t)) t = with_icon(Icon::Minus, tr("Without 2 agents"));
    if (left() > ui::chip_width(t)) {
      ImGui::SameLine(0, 6);
      if (ui::chip("agents_off", t, theme::kTextMuted, tr("Switched off; click to switch it on"), ImGui::GetTextLineHeight() + 8)) {
        if (!cfg_.tester_on) set_agent_on("tester", true);
        if (!cfg_.designer_on) set_agent_on("designer", true);
      }
    }
  }
  if (cfg_.auto_approve) {
    const std::string t = with_icon(Icon::Bolt, tr("Auto"));
    if (left() > ui::chip_width(t)) {
      ImGui::SameLine(0, 6);
      if (ui::chip("auto_on", t, theme::kYellow, tr("Changes are approved by themselves"), ImGui::GetTextLineHeight() + 8)) set_auto(false);
    }
  }
  const AiStatus ai = ai_status();
  if (!ai.text.empty()) {
    const std::string t = ai.ready ? ui::ellipsize(ai.text, fs * 14) : with_icon(Icon::Warning, ai.text);
    const float tw = ImGui::CalcTextSize(t.c_str()).x;
    if (left() > tw + fs * 1.5f) {
      const ImVec2 p(right - tw, y + (row - fs) * 0.5f);
      ImGui::SetCursorScreenPos(ImVec2(p.x - 4, y));
      if (ImGui::InvisibleButton("chat_ai", ImVec2(tw + 8, row))) open_ai_settings();
      ui::hand_on_hover();
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", tr("AI settings"));
      const float hot = anim::on(ImGui::GetItemID(), ImGui::IsItemHovered(), 0.12f);
      dl->AddText(p, ImGui::GetColorU32(theme::col(ai.ready ? theme::mix(theme::kTextMuted, theme::kText, hot) : theme::kOrange)), t.c_str());
    }
  }
  ImGui::SetCursorScreenPos(ImVec2(b.x - edge - row, y));
  bool send = false;
  // The yes to a client for the agents that wait goes out while a command runs: that command is what waits (ADR 0075).
  const bool serve = is_serve_request(chat_field_.text());
  if (busy && !serve) {
    // Send is Stop while a command runs, and ends it at once when it does not listen.
    const auto stopping = chat_->stopping_for();
    const bool kill = stopping && *stopping > kKillAfterS;
    if (ui::round_button("stop", kill ? Icon::Close : Icon::Stop, row, kill ? theme::kRed : theme::kCardHead,
                         stopping && !kill ? theme::kTextFaint : kill ? theme::kEditorBg : theme::kText,
                         kill ? tr("End it at once") : stopping ? tr("Stopping...") : tr("Stop"))) {
      if (kill) {
        chat_->kill();
      } else if (!stopping) {
        chat_->stop();
      }
    }
  } else {
    ImGui::BeginDisabled(empty);
    send = ui::round_button("send", Icon::ArrowUp, row, empty ? theme::kCardHead : theme::kAccent, empty ? theme::kTextFaint : IM_COL32_WHITE, tr("Send"));
    ImGui::EndDisabled();
  }
  if ((send || (enter && !chosen)) && (!busy || serve) && !empty) {
    const ChatMode mode = idea ? ChatMode::Idea : chat_mode_ == 1 ? ChatMode::Bug : ChatMode::Task;
    if (chat_->send(mode, chat_field_.text(), chat_scope_) || serve) chat_field_.set("");
    chat_focus_ = true;
  } else if (enter) {
    chat_focus_ = true;  // keep typing while the previous command runs
  }
}

// --- the dialog -----------------------------------------------------------------------------------

void Ui::chat_start(const Model* m, ImVec2 area, ImVec2 avail, float x, float col, float box_y, float box_h, float alpha) {
  // An empty conversation: a greeting over the box, a few things to start with under it.
  const float fs = ImGui::GetFontSize();
  const bool idea = m != nullptr && m->snap->blocks.empty() && !notes_;
  auto* dl = ImGui::GetWindowDrawList();
  ImFont* big = theme::display_font();
  const float size = std::round(fs * (col > fs * 26 ? 1.7f : 1.35f));
  const char* title = notes_ ? tr("What about your notes?") : idea ? tr("What are we building?") : tr("What's next?");
  const float tw = big->CalcTextSizeA(size, FLT_MAX, 0, title).x;
  const float ty = box_y - size - fs * 1.6f;
  const float cx = x + col * 0.5f;
  if (ty > area.y + fs) dl->AddText(big, size, ImVec2(cx - tw * 0.5f, ty), ImGui::GetColorU32(theme::col(theme::kText, alpha)), title);
  const float logo = fs * 3.4f;
  if (ty - logo > area.y + fs * 1.5f) draw_logo(dl, ImVec2(cx, ty - logo * 0.5f - fs * 0.9f), logo, -1.0f, alpha);
  if (alpha < 0.5f) return;
  struct Start {
    Icon icon;
    const char* text;
    std::string command;  // "" = the text goes into the box
    std::function<void()> act = {};
  };
  std::vector<Start> starts;
  std::string outside;  // code that no block has yet
  if (notes_) {
    starts = {{Icon::Search, tr("What are my notes about?"), ""}, {Icon::Link, tr("Which links are missing?"), ""}};
    if (m != nullptr && m->snap->blocks.empty()) {
      starts = {{Icon::Plus, tr("New note"), "", [this] {
                   note_dialog_ = "add_note";
                   note_target_.clear();
                   note_title_buf_.clear();
                   note_dialog_focus_ = true;
                 }}};
    }
  } else if (idea) {
    std::size_t n = 0;
    for (const auto& d : m->snap->drift) n += d.code == "D06" && d.block.empty() ? 1U : 0U;
    const auto proposed = std::find_if(m->changes.begin(), m->changes.end(), [](const core::Change& c) { return c.status.value == "pending"; });
    if (proposed != m->changes.end()) {  // after an import: the blocks of the code wait for a yes
      starts = {{Icon::Changes, tr("Look at the proposed schema"), "", [this, id = proposed->id] {
                   side_ = SideView::Changes;
                   settings_.show_side = true;
                   req_.change = id;
                   settings_changed();
                 }}};
    } else if (n > 0) {
      outside = fmt::format(fmt::runtime(tr("Code files without blocks: {}")), n);
      starts = {{Icon::Schema, tr("Make blocks of this code"), "/import"}};
    }
    starts.push_back({Icon::Plus, tr("Add block"), "", [this] {
                        dialog_ = "add_block";
                        target_.clear();
                      }});
    starts.push_back({Icon::Sketch, tr("Draw a prototype"), "", [this] { set_prototype(true); }});
  } else {
    starts = {{Icon::Check, tr("Check the project"), "/check"}, {Icon::Flask, tr("Run the tests"), "/test"}, {Icon::Ticket, tr("Run the ready tickets"), "/ticket run-ready"}};
  }
  float y = box_y + box_h + fs;
  ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
  if (!outside.empty()) {
    const float w = ImGui::CalcTextSize(outside.c_str()).x;
    dl->AddText(ImVec2(cx - w * 0.5f, y), ImGui::GetColorU32(theme::col(theme::kTextMuted)), outside.c_str());
    y += fs * 1.8f;
  }
  const float gap = 8;
  const float bh = ImGui::GetTextLineHeight() + 8;
  auto width = [](const Start& s) { return ui::icon_button_width(s.icon, s.text); };
  for (std::size_t i = 0; i < starts.size();) {
    std::size_t n = 0;
    float w = 0;
    while (i + n < starts.size() && (n == 0 || w + gap + width(starts[i + n]) <= col)) {
      w += (n == 0 ? 0 : gap) + width(starts[i + n]);
      ++n;
    }
    float bx = std::max(x, cx - w * 0.5f);
    if (y + bh > area.y + avail.y) break;
    for (std::size_t k = i; k < i + n; ++k) {
      const auto& s = starts[k];
      ImGui::SetCursorScreenPos(ImVec2(bx, y));
      if (ui::icon_button(("start" + std::to_string(k)).c_str(), s.icon, nullptr, false, s.text)) {
        if (s.act) {
          s.act();
        } else if (s.command.empty()) {
          chat_field_.set(s.text);
          chat_focus_ = true;
        } else {
          (void)chat_->send(ChatMode::Task, s.command);
        }
      }
      bx += width(s) + gap;
    }
    y += bh + gap;
    i += n;
  }
  ImGui::PopStyleVar();
}

float Ui::chat_waiting(float x, float y, float col, bool draw) {
  // Turns of the agents that wait for their MCP client (a mode or a level of it).
  if (!cfg_.has_mcp_tier() || mcp_waiting().empty()) return 0;
  const auto& waiting = mcp_waiting();
  const float fs = ImGui::GetFontSize();
  const float h = std::round(fs * 2.2f);
  if (!draw) return h + 6;
  std::int64_t oldest = core::unix_now();
  for (const auto& t : waiting) {
    if (!t.taken) oldest = std::min(oldest, t.ts);
  }
  // A client that starts by itself (ADR 0075, 0076) needs a moment; where none does, the user lets it or tells theirs.
  std::string starter;
  for (const auto& t : waiting) {
    if (auto id = llm::launch_client_for(t.client, launch_clients_); !id.empty()) {
      starter = llm::mcp_client_name(id);
      break;
    }
  }
  const bool by_itself = !launch_now_.empty() && (!starter.empty() || launch_now_ != "auto");
  const bool nobody = core::unix_now() - oldest >= (by_itself ? 30 : 3);
  auto* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(ImVec2(x, y), ImVec2(x + col, y + h), ImGui::GetColorU32(theme::col(theme::kYellow, 0.09f)), 8.0f);
  const std::string say = kServeRequest;
  const bool start = nobody && !by_itself && !starter.empty();
  const float start_w = start ? ui::icon_button_width(Icon::Play, starter.c_str()) + fs * 0.4f : 0;
  std::string text = fmt::format(fmt::runtime(tr("Waiting for the MCP client: {}")), waiting.size());
  const std::string hint = fmt::format(fmt::runtime(tr("Tell it: {}")), say);
  if (nobody && !start) text += ". " + hint;  // next to the button there is no room for it: it is in the tooltip
  text = with_icon(Icon::Clock, text);
  const float room = col - fs * 1.4f - start_w - (nobody ? ui::icon_button_width(Icon::Copy, "") + fs * 0.6f : 0);
  dl->AddText(ImVec2(x + fs * 0.7f, y + (h - fs) * 0.5f), ImGui::GetColorU32(theme::col(theme::kYellow)), ui::ellipsize(text, room).c_str());
  ImGui::SetCursorScreenPos(ImVec2(x, y));
  ImGui::Dummy(ImVec2(room, h));
  ImGui::SetItemTooltip("%s", (waiting.front().role + " " + waiting.front().block + (nobody ? "\n" + hint : "")).c_str());
  if (nobody) {
    ImGui::SetCursorScreenPos(ImVec2(x + col - fs * 0.6f - ui::icon_button_width(Icon::Copy, ""), y + (h - fs - 8) * 0.5f));
    ui::copy_button("copy_serve", say);
  }
  if (start) {
    ImGui::SetCursorScreenPos(ImVec2(x + col - fs * 0.6f - ui::icon_button_width(Icon::Copy, "") - start_w, y + (h - fs - 8) * 0.5f));
    if (ui::icon_button("start_client", Icon::Play, tr("Let it answer these agents"), false, starter.c_str())) (void)chat_->serve_agents();
  }
  return h + 6;
}

void Ui::chat_dialog(const Model* m, bool inside_editor) {
  const float fs = ImGui::GetFontSize();
  const ImVec2 area = ImGui::GetCursorScreenPos();
  const ImVec2 avail = ImGui::GetContentRegionAvail();
  const float pad = std::round(fs * 1.0f);
  const float col = std::max(fs * 10, std::floor(std::min(avail.x - pad * 2, fs * 48)));
  const float x = area.x + std::floor((avail.x - col) * 0.5f);
  const bool blank = chat_cache_.empty();
  // The box: in the middle until there is a conversation, then at the bottom.
  const float edge = std::round(fs * 0.6f);
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(std::round(fs * 0.4f), std::round(fs * 0.5f)));
  const float box_h = chat_field_.height(col - edge * 2, 9) + edge * 1.6f + std::round(fs * 2.1f);
  ImGui::PopStyleVar();
  const float wait_h = chat_waiting(0, 0, col, false);
  const float down = anim::ease_out(anim::on(ImGui::GetID("chat_down"), !blank, 0.32f));
  const float low = area.y + avail.y - box_h - pad;
  const float mid = std::min(low, area.y + std::max(fs * 9, (avail.y - box_h) * 0.46f));
  const float y = std::round(mid + (low - mid) * down);
  if (!blank) {
    const float h = y - wait_h - area.y - fs * 0.5f;
    ImGui::BeginChild("conversation", ImVec2(avail.x, std::max(fs * 2, h)), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
    chat_sel_.begin();
    const bool at_bottom = ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 4;
    const float ind = x - ImGui::GetWindowPos().x;
    ImGui::Indent(ind);
    const bool busy = chat_->busy();
    for (std::size_t n = 0; n < chat_turns_.size(); ++n) {
      const auto& t = chat_turns_[n];
      const bool last = n + 1 == chat_turns_.size();
      const bool running = last && busy;
      ImGui::PushID(static_cast<int>(t.user == ChatTurn::kNone ? 0 : t.user + 1));
      ImGui::Dummy(ImVec2(1, fs * (n == 0 ? 0.6f : 1.2f)));
      if (t.user != ChatTurn::kNone) chat_user(m, chat_cache_[t.user], x, col);
      if (!t.steps.empty() || running) {
        ImGui::Dummy(ImVec2(1, fs * 0.2f));
        chat_steps(t, col, running);
      }
      for (std::size_t i : t.answers) {
        ImGui::PushID(static_cast<int>(i));
        ImGui::Dummy(ImVec2(1, fs * 0.3f));
        chat_answer(m, i, col, last && i == t.answers.back());
        ImGui::PopID();
      }
      ImGui::PopID();
    }
    if (m != nullptr && !m->active.empty()) {
      // Who works right now; a click opens every step.
      ImGui::Dummy(ImVec2(1, fs * 0.3f));
      for (const auto& r : m->active) {
        ImGui::PushID(r.journal.filename().string().c_str());
        const std::string label = tr_role(r.role) + " " + r.block + "  " + duration_text(core::unix_now() - r.started);
        if (ui::icon_button("watch", Icon::Agent, tr("Every step"), false, ui::ellipsize(label, col - fs * 3).c_str())) open_live(r.journal.filename().string());
        ImGui::PopID();
      }
    }
    ImGui::Dummy(ImVec2(1, fs * 0.8f));
    ImGui::Unindent(ind);
    if (chat_scroll_ > 0) {
      ImGui::SetScrollY(ImGui::GetScrollMaxY() + avail.y);
      --chat_scroll_;  // again on the next frames: the height of boxes is known a frame after they are drawn
    }
    chat_sel_.end();
    ImGui::EndChild();
    if (!at_bottom && chat_scroll_ == 0) {  // back to the newest message
      const float d = std::round(fs * 2.0f);
      ImGui::SetCursorScreenPos(ImVec2(x + (col - d) * 0.5f, y - wait_h - d - fs * 0.8f));
      ImGui::BeginChild("to_end", ImVec2(d, d), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar);
      if (ui::round_button("end", Icon::ChevronDown, d, theme::kCardHead, theme::kText)) chat_scroll_ = 1;
      ImGui::EndChild();
    }
  }
  if (down < 0.99f) chat_start(m, area, avail, x, col, y, box_h, 1.0f - down);
  (void)chat_waiting(x, y - wait_h, col, true);
  chat_box(m, ImVec2(x, y), col, box_h, inside_editor);
  ImGui::SetCursorScreenPos(ImVec2(area.x, area.y + avail.y));
  ImGui::Dummy(ImVec2(0, 0));
}

// --- live feed --------------------------------------------------------------------------------

void Ui::live_step(const FeedRun& run, const FeedStep& s, std::size_t i) {
  ImGui::PushID(static_cast<int>(i));
  std::string key = run.journal + "#" + std::to_string(i);
  bool open = live_open_.contains(key);
  auto toggle = [&](bool more) {
    if (!more) return;
    if (ImGui::SmallButton(open ? tr("less") : tr("more"))) {
      if (open) {
        live_open_.erase(key);
      } else {
        live_open_.insert(key);
      }
    }
    ui::hand_on_hover();
  };
  switch (s.kind) {
    case FeedStep::Kind::Start: {
      ImGui::TextColored(kAgent, "%s", with_icon(Icon::Play, fmt::format("{} {} · {}", tr("start"), when(s.ts), tr_role(s.title))).c_str());
      auto [head, more] = head_lines(s.text, open ? 100000 : 4);
      ImGui::Indent();
      chat_sel_.text("task", head, kResult, theme::mono_font());
      toggle(more || open);
      ImGui::Unindent();
      break;
    }
    case FeedStep::Kind::Think: {
      std::string title = with_icon(Icon::Info, tr("thinks"));
      if (s.reasoning_tokens > 0) title += fmt::format("  ({} {})", s.reasoning_tokens, tr("tokens"));
      ImGui::TextColored(kThink, "%s", title.c_str());
      auto [head, more] = head_lines(s.text, open ? 100000 : 3);
      ImGui::Indent();
      chat_sel_.text("think", head, kThink);
      toggle(more || open);
      ImGui::Unindent();
      break;
    }
    case FeedStep::Kind::Text: {
      ImGui::Indent();
      chat_sel_.text("text", s.text, ImGui::GetStyleColorVec4(ImGuiCol_Text));
      ImGui::Unindent();
      break;
    }
    case FeedStep::Kind::Call: {
      ImGui::TextColored(kCall, "%s", (std::string("→ ") + s.title).c_str());
      auto [head, more] = head_lines(s.text, open ? 100000 : (s.title == "report" || s.title == "dispatch" ? 12 : 3));
      ImGui::Indent();
      chat_sel_.text("args", head, ImGui::GetStyleColorVec4(ImGuiCol_Text), theme::mono_font());
      toggle(more || open);
      ImGui::Unindent();
      break;
    }
    case FeedStep::Kind::Result: {
      ImVec4 c = s.error ? theme::col(theme::kRed) : kResult;
      ImGui::TextColored(c, "%s", (std::string("← ") + s.title + (s.error ? "  " + std::string(tr("error")) : "")).c_str());
      auto [head, more] = head_lines(s.text, open ? 100000 : (s.error ? 6 : 2));
      ImGui::Indent();
      chat_sel_.text("res", head, c, theme::mono_font());
      toggle(more || open);
      ImGui::Unindent();
      break;
    }
    case FeedStep::Kind::End:
      ImGui::TextColored(kAgent, "%s", with_icon(Icon::Check, fmt::format("{} {}", tr("end"), s.text.empty() ? s.title : s.text)).c_str());
      break;
    case FeedStep::Kind::Error:
      ImGui::TextColored(theme::col(theme::kRed), "%s", icon(Icon::Error));
      ImGui::SameLine();
      chat_sel_.text("err", s.text, theme::col(theme::kRed));
      break;
    case FeedStep::Kind::Cancelled:
      ImGui::TextColored(theme::col(theme::kYellow), "%s", with_icon(Icon::Stop, tr("stopped by the user")).c_str());
      break;
  }
  ImGui::PopID();
}

void Ui::chat_live(const Model* m) {
  if (m == nullptr || !feed_) return;
  // The run to show: the chosen one, or (following) the newest active run.
  if (live_follow_ && !m->active.empty()) {
    const auto* newest = &m->active.front();
    for (const auto& a : m->active) {
      if (a.started > newest->started) newest = &a;
    }
    auto j = newest->journal.filename().string();
    if (j != live_journal_) {
      live_journal_ = j;
      live_seen_ = 0;
    }
  }
  if (live_journal_.empty() && !m->runs.empty()) live_journal_ = m->runs.back().journal;
  const float fs = ImGui::GetFontSize();
  const float avail_w = ImGui::GetContentRegionAvail().x;
  const float avail_h = ImGui::GetContentRegionAvail().y;
  std::set<std::string> active;
  for (const auto& a : m->active) active.insert(a.journal.filename().string());
  // Active runs, then recent ones.
  bool picked = false;
  auto row = [&](const std::string& journal, const std::string& title, const std::string& sub, bool is_active) {
    ImGui::PushID(journal.c_str());
    const float line = ImGui::GetTextLineHeight();
    const ImVec2 size(ImGui::GetContentRegionAvail().x, std::round(line * 2.9f));
    const ImVec2 mn = ImGui::GetCursorScreenPos();
    const ImVec2 mx(mn.x + size.x, mn.y + size.y);
    if (ImGui::InvisibleButton("r", size)) {
      live_journal_ = journal;
      live_follow_ = false;
      live_seen_ = 0;
      picked = true;
    }
    ui::hand_on_hover();
    auto* dl = ImGui::GetWindowDrawList();
    ui::row_highlight(dl, ImGui::GetItemID(), mn, mx, ImGui::IsItemHovered(), journal == live_journal_);
    const float a = is_active ? static_cast<float>(0.6 + 0.4 * std::sin(pulse_ * 5.0)) : 1.0f;
    const ImVec4 dot = is_active ? theme::col(theme::kYellow, a) : theme::col(theme::kTextFaint);
    dl->AddCircleFilled(ImVec2(mn.x + fs * 0.8f, mn.y + line * 0.95f), 3.5f, ImGui::GetColorU32(dot));
    const float tx = mn.x + fs * 1.5f;
    const float room = mx.x - tx - 4;
    dl->AddText(ImVec2(tx, mn.y + line * 0.4f), ImGui::GetColorU32(ImGuiCol_Text), ui::ellipsize(title, room).c_str());
    dl->AddText(ImVec2(tx, mn.y + line * 1.55f), ImGui::GetColorU32(ImGuiCol_TextDisabled), ui::ellipsize(sub, room).c_str());
    ImGui::PopID();
  };
  auto list = [&] {
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8, 2));
    for (const auto& a : m->active) {
      row(a.journal.filename().string(), tr_role(a.role) + " " + a.block,
          (a.ticket.empty() ? std::string() : a.ticket + "  ") + duration_text(core::unix_now() - a.started), true);
    }
    int shown = 0;
    for (auto it = m->runs.rbegin(); it != m->runs.rend() && shown < 60; ++it) {
      if (it->journal.empty() || active.contains(it->journal)) continue;
      ++shown;
      row(it->journal, tr_role(it->role) + " " + it->block, fmt::format("{}  {}  ${:.2f}", when(it->ts), it->ticket, it->cost_usd), false);
    }
    ImGui::PopStyleVar();
  };
  if (avail_w >= fs * 42) {
    if (live_list_w_ <= 0) live_list_w_ = std::min(260.0f, avail_w * 0.32f);
    live_list_w_ = std::clamp(live_list_w_, 160.0f, std::max(160.0f, avail_w - 260.0f));
    ImGui::BeginChild("runs", ImVec2(live_list_w_, avail_h), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
    list();
    ImGui::EndChild();
    ImGui::SameLine(0, 2);
    ui::vsplitter("live_split", &live_list_w_, 160.0f, 260.0f, avail_w, avail_h);
    ImGui::SameLine(0, 8);
  } else {
    // A narrow panel: the run is chosen from a list that opens over its steps.
    std::string label = tr("Run of an agent");
    if (!live_journal_.empty()) {
      const FeedRun& r = feed_->load(live_journal_);
      label = tr_role(r.role) + " " + r.block;
    }
    ImGui::SetNextItemWidth(avail_w);
    ImGui::SetNextWindowSizeConstraints(ImVec2(avail_w, 0), ImVec2(avail_w, avail_h * 0.7f));
    if (ImGui::BeginCombo("##run", label.c_str(), ImGuiComboFlags_HeightLargest)) {
      list();
      if (picked) ImGui::CloseCurrentPopup();
      ImGui::EndCombo();
    }
    ImGui::Spacing();
  }
  // The steps of the run.
  ImGui::BeginChild("steps", ImVec2(0, 0), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
  if (live_journal_.empty()) {
    ui::muted("%s", tr("No agent has run yet"));
    ImGui::EndChild();
    return;
  }
  const FeedRun& run = feed_->load(live_journal_);
  bool is_active = active.contains(live_journal_);
  const std::string state = is_active ? duration_text(core::unix_now() - run.start)
                                      : fmt::format("{}  {}  ${:.3f}", run.outcome, duration_text(run.end - run.start), run.cost);
  ImGui::AlignTextToFramePadding();
  ImGui::TextColored(is_active ? theme::col(theme::kYellow) : theme::col(theme::kTextMuted), "%s", ui::ellipsize(run.model + "  " + state, ImGui::GetContentRegionAvail().x).c_str());
  ImGui::SetItemTooltip("%s", (when(run.start) + (run.end > 0 ? " - " + when(run.end) : "")).c_str());
  if (!run.ticket.empty()) {
    ui::same_line_if_fits(ui::icon_button_width(Icon::Ticket, run.ticket.c_str()), 8);
    if (ui::icon_button("run_ticket", Icon::Ticket, tr("Open the ticket"), false, run.ticket.c_str())) {
      req_.ticket = run.ticket;
      bottom_select_ = "tickets";
      settings_.show_bottom = true;
    }
  }
  if (is_active) {
    for (const auto& a : m->active) {
      if (a.journal.filename().string() != live_journal_) continue;
      ui::same_line_if_fits(a.stopping ? ImGui::CalcTextSize(tr("Stopping...")).x : ui::icon_button_width(Icon::Stop, nullptr), 4);
      if (a.stopping) {
        ui::muted("%s", tr("Stopping..."));
      } else if (ui::icon_button("stop_run", Icon::Stop, ui::tip(tr("Stop"), tr("After its current step")).c_str())) {
        w_.stop_run(a.journal);
      }
    }
  }
  if (!live_follow_ && !m->active.empty() && !is_active) {
    ui::same_line_if_fits(ui::icon_button_width(Icon::Eye, nullptr), 4);
    if (ui::icon_button("follow", Icon::Eye, tr("Who works now"))) live_follow_ = true;
  }
  ui::same_line_if_fits(ui::icon_button_width(Icon::Copy, ""), 4);
  std::string all;
  for (const auto& s : run.steps) all += s.title + (s.title.empty() ? "" : ": ") + s.text + "\n\n";
  ui::copy_button("copy_run", all);
  ImGui::Separator();
  ImGui::BeginChild("feed", ImVec2(0, 0));
  chat_sel_.begin();
  bool at_bottom = ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 4;
  for (std::size_t i = 0; i < run.steps.size(); ++i) {
    live_step(run, run.steps[i], i);
    ImGui::Spacing();
  }
  if (is_active) {
    float a = static_cast<float>(0.6 + 0.4 * std::sin(pulse_ * 5.0));
    // A turn no MCP client has taken waits for it: say for whom and how long, not that the agent thinks.
    std::string doing = tr("Thinking...");
    if (const auto* w = waiting_turn(mcp_waiting(), run.journal)) {
      const std::string who = w->client.empty() ? std::string(tr("an MCP client")) : llm::mcp_client_name(w->client);
      doing = fmt::format(fmt::runtime(tr("Waits for {} ({})")), who, duration_text(core::unix_now() - w->ts));
    }
    ImGui::TextColored(theme::col(theme::kYellow, a), "%s", with_icon(Icon::Agent, doing).c_str());
  }
  // New steps scroll into view while the reader is at the bottom (or just opened the run).
  if (run.steps.size() != live_seen_ && (at_bottom || live_seen_ == 0)) ImGui::SetScrollHereY(1.0f);
  live_seen_ = run.steps.size();
  chat_sel_.end();
  ImGui::EndChild();
  ImGui::EndChild();
}

// --- window -----------------------------------------------------------------------------------

bool Ui::chat_in_editor(const Model* m) const {
  return chat_ != nullptr && m != nullptr && m->snap->blocks.empty() && !proto_on_ && editor_tab_ == "#schema";
}

void Ui::draw_chat(const Model* m, bool inside_editor) {
  sync_chat();
  if (chat_tab_select_ >= 0) chat_tab_ = std::exchange(chat_tab_select_, -1);
  // Agents have run: their steps are one click away.
  if (m != nullptr && (!m->runs.empty() || !m->active.empty())) {
    ImGui::SetCursorPos(ImVec2(ImGui::GetCursorPosX() + ImGui::GetFontSize() * 0.4f, ImGui::GetCursorPosY() + 2));
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ui::text_tabs("chat_tabs", {{tr("Dialog"), 0}, {tr("Agents"), static_cast<int>(m->active.size())}}, &chat_tab_);
    const ImVec2 p = ImGui::GetWindowPos();
    const float y = ImGui::GetItemRectMax().y;
    if (!inside_editor && tile_alone()) {
      const ImVec2 after = ImGui::GetCursorScreenPos();
      ImGui::SetCursorScreenPos(ImVec2(ImGui::GetItemRectMax().x + 4, at.y + (y - at.y - ImGui::GetFrameHeight()) * 0.5f));
      if (tile_header(Tile::Chat, "")) show_chat_ = false;
      ImGui::SetCursorScreenPos(after);
    }
    ImGui::GetWindowDrawList()->AddLine(ImVec2(p.x, y), ImVec2(p.x + ImGui::GetWindowWidth(), y), ImGui::GetColorU32(theme::col(theme::kBorder)));
  } else {
    chat_tab_ = 0;
    if (!inside_editor && tile_alone()) {
      ImGui::SetCursorPos(ImVec2(ImGui::GetFontSize() * 0.9f, 8));
      if (tile_header(Tile::Chat, tr("Chat"))) show_chat_ = false;
    }
  }
  if (chat_tab_ == 0) {
    chat_dialog(m, inside_editor);
    return;
  }
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10, 8));
  ImGui::BeginChild("live", ImVec2(0, 0), ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoBackground);
  ImGui::PopStyleVar();
  chat_live(m);
  ImGui::EndChild();
}

void Ui::draw_chat_window(const Model* m) {
  // A project without blocks has the chat in the middle of the window (draw_editor); with its first
  // blocks the schema takes that place and the conversation goes on in its own panel.
  const bool inside = chat_in_editor(m);
  if (chat_was_inside_ && !inside && m != nullptr && !m->snap->blocks.empty() && !chat_cache_.empty()) show_chat_ = true;
  if (m != nullptr) chat_was_inside_ = inside;
  if (!show_chat_ || !chat_ || inside) return;
  if (chat_window_focus_) {
    ImGui::SetNextWindowFocus();
    chat_window_focus_ = false;
  }
  // A tile like the panels (ADR 0032): a column of its own at the right by default.
  if (begin_tile(Tile::Chat, tr("Chat"), &show_chat_, theme::kSideBg, ImVec2(0, 0), ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
    draw_chat(m, false);
  }
  ImGui::End();
}

}  // namespace kk::gui
