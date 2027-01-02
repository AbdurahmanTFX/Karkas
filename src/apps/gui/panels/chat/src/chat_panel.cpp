#include "kk/gui/chat_panel.hpp"

#include <fmt/format.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "kk/agents/notes_agent.hpp"
#include "kk/analysis/snapshot.hpp"
#include "kk/base/markdown.hpp"
#include "kk/base/text.hpp"
#include "kk/gui/ai_link.hpp"
#include "kk/gui/anim.hpp"
#include "kk/gui/block_look.hpp"
#include "kk/gui/brand.hpp"
#include "kk/gui/chat.hpp"
#include "kk/gui/chat_view.hpp"
#include "kk/gui/design.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/gui/icons.hpp"
#include "kk/gui/markdown_text.hpp"
#include "kk/gui/proposals.hpp"
#include "kk/gui/selectable.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/theme_colors.hpp"
#include "kk/gui/tier_combo.hpp"
#include "kk/gui/tiles.hpp"
#include "kk/gui/time_text.hpp"
#include "kk/gui/widgets.hpp"
#include "kk/gui/worker.hpp"
#include "kk/models/clients.hpp"
#include "kk/models/health.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/tickets.hpp"
#include "text_lines.hpp"

namespace kk::gui {

namespace {

constexpr double kKillAfterS = 5.0;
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

// What a message was about, as it is kept with it.
ChatScope scope_of(const ChatEntry& e) {
  if (e.scope.starts_with("block ")) return {ChatScope::Kind::Block, e.scope.substr(6)};
  if (e.scope.starts_with("ticket ")) return {ChatScope::Kind::Ticket, e.scope.substr(7)};
  return {};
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

const project::Change* change_of(const Model* m, const std::string& id) {
  if (m == nullptr) return nullptr;
  const auto it = std::ranges::find(m->changes, id, &project::Change::id);
  return it == m->changes.end() ? nullptr : &*it;
}

const analysis::TicketRow* ticket_of(const Model* m, const std::string& id) {
  if (m == nullptr || id.empty()) return nullptr;
  const auto it = std::ranges::find(m->snap->tickets, id, &analysis::TicketRow::id);
  return it == m->snap->tickets.end() ? nullptr : &*it;
}

}  // namespace

// --- scope of a message (ADR 0034) -------------------------------------------------------------

void ChatPanel::follow_selection(const Model& m) {
  // The last block or ticket the user selected is what a message is about; the whole project when
  // the project itself is selected (an empty place of the top level, the top level entered).
  // Blocks selected with Ctrl+Shift come first: a message stays inside them until Esc (docs/adr/0072).
  std::erase_if(s_.lit.picked, [&](const std::string& id) { return m.snap->block(id) == nullptr; });
  const bool picks_changed = s_.lit.picked != scope_seen_picks_;
  if (picks_changed || s_.req.selected != s_.chat_scope_seen) {
    scope_seen_picks_ = s_.lit.picked;
    s_.chat_scope_seen = s_.req.selected;
    if (picks_changed && !s_.lit.picked.empty()) {
      s_.chat_scope = {ChatScope::Kind::Block, base::join(s_.lit.picked, ", ")};
    } else if (s_.lit.picked.empty()) {
      s_.chat_scope = s_.req.selected.empty() || !s_.within(s_.req.selected) ? whole() : ChatScope{ChatScope::Kind::Block, s_.req.selected};
    }
  }
  if (s_.req.ticket != scope_seen_ticket_) {
    scope_seen_ticket_ = s_.req.ticket;
    if (!s_.req.ticket.empty()) s_.chat_scope = {ChatScope::Kind::Ticket, s_.req.ticket};
  }
  // Gone (removed block, cleared ticket): the whole project.
  bool known = true;
  if (s_.chat_scope.kind == ChatScope::Kind::Block) {
    for (const auto& id : project::scope_blocks(s_.chat_scope.id)) known = known && m.snap->block(id) != nullptr;
  }
  if (s_.chat_scope.kind == ChatScope::Kind::Ticket) {
    known = std::any_of(m.snap->tickets.begin(), m.snap->tickets.end(), [&](const analysis::TicketRow& t) { return t.id == s_.chat_scope.id; });
  }
  if (!known) s_.chat_scope = whole();
}

ChatScope ChatPanel::whole() const { return s_.seen.block.empty() ? ChatScope{} : ChatScope{ChatScope::Kind::Block, s_.seen.block}; }

// --- the conversation ---------------------------------------------------------------------------

void ChatPanel::sync() {
  if (s_.chat.serial() != serial_) {
    serial_ = s_.chat.serial();
    auto now = s_.chat.entries();
    shown_.resize(std::min(shown_.size(), static_cast<std::size_t>(std::ranges::mismatch(cache_, now).in1 - cache_.begin())));  // what was read stays
    cache_ = std::move(now);
    turns_ = chat_turns(cache_);
    left_.clear();
    for (const auto& t : turns_) {
      const bool talk = t.user != ChatTurn::kNone && cache_[t.user].mode == "talk";
      left_.push_back(talk ? left_by(cache_, t) : ChatLeft{});
    }
    scroll_ = 4;
  }
  if (colors_ != theme::version()) {  // another palette: the texts take its colors
    colors_ = theme::version();
    shown_.clear();
  }
  while (shown_.size() < cache_.size()) shown_.push_back(read(shown_.size()));
}

ChatPanel::Shown ChatPanel::read(std::size_t i) const {
  const auto& e = cache_[i];
  Shown s;
  if (e.kind == ChatEntry::Kind::Said) s.words = ui::md_pieces(e.text);
  if (e.kind != ChatEntry::Kind::Result) return s;
  std::string mode = e.mode;
  for (std::size_t k = i; mode.empty() && k-- > 0;) {  // an answer of the notes assistant from before it had a mode
    if (cache_[k].kind == ChatEntry::Kind::User) mode = cache_[k].mode.empty() ? "command" : cache_[k].mode;
  }
  if (mode == "talk" || mode == "notes") {
    s.words = ui::md_pieces(e.text);
  } else {
    s.answer = read_answer(e.text);
    if (e.text.starts_with('@')) s.spans = ui::ksl_spans(e.text);  // KSL; other output keeps one color
  }
  s.next = next_commands(e.text);
  s.changes = changes_in(e.text);
  s.proposals = agents::proposals_in(e.text);
  return s;
}

void ChatPanel::user_turn(const Model* m, const ChatEntry& e, float x, float col) {
  const float fs = ImGui::GetFontSize();
  const bool command = e.mode == "command";
  // What it was about, over the message: only when it is not the whole project.
  std::string about;
  if (e.mode == "bug") about = with_icon(Icon::Warning, tr("Bug"));
  if (e.mode == "task" && e.agent.empty()) about = with_icon(Icon::Ticket, tr("Task"));
  if (!e.agent.empty()) about += (about.empty() ? "" : "   ") + with_icon(Icon::Agent, agent_title(e.agent));
  if (e.scope.starts_with("block ")) {
    about += (about.empty() ? "" : "   ") + with_icon(s_.notes ? Icon::File : Icon::Cube, blocks_title(m, e.scope.substr(6), true));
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
  if (e.ts > 0 && ImGui::IsMouseHoveringRect(a, b) && ImGui::IsWindowHovered()) ImGui::SetItemTooltip("%s", when(e.ts).c_str());
  ImGui::SetCursorScreenPos(ImVec2(a.x + pad.x, a.y + pad.y));
  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + most + 1);
  sel_.set_leading(1.4f);
  sel_.text("msg", e.text, theme::col(theme::kText), font);
  sel_.set_leading(1.0f);
  ImGui::PopTextWrapPos();
  ImGui::SetCursorScreenPos(ImVec2(x, b.y));
  ImGui::Dummy(ImVec2(1, 0));
}

void ChatPanel::waiting_turns(const Model* m, float x, float col) {
  // Messages that go out when the present one is answered; until then each can be taken back into the box. One left by a window that was
  // closed goes out when the human says so.
  const auto waiting = s_.chat.waiting();
  const float fs = ImGui::GetFontSize();
  for (std::size_t i = 0; i < waiting.size(); ++i) {
    ImGui::PushID("waiting");
    ImGui::PushID(static_cast<int>(i));
    ImGui::Dummy(ImVec2(1, fs * 0.8f));
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * 0.55f);
    const auto& [text, held] = waiting[i];
    user_turn(m, {.kind = ChatEntry::Kind::User, .text = text, .mode = text.starts_with('/') ? "command" : "talk"}, x, col);
    ImGui::PopStyleVar();
    const std::string say = with_icon(Icon::Clock, held ? tr("Not sent") : tr("Waits its turn"));
    const float w = ImGui::CalcTextSize(say.c_str()).x + fs * 0.4f + ui::icon_button_width(Icon::Close, nullptr) +
                    (held ? ui::icon_button_width(Icon::ArrowUp, tr("Send")) + fs * 0.4f : 0.0f);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos(ImVec2(x + col - w, at.y));
    ImGui::AlignTextToFramePadding();
    ui::muted("%s", say.c_str());
    if (held && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tr("The window was closed before its turn came"));
    ImGui::SameLine(0, fs * 0.4f);
    if (held) {
      if (ui::icon_button("go", Icon::ArrowUp, nullptr, false, tr("Send"))) s_.chat.let_go(i);
      ImGui::SameLine(0, fs * 0.4f);
    }
    if (ui::icon_button("back", Icon::Close, tr("Do not send it: back into the box"))) {
      const auto back = s_.chat.take_back(i);
      field_.set(base::trim(field_.text()).empty() ? back : field_.text() + "\n" + back);
      s_.ask.chat_box = true;
    }
    ImGui::PopID();
    ImGui::PopID();
  }
}

void ChatPanel::parts_of(const ChatTurn& t, float col, bool running) {
  // What the assistant said and did before its answer, in that order; of a command, its steps.
  const float fs = ImGui::GetFontSize();
  bool at_work = false;  // the line of steps that goes on is there
  for (std::size_t k = 0; k < t.parts.size(); ++k) {
    const auto& part = t.parts[k];
    ImGui::PushID(static_cast<int>(k));
    if (!part.steps.empty()) {
      const std::size_t first = part.steps.front();
      const std::size_t end = part.said != ChatTurn::kNone ? part.said : t.answers.empty() ? part.steps.back() : std::max(part.steps.back(), t.answers.back());
      const std::int64_t from = cache_[first == 0 ? 0 : first - 1].ts;
      at_work = running && k + 1 == t.parts.size() && part.said == ChatTurn::kNone;
      ImGui::Dummy(ImVec2(1, fs * 0.2f));
      steps_of(part.steps, from > 0 ? cache_[end].ts - from : 0, col, at_work);
    }
    if (part.said != ChatTurn::kNone) {
      ImGui::Dummy(ImVec2(1, fs * 0.3f));
      words_of(part.said, col);
    }
    ImGui::PopID();
  }
  if (running && !at_work) {
    ImGui::PushID(static_cast<int>(t.parts.size()));
    ImGui::Dummy(ImVec2(1, fs * 0.2f));
    steps_of({}, 0, col, true);
    ImGui::PopID();
  }
}

void ChatPanel::words_of(std::size_t i, float col) {
  // What an assistant wrote. A link leads to a file of the project in its tab, or out to the browser.
  sel_.set_message(cache_[i].text);
  const auto href = ui::markdown_text(sel_, "words", shown_[i].words, col);
  sel_.set_message({});
  if (href.empty()) return;
  if (base::md::is_url(href)) {
    s_.worker.open_link("", href);
    return;
  }
  std::error_code ec;
  if (const auto f = project_file(s_.root, href); f && std::filesystem::is_regular_file(s_.root / f->first, ec)) s_.open_file(f->first, f->second);
}

void ChatPanel::steps_of(const std::vector<std::size_t>& steps, std::int64_t seconds, float col, bool running) {
  const float fs = ImGui::GetFontSize();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  bool* open = ImGui::GetStateStorage()->GetBoolRef(ImGui::GetID("steps"), false);
  const float h = std::round(fs * 1.9f);
  const bool more = steps.size() > 1 || (running && !steps.empty());  // the only step is the line itself
  if (ImGui::InvisibleButton("steps", ImVec2(col, h)) && more) *open = !*open;
  if (more) ui::hand_on_hover();
  const float hot = anim::on(ImGui::GetItemID(), ImGui::IsItemHovered() && more, 0.12f);
  const float o = anim::on(ImHashStr("open", 0, ImGui::GetItemID()), *open, 0.16f);
  // While it runs: the step it is at. Then: how many there were, and how long it took.
  std::string text = tr("Thinking...");
  for (std::size_t i : steps) {
    if (cache_[i].kind == ChatEntry::Kind::Progress) text = cache_[i].text;
  }
  if (!running) {
    text = steps.size() == 1 ? cache_[steps[0]].text : fmt::format(fmt::runtime(tr("Steps: {}")), steps.size());
    if (seconds >= 2) text += (steps.size() == 1 ? " · " : ", ") + duration_text(seconds);
  }
  auto* dl = ImGui::GetWindowDrawList();
  const ImVec2 c(p.x + fs * 0.8f, p.y + h * 0.5f);
  if (running) {
    draw_logo(dl, c, fs * 1.5f, static_cast<float>(std::fmod(s_.pulse * 0.45, 1.0)));
  } else {
    const ImVec2 is = ImGui::CalcTextSize(icon(Icon::Check));
    dl->AddText(ImVec2(c.x - is.x * 0.5f, c.y - fs * 0.5f), ImGui::GetColorU32(theme::col(theme::kTextFaint)), icon(Icon::Check));
  }
  const float tx = p.x + fs * 2.0f;
  const std::string line = ui::ellipsize(text, col - fs * 3.4f);
  const ImU32 tc = theme::mix(theme::kTextMuted, theme::kText, std::max(hot, running ? static_cast<float>(0.35 + 0.35 * std::sin(s_.pulse * 4.0)) : 0.0f));
  dl->AddText(ImVec2(tx, c.y - fs * 0.5f), ImGui::GetColorU32(theme::col(tc)), line.c_str());
  if (more) {
    ui::chevron(dl, ImVec2(tx + ImGui::CalcTextSize(line.c_str()).x + fs * 0.9f, c.y + 1), fs * 0.8f, o, ImGui::GetColorU32(theme::col(tc)));
  }
  if (!*open || !more) return;
  const ImVec2 top = ImGui::GetCursorScreenPos();
  ImGui::Indent(fs * 2.0f);
  for (std::size_t i : steps) {
    const auto& e = cache_[i];
    ImGui::PushID(static_cast<int>(i));
    if (e.kind == ChatEntry::Kind::Progress) {
      sel_.text("prog", e.text, theme::col(theme::kTextMuted));
    } else {
      const bool warn = base::contains(e.text, " warn") || base::contains(e.text, " error");
      sel_.text("log", e.text, theme::col(warn ? theme::kOrange : theme::kTextFaint), theme::mono_font());
    }
    ImGui::PopID();
  }
  ImGui::Unindent(fs * 2.0f);
  dl->AddLine(ImVec2(c.x, top.y), ImVec2(c.x, ImGui::GetCursorScreenPos().y - 4), ImGui::GetColorU32(theme::col(theme::kBorder)));
}

void ChatPanel::output_text(const std::string& text, const std::vector<ui::TextSpan>& spans, float col, bool whole) {
  // The output of a command as it is, in the font of code; a long one is cut until it is asked for.
  const float fs = ImGui::GetFontSize();
  auto [head, more] = head_lines(text, static_cast<int>(kLongOutput));
  bool* all = ImGui::GetStateStorage()->GetBoolRef(ImGui::GetID("all"), whole);
  ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::col(theme::kEditorBg));
  ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 8.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(std::round(fs * 0.8f), std::round(fs * 0.6f)));
  ImGui::BeginChild("output", ImVec2(col, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_Borders);
  sel_.set_leading(1.2f);
  sel_.text("out", more && !*all ? head : text, theme::col(theme::kText), theme::mono_font(), &spans);
  sel_.set_leading(1.0f);
  ImGui::EndChild();
  ImGui::PopStyleVar(2);
  ImGui::PopStyleColor();
  if (more && !whole && ImGui::TextLink(*all ? tr("Less") : tr("Show all"))) *all = !*all;
}

void ChatPanel::yes(const std::string& what, const ChatEntry& asked) {
  // The human's yes under an answer of the assistant: the program approves, then the assistant goes on with what it was for.
  const auto words = what == "L0"    ? std::string(tr("I approve the schema (L0)"))
                     : what == "api" ? std::string(tr("I approve the api"))
                                     : fmt::format(fmt::runtime(tr("I approve {}")), what);
  if (s_.chat.approve(what, words, scope_of(asked))) yes_to_ = what;
}

void ChatPanel::change_card(const Model* m, const std::string& id, float col, const ChatEntry* asked) {
  // A change of the schema that waits for the human: what it is for, and what can be done with it.
  const auto* change = change_of(m, id);
  if (change == nullptr) return;  // named, but gone
  const bool waits = change->status.value == "pending";
  const bool said_yes = waits && yes_to_ == id && (s_.chat.busy() || !std::ranges::all_of(s_.chat.waiting(), &Chat::Waiting::held));  // the program is at it
  const bool pending = waits && !said_yes;
  const float fs = ImGui::GetFontSize();
  ImGui::PushID(id.c_str());
  ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::col(theme::kCardBg));
  ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 10.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(std::round(fs * 0.9f), std::round(fs * 0.7f)));
  ImGui::BeginChild("change", ImVec2(col, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_Borders);
  ImGui::TextColored(theme::col(pending ? theme::kOrange : theme::kTextMuted), "%s", with_icon(Icon::Changes, id).c_str());
  if (!pending) {
    ImGui::SameLine();
    ui::muted("%s", said_yes ? tr("being approved...") : change->status.value == "rejected" ? tr("rejected") : tr("approved"));
  }
  if (!change->reason.value.empty()) {
    ImGui::PushTextWrapPos(0);
    ImGui::TextUnformatted(change->reason.value.c_str());
    ImGui::PopTextWrapPos();
  }
  auto show = [&] {
    s_.shown.side = SideView::Changes;
    s_.settings.show_side = true;
    s_.req.change = id;
    s_.lit.ghost = true;
    s_.lit.ghost_shown.clear();
  };
  if (pending) {
    ImGui::Spacing();
    if (ui::primary_button(with_icon(Icon::Check, tr("Approve")))) {
      if (asked != nullptr && !s_.chat.busy()) {
        yes(id, *asked);
      } else {
        s_.worker.approve_change(id);
      }
    }
    ui::same_line_if_fits(ui::icon_button_width(Icon::Close, tr("Reject")), 6);
    if (ui::icon_button("reject_c", Icon::Close, nullptr, false, tr("Reject"))) s_.worker.reject_change(id);
    ui::same_line_if_fits(ui::icon_button_width(Icon::Schema, nullptr) + ui::icon_button_width(Icon::Pencil, nullptr) + 2, 6);
  }
  if (ui::icon_button("show_c", Icon::Schema, tr("Show on the schema"))) show();
  if (pending) {
    ImGui::SameLine(0, 2);
    if (ui::icon_button("edit_c", Icon::Pencil, tr("Edit"))) {
      show();
      s_.ask.edit_change = id;
    }
  }
  ImGui::EndChild();
  ImGui::PopStyleVar(2);
  ImGui::PopStyleColor();
  ImGui::PopID();
}

void ChatPanel::notice(const ChatEntry& e, float col, bool last) {
  // An error or a word of the program: a tinted box.
  const float fs = ImGui::GetFontSize();
  auto* dl = ImGui::GetWindowDrawList();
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
  sel_.set_leading(1.3f);
  sel_.text("err", text, theme::col(theme::kText));
  sel_.set_leading(1.0f);
  ImGui::PopTextWrapPos();
  ImGui::SetCursorScreenPos(ImVec2(a.x, a.y + h));
  ImGui::Dummy(ImVec2(1, 1));
  // A ticket the engine would not run again because nothing changed since (ADR 0020): the human may still want it.
  if (error && last && !s_.chat.busy() && !e.ticket.empty() && base::contains(e.text, "nothing changed since")) {
    ImGui::Dummy(ImVec2(1, fs * 0.2f));
    if (ui::icon_button("force", Icon::Play, tr("Run the ticket again although nothing changed since its last run"), false, tr("Run anyway"))) {
      (void)s_.chat.send("/ticket run " + e.ticket + " --force");
    }
  }
}

void ChatPanel::ticket_chips(const Model* m, const std::string& id, std::string status) {
  // Its state now (it may have gone on since), and the way to it.
  if (const auto* t = ticket_of(m, id)) status = t->status;
  ImGui::PushID(id.c_str());
  ui::chip("status", tr_ticket_status(status), ImGui::ColorConvertFloat4ToU32(ticket_status_color(status)));
  ImGui::SameLine(0, 6);
  if (ui::chip("ticket", with_icon(Icon::Ticket, id), theme::kTextMuted, tr("Open the ticket"))) {
    s_.req.ticket = id;
    s_.ask.bottom_tab = "tickets";
    s_.settings.show_bottom = true;
  }
  ImGui::PopID();
}

void ChatPanel::answer_turn(const Model* m, const ChatTurn& t, std::size_t i, const ChatLeft& left, float col, bool last) {
  const ChatEntry& e = cache_[i];
  const float fs = ImGui::GetFontSize();
  const auto& s = shown_[i];
  const bool result = e.kind == ChatEntry::Kind::Result;
  const bool busy = s_.chat.busy();
  const ChatEntry* asked = t.user != ChatTurn::kNone && cache_[t.user].mode == "talk" ? &cache_[t.user] : nullptr;  // the assistant answers it
  if (!result) {
    notice(e, col, last);
    if (left.tickets.empty() && left.changes.empty() && left.next.empty() && left.proposals.empty()) return;
  } else if (!s.answer.ticket.empty()) {
    // A ticket, then what was done, in words.
    ticket_chips(m, s.answer.ticket, s.answer.status);
    if (!s.answer.cost.empty()) {
      ImGui::SameLine(0, 10);
      ImGui::SetCursorPosY(ImGui::GetCursorPosY() + std::round(fs * 0.3f));
      ui::muted("%s", s.answer.cost.c_str());
    }
    if (!s.answer.lines.empty()) ImGui::Dummy(ImVec2(1, fs * 0.2f));
    float key_w = 0;
    for (const auto& [k, v] : s.answer.lines) key_w = std::max(key_w, ImGui::CalcTextSize(answer_label(k).c_str()).x);
    const bool narrow = col < fs * 24;
    const float from = ImGui::GetCursorPosX();
    int n = 0;
    for (const auto& [k, v] : s.answer.lines) {
      ImGui::PushID(n++);
      ImGui::SetCursorPosY(ImGui::GetCursorPosY() + std::round(fs * 0.2f));
      ui::muted("%s", answer_label(k).c_str());
      if (!narrow) {
        ImGui::SameLine(from + key_w + fs);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() - std::round(fs * 0.2f));
      }
      ImGui::PushTextWrapPos(from + col);
      sel_.set_leading(1.4f);
      sel_.text("v", v, theme::col(theme::kText));
      sel_.set_leading(1.0f);
      ImGui::PopTextWrapPos();
      ImGui::PopID();
    }
    if (fold("raw", tr("Details"))) output_text(e.text, s.spans, col, true);
  } else if (!s.words.empty()) {
    words_of(i, col);
  } else {
    output_text(e.text, s.spans, col, false);
  }
  // The assistant's work: its tickets, and the changes that wait, whatever its words name; a change they name has its card while it waits.
  for (const auto& id : left.tickets) {
    if (ticket_of(m, id) == nullptr) continue;
    ImGui::Dummy(ImVec2(1, fs * 0.2f));
    ticket_chips(m, id, "");
  }
  std::vector<std::string> changes = left.changes;
  for (const auto& id : s.changes) {
    const auto* c = change_of(m, id);
    const bool waits = c != nullptr && c->status.value == "pending";
    if (std::ranges::find(changes, id) == changes.end() && (waits || s.words.empty())) changes.push_back(id);
  }
  std::vector<std::string> proposals = left.proposals;  // of the notes assistant (ADR 0039)
  for (const auto& p : s.proposals) {
    if (std::ranges::find(proposals, p) == proposals.end()) proposals.push_back(p);
  }
  if (!changes.empty() || !proposals.empty()) ImGui::Dummy(ImVec2(1, fs * 0.3f));
  for (const auto& c : changes) change_card(m, c, col, asked);
  for (const auto& p : proposals) proposal_buttons(s_, m, p);
  // What can be done next, then the quiet tools of the answer.
  const std::string& ticket = !s.answer.ticket.empty() ? s.answer.ticket : !left.tickets.empty() ? left.tickets.back() : e.ticket;
  bool any = false;
  auto place = [&](float w) {
    if (any) ui::same_line_if_fits(w, 6);
    any = true;
  };
  if (last && !busy) {
    std::vector<std::string> next = left.next;
    for (const auto& cmd : s.next) {
      if (std::ranges::find(next, cmd) == next.end()) next.push_back(cmd);
    }
    if (!next.empty()) ImGui::Dummy(ImVec2(1, fs * 0.6f));
    for (const auto& cmd : next) {
      if (cmd == "/ticket run " + ticket) continue;
      const std::string label = next_label(cmd);
      place(ImGui::CalcTextSize(label.c_str()).x + 24);
      if (!ui::primary_button(label)) continue;
      if (asked != nullptr && (cmd == "/approve L0" || cmd == "/approve api")) {
        yes(cmd.substr(std::string_view("/approve ").size()), *asked);
      } else {
        (void)s_.chat.send(cmd);
      }
    }
    if (const auto* row = ticket_of(m, ticket); row != nullptr && !row->status.empty() && row->status != "closed") {
      // Its last agent ran on an AI the agents no longer go to (ADR 0081): said, and the button says what it does.
      const std::string was = last_ticket_model(e.text);
      const bool other_ai = ai_changed(was, ai_.cfg());
      if (other_ai) {
        ImGui::PushStyleColor(ImGuiCol_Text, theme::col(theme::kOrange));
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + col);
        ImGui::TextWrapped("%s %s", icon(Icon::Info), ai_.other_ai_text(was).c_str());
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
        any = false;
      }
      const char* label = other_ai ? tr("Continue with the new AI") : tr("Continue");
      place(ui::icon_button_width(Icon::Play, label));
      if (ui::icon_button("cont", Icon::Play, other_ai ? tr("The agents take the ticket up again on the AI connected now") : nullptr, false,
                          label)) {
        (void)s_.chat.send("/ticket run " + ticket);
      }
    }
  }
  if (!result) return;
  place(ui::icon_button_width(Icon::Copy, ""));
  ui::copy_button("rcopy", e.text);
  if (left.spent.empty()) return;
  // Which AI it was, what it cost and how long it took.
  const std::int64_t took = t.user != ChatTurn::kNone && cache_[t.user].ts > 0 ? e.ts - cache_[t.user].ts : 0;
  const std::string by = left.spent + (took >= 2 ? " · " + duration_text(took) : "");
  ui::same_line_if_fits(ImGui::CalcTextSize(by.c_str()).x, 6);
  ImGui::AlignTextToFramePadding();
  ImGui::TextColored(theme::col(theme::kTextFaint), "%s", by.c_str());
}

// --- the box a message is written in --------------------------------------------------------------

std::string ChatPanel::scope_name(const Model* m) const {
  if (s_.chat_scope.kind == ChatScope::Kind::Ticket) return s_.chat_scope.id;
  if (s_.chat_scope.kind == ChatScope::Kind::Project) return s_.notes ? tr("All notes") : tr("Whole project");
  return blocks_title(m, s_.chat_scope.id, false);
}

std::string ChatPanel::blocks_title(const Model* m, const std::string& ids, bool full) const {
  std::vector<std::string> names;
  for (const auto& id : project::scope_blocks(ids)) {
    const auto* b = s_.notes && m != nullptr ? m->snap->block(id) : nullptr;  // a note by its title (ADR 0039)
    names.push_back(b != nullptr ? b->purpose : full ? id : std::string(project::last_segment(id)));
  }
  return base::join(names, ", ");
}

void ChatPanel::scope_menu(const Model* m) {
  auto item = [&](Icon ic, const std::string& label, const ChatScope& scope) {
    if (ImGui::MenuItem(with_icon(ic, ui::ellipsize(label, ImGui::GetFontSize() * 22)).c_str(), nullptr, s_.chat_scope == scope)) {
      s_.chat_scope = scope;
      s_.ask.chat_box = true;
    }
  };
  if (s_.seen.block.empty()) item(Icon::Home, s_.notes ? tr("All notes") : tr("Whole project"), {});
  else item(Icon::Home, s_.seen.block, whole());  // the tab is of this block
  // The blocks selected with Ctrl+Shift, the block selected on the schema (or the one the scope names), the ticket.
  if (!s_.lit.picked.empty()) {
    const auto ids = base::join(s_.lit.picked, ", ");
    item(Icon::CheckCircle, blocks_title(m, ids, true), {ChatScope::Kind::Block, ids});
  }
  const std::string block = s_.chat_scope.kind == ChatScope::Kind::Block && project::scope_blocks(s_.chat_scope.id).size() == 1 ? s_.chat_scope.id : s_.req.selected;
  const auto* b = m != nullptr && !block.empty() ? m->snap->block(block) : nullptr;
  if (b != nullptr) {
    item(s_.notes ? (b->kind == "group" ? Icon::Folder : Icon::File) : Icon::Cube, s_.notes ? b->purpose : block, {ChatScope::Kind::Block, block});
  }
  const std::string ticket = s_.chat_scope.kind == ChatScope::Kind::Ticket ? s_.chat_scope.id : s_.req.ticket;
  if (!s_.notes && !ticket.empty()) {
    std::string title = ticket;
    if (m != nullptr) {
      for (const auto& t : m->snap->tickets) {
        if (t.id == ticket && !t.title.empty()) title += "  " + t.title;
      }
    }
    item(Icon::Ticket, title, {ChatScope::Kind::Ticket, ticket});
  }
  if (b == nullptr && ticket.empty()) ImGui::TextDisabled("%s", s_.notes ? tr("Select a note to limit it") : tr("Select a block to limit it"));
}

void ChatPanel::options_menu(bool inside_editor) {
  if (!s_.notes) {
    if (ImGui::BeginMenu(with_icon(Icon::Agent, tr("Give it to")).c_str())) {
      const auto now = named_agent(field_.text());
      for (const char* a : {"worker", "tester", "architect"}) {
        if (ImGui::MenuItem(agent_title(a).c_str(), fmt::format("/{}", a).c_str(), now.agent == a)) {
          field_.set(fmt::format("/{} {}", a, now.agent.empty() ? std::string(base::trim(field_.text())) : now.text));
          s_.ask.chat_box = true;
        }
      }
      ImGui::EndMenu();
    }
    // The agents that check the work, each switched off for tasks that do not need it (docs/adr/0093).
    if (ImGui::BeginMenu(with_icon(Icon::CheckCircle, tr("Agents")).c_str())) {
      if (ImGui::MenuItem(tr("Tester"), nullptr, ai_.cfg().tester_on)) ai_.set_agent_on("tester", !ai_.cfg().tester_on);
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", tr("Writes tests of new code; existing tests run anyway"));
      if (ImGui::MenuItem(tr("Designer"), nullptr, ai_.cfg().designer_on)) ai_.set_agent_on("designer", !ai_.cfg().designer_on);
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", tr("Looks at screenshots of the result and sends back what is wrong"));
      ImGui::EndMenu();
    }
    ImGui::Separator();
  }
  // Which model works at the task at hand, before what is chosen for the roles, levels and blocks (docs/adr/0109).
  if (!ai_.cfg().models.empty() && ImGui::BeginMenu(with_icon(Icon::Chip, tr("Model")).c_str())) {
    const std::string now = ai_.cfg().task_tier;
    std::string pick = now;
    if (ImGui::MenuItem(tr("as chosen for each place"), nullptr, now.empty())) pick.clear();
    ImGui::Separator();
    const auto groups = ai_.choices();
    for (const auto& g : groups) {
      // One connection is the list itself; of more, each has its own, but for one with a single model.
      const bool inside = groups.size() > 1 && g.models.size() > 1;
      if (inside && !ImGui::BeginMenu((g.title + (g.lack.empty() ? "" : ", " + g.lack)).c_str())) continue;
      for (const auto& c : g.models) {
        const bool on = c.means(now);
        if (ImGui::MenuItem(fmt::format("{}##{}", inside ? c.name : ai_.tier_label(c.tier), c.tier).c_str(), c.note.empty() ? nullptr : c.note.c_str(), on, c.usable) && !on) pick = c.tier;
      }
      if (inside) ImGui::EndMenu();
    }
    ImGui::EndMenu();
    if (pick != now) ai_.set_task_ai(pick);
  }
  // How much the models think at the task at hand, before what the roles and blocks have (docs/adr/0109).
  if (ImGui::BeginMenu(with_icon(Icon::Sliders, tr("How much they think")).c_str())) {
    const std::string now = ai_.cfg().task_effort;
    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 19);
    ui::muted("%s", tr("How long the model thinks before it answers. More: a hard task comes out better, but it takes longer and costs more."));
    ImGui::PopTextWrapPos();
    ImGui::Separator();
    if (ImGui::MenuItem(tr("as usual"), nullptr, now.empty())) ai_.set_effort("", "task", "");
    ImGui::Separator();
    for (const auto& level : models::client_effort_levels("")) {
      if (ImGui::MenuItem(effort_name(level).c_str(), nullptr, now == level)) ai_.set_effort("", "task", level);
    }
    ImGui::EndMenu();
  }
  if (ImGui::MenuItem(with_icon(Icon::Bolt, tr("Approve changes by itself")).c_str(), nullptr, ai_.cfg().auto_approve)) ai_.set_auto(!ai_.cfg().auto_approve);
  if (ImGui::MenuItem(with_icon(Icon::Chip, tr("AI settings...")).c_str())) ai_.open_pages();
  ImGui::Separator();
  if (!inside_editor && ImGui::BeginMenu(with_icon(Icon::Dock, tr("Place of the chat")).c_str())) {
    tiles_.menu_items(Tile::Chat);
    ImGui::EndMenu();
  }
  if (ImGui::MenuItem(with_icon(Icon::Trash, tr("Clear the conversation")).c_str(), nullptr, false, !cache_.empty() && !s_.chat.busy())) s_.chat.clear();
}

bool ChatPanel::slash_menu(ImVec2 box, float w, bool enter) {
  const std::string typed = field_.text();
  const auto items = slash_items(typed, s_.notes);
  if (items.empty() || (!field_.active() && !enter && !slash_open_)) {
    slash_at_ = 0;
    slash_open_ = false;
    return false;
  }
  const int n = static_cast<int>(items.size());
  if (field_.active()) {
    if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) ++slash_at_;
    if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) --slash_at_;
  }
  slash_at_ = (slash_at_ % n + n) % n;
  auto take = [&](const SlashItem& i) {
    field_.set("/" + i.word + " ");
    s_.ask.chat_box = true;
    slash_at_ = 0;
    slash_open_ = false;
  };
  const auto& at = items[static_cast<std::size_t>(slash_at_)];
  if (enter) {
    if (!at.agent && typed == "/" + at.word) return false;  // a whole command: it runs
    take(at);
    return true;
  }
  if (field_.active() && ImGui::IsKeyPressed(ImGuiKey_Tab, false)) {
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

std::string ChatPanel::hint(const Model* m) const {
  if (s_.notes) return tr("Ask about your notes");
  if (m != nullptr && m->snap->blocks.empty()) return tr("Describe your idea");
  if (s_.chat_scope.kind == ChatScope::Kind::Ticket) return fmt::format(fmt::runtime(tr("Write about {}")), s_.chat_scope.id);
  return tr("Ask, discuss or say what to do");
}

void ChatPanel::input_box(const Model* m, ImVec2 a, float w, float h, bool inside_editor) {
  const float fs = ImGui::GetFontSize();
  const float edge = std::round(fs * 0.6f);
  const float row = std::round(fs * 2.1f);
  const ImVec2 b(a.x + w, a.y + h);
  const bool busy = s_.chat.busy();
  const bool idea = m != nullptr && m->snap->blocks.empty() && !s_.notes;
  auto* dl = ImGui::GetWindowDrawList();
  const float f = anim::on(ImGui::GetID("box_focus"), field_.active(), 0.18f);
  ui::glow(dl, a, b, 14.0f, theme::kAccentSoft, f * 0.55f, 9.0f);
  dl->AddRectFilled(a, b, ImGui::GetColorU32(theme::col(theme::kCardBg)), 14.0f);
  dl->AddRect(a, b, ImGui::GetColorU32(theme::col(theme::mix(theme::kBorderStrong, theme::kAccentSoft, f))), 14.0f);
  // A click anywhere on the box is a click into the text.
  ImGui::SetCursorScreenPos(a);
  ImGui::SetNextItemAllowOverlap();
  ImGui::InvisibleButton("box", ImVec2(w, h));
  if (ImGui::IsItemClicked()) s_.ask.chat_box = true;
  if (s_.ask.chat_box) {
    ImGui::SetKeyboardFocusHere();
    s_.ask.chat_box = false;
  }
  const bool ticket = s_.chat_scope.kind == ChatScope::Kind::Ticket;
  ImGui::SetCursorScreenPos(ImVec2(a.x + edge, a.y + edge * 0.6f));
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(std::round(fs * 0.4f), std::round(fs * 0.5f)));
  const bool enter = field_.draw("##msg", w - edge * 2, 9, hint(m).c_str());
  ImGui::PopStyleVar();
  const bool chosen = !s_.notes && !idea && slash_menu(a, w, enter);
  const NamedAgent named = s_.notes || idea ? NamedAgent{} : named_agent(field_.text());
  const bool empty = base::trim(field_.text()).empty() || (!named.agent.empty() && named.text.empty());
  // The yes to a client for the agents that wait goes out while a command runs: that command is what waits (ADR 0075).
  const bool serve = is_serve_request(field_.text());
  const bool can_stop = busy && !serve;
  const bool can_send = !can_stop || !empty;  // while a command runs, a message waits its turn

  // Under the text: the settings in one menu, what the message is about, and Send.
  const float y = b.y - edge * 0.8f - row;
  const float mid = y + (row - ImGui::GetTextLineHeight() - 8) * 0.5f;
  ImGui::SetCursorScreenPos(ImVec2(a.x + edge, mid));
  const float step = row + std::round(fs * 0.4f);
  const float right = b.x - edge - row - (can_stop && can_send ? step : 0) - fs * 0.6f;
  if (ui::icon_button("chat_more", Icon::Sliders, tr("Options"))) ImGui::OpenPopup("chat_options");
  const ImVec2 up(ImGui::GetItemRectMin().x, a.y - 6);
  ImGui::SetNextWindowPos(up, ImGuiCond_Appearing, ImVec2(0, 1));
  if (ImGui::BeginPopup("chat_options")) {
    options_menu(inside_editor);
    ImGui::EndPopup();
  }
  auto left = [&] { return right - ImGui::GetItemRectMax().x - fs * 0.4f; };
  if (!idea) {
    const Icon ic = ticket ? Icon::Ticket : s_.chat_scope.kind == ChatScope::Kind::Project ? Icon::Home : s_.notes ? Icon::File : Icon::Cube;
    const std::string name = ui::ellipsize(scope_name(m), std::min(left() - fs * 3.0f, fs * 14));
    ImGui::SameLine(0, 4);
    if (ui::icon_button("chat_about", ic, tr("What the message is about"), s_.chat_scope.kind != ChatScope::Kind::Project, name.c_str())) {
      ImGui::OpenPopup("chat_about_menu");
    }
    const ImVec2 at(ImGui::GetItemRectMin().x, a.y - 6);
    ImGui::SetNextWindowPos(at, ImGuiCond_Appearing, ImVec2(0, 1));
    if (ImGui::BeginPopup("chat_about_menu")) {
      scope_menu(m);
      ImGui::EndPopup();
    }
  }
  // What is switched on shows as a chip; a click switches it off.
  if (!named.agent.empty()) {
    const std::string t = with_icon(Icon::Agent, agent_title(named.agent));
    if (left() > ui::chip_width(t)) {
      ImGui::SameLine(0, 6);
      if (ui::chip("agent_on", t, theme::kAccentSoft, tr("The orchestrator picks the block"), ImGui::GetTextLineHeight() + 8)) {
        field_.set(named.text);
        s_.ask.chat_box = true;
      }
    }
  }
  // An agent switched off shows as a chip too; a click switches it on again (docs/adr/0093). Both off are one chip, shorter
  // where the box is narrow.
  if (!s_.notes && !idea && (!ai_.cfg().tester_on || !ai_.cfg().designer_on)) {
    const bool both = !ai_.cfg().tester_on && !ai_.cfg().designer_on;
    std::string t = with_icon(Icon::Minus, both ? tr("Without the tester and the designer") : ai_.cfg().tester_on ? tr("Without the designer") : tr("Without the tester"));
    if (both && left() <= ui::chip_width(t)) t = with_icon(Icon::Minus, tr("Without 2 agents"));
    if (left() > ui::chip_width(t)) {
      ImGui::SameLine(0, 6);
      if (ui::chip("agents_off", t, theme::kTextMuted, tr("Switched off; click to switch it on"), ImGui::GetTextLineHeight() + 8)) {
        if (!ai_.cfg().tester_on) ai_.set_agent_on("tester", true);
        if (!ai_.cfg().designer_on) ai_.set_agent_on("designer", true);
      }
    }
  }
  if (const std::string tier = ai_.cfg().task_tier; !tier.empty()) {
    // Shortened rather than left out: somebody has to see that a choice for the task is on.
    const std::string t = with_icon(Icon::Chip, ui::ellipsize(ai_.tier_label(tier), left() - ui::chip_width(with_icon(Icon::Chip, "")) - 2));
    if (left() > ui::chip_width(t)) {
      ImGui::SameLine(0, 6);
      if (ui::chip("model_on", t, theme::kAccentSoft, tr("For every agent until you switch it off; click to switch it off"), ImGui::GetTextLineHeight() + 8)) ai_.set_task_ai("");
    }
  }
  if (!ai_.cfg().task_effort.empty()) {
    const std::string t = with_icon(Icon::Sliders, fmt::format(fmt::runtime(tr("Thinking: {}")), effort_name(ai_.cfg().task_effort)));
    if (left() > ui::chip_width(t)) {
      ImGui::SameLine(0, 6);
      if (ui::chip("effort_on", t, theme::kAccentSoft, tr("For every agent until you switch it off; click to switch it off"), ImGui::GetTextLineHeight() + 8)) ai_.set_effort("", "task", "");
    }
  }
  if (ai_.cfg().auto_approve) {
    const std::string t = with_icon(Icon::Bolt, tr("Auto"));
    if (left() > ui::chip_width(t)) {
      ImGui::SameLine(0, 6);
      if (ui::chip("auto_on", t, theme::kYellow, tr("Changes are approved by themselves"), ImGui::GetTextLineHeight() + 8)) ai_.set_auto(false);
    }
  }
  const AiLink::Status ai = ai_.status();
  if (!ai.text.empty()) {
    const std::string t = ai.ready ? ui::ellipsize(ai_.chat_ai(), fs * 14) : with_icon(Icon::Warning, ai.text);
    const float tw = ImGui::CalcTextSize(t.c_str()).x;
    if (left() > tw + fs * 1.5f) {
      const ImVec2 p(right - tw, y + (row - fs) * 0.5f);
      ImGui::SetCursorScreenPos(ImVec2(p.x - 4, y));
      if (ImGui::InvisibleButton("chat_ai", ImVec2(tw + 8, row))) ai_.open_pages();
      ui::hand_on_hover();
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", tr("AI settings"));
      const float hot = anim::on(ImGui::GetItemID(), ImGui::IsItemHovered(), 0.12f);
      dl->AddText(p, ImGui::GetColorU32(theme::col(ai.ready ? theme::mix(theme::kTextMuted, theme::kText, hot) : theme::kOrange)), t.c_str());
    }
  }
  bool send = false;
  float bx = b.x - edge - row;
  if (can_send) {
    ImGui::SetCursorScreenPos(ImVec2(bx, y));
    ImGui::BeginDisabled(empty);
    send = ui::round_button("send", Icon::ArrowUp, row, empty ? theme::kCardHead : theme::kAccent, empty ? theme::kTextFaint : IM_COL32_WHITE, tr("Send"));
    ImGui::EndDisabled();
    bx -= step;
  }
  if (can_stop) {
    // Stop, which ends the command at once when it does not listen.
    ImGui::SetCursorScreenPos(ImVec2(bx, y));
    const auto stopping = s_.chat.stopping_for();
    const bool kill = stopping && *stopping > kKillAfterS;
    if (ui::round_button("stop", kill ? Icon::Close : Icon::Stop, row, kill ? theme::kRed : theme::kCardHead,
                         stopping && !kill ? theme::kTextFaint : kill ? theme::kEditorBg : theme::kText,
                         kill ? tr("End it at once") : stopping ? tr("Stopping...") : tr("Stop"))) {
      if (kill) {
        s_.chat.kill();
      } else if (!stopping) {
        s_.chat.stop();
      }
    }
  }
  if ((send || (enter && !chosen)) && !empty) {
    if (s_.chat.send(field_.text(), s_.chat_scope) || serve) field_.set("");
    scroll_ = 4;
  }
  if (send || enter) s_.ask.chat_box = true;  // the typing goes on
}

// --- the dialog -----------------------------------------------------------------------------------

void ChatPanel::start_screen(const Model* m, ImVec2 area, ImVec2 avail, float x, float col, float box_y, float box_h, float alpha) {
  // An empty conversation: a greeting over the box, a few things to start with under it.
  const float fs = ImGui::GetFontSize();
  const bool idea = m != nullptr && m->snap->blocks.empty() && !s_.notes;
  auto* dl = ImGui::GetWindowDrawList();
  ImFont* big = theme::display_font();
  const float size = std::round(fs * (col > fs * 26 ? 1.7f : 1.35f));
  const char* title = s_.notes ? tr("What about your notes?") : idea ? tr("What are we building?") : tr("What's next?");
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
  if (s_.notes) {
    starts = {{Icon::Search, tr("What are my notes about?"), ""}, {Icon::Link, tr("Which links are missing?"), ""}};
    if (m != nullptr && m->snap->blocks.empty()) {
      starts = {{Icon::Plus, tr("New note"), "", [this] {
                   s_.note_dialog.open = "add_note";
                   s_.note_dialog.target.clear();
                   s_.note_dialog.title.clear();
                   s_.note_dialog.focus = true;
                 }}};
    }
  } else if (idea) {
    std::size_t n = 0;
    for (const auto& d : m->snap->drift) n += d.code == "D06" && d.block.empty() ? 1U : 0U;
    const auto proposed = std::find_if(m->changes.begin(), m->changes.end(), [](const project::Change& c) { return c.status.value == "pending"; });
    if (proposed != m->changes.end()) {  // after an import: the blocks of the code wait for a yes
      starts = {{Icon::Changes, tr("Look at the proposed schema"), "", [this, id = proposed->id] {
                   s_.shown.side = SideView::Changes;
                   s_.settings.show_side = true;
                   s_.req.change = id;
                   s_.settings_changed();
                 }}};
    } else if (n > 0) {
      outside = fmt::format(fmt::runtime(tr("Code files without blocks: {}")), n);
      starts = {{Icon::Schema, tr("Make blocks of this code"), "/import"}};
    }
    starts.push_back({Icon::Plus, tr("Add block"), "", [this] {
                        s_.dialog.open = "add_block";
                        s_.dialog.target.clear();
                      }});
    starts.push_back({Icon::Sketch, tr("Draw a prototype"), "", [this] { design_.set(true); }});
  } else {
    starts = {{Icon::Info, tr("How is this project built?"), ""},
              {Icon::Ticket, tr("What is worth doing next?"), ""},
              {Icon::Check, tr("Check the project"), "/check"},
              {Icon::Flask, tr("Run the tests"), "/test"}};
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
          field_.set(s.text);
          s_.ask.chat_box = true;
        } else {
          (void)s_.chat.send(s.command);
        }
      }
      bx += width(s) + gap;
    }
    y += bh + gap;
    i += n;
  }
  ImGui::PopStyleVar();
}

float ChatPanel::waiting_notice(float x, float y, float col, bool draw) {
  // Turns of the agents that wait for their MCP client (a mode or a level of it).
  if (!ai_.cfg().has_mcp_tier() || ai_.mcp_waiting().empty()) return 0;
  const auto& waiting = ai_.mcp_waiting();
  const float fs = ImGui::GetFontSize();
  const float h = std::round(fs * 2.2f);
  if (!draw) return h + 6;
  std::int64_t oldest = base::unix_now();
  for (const auto& t : waiting) {
    if (!t.taken) oldest = std::min(oldest, t.ts);
  }
  // A client that starts by itself (ADR 0075, 0076) needs a moment; where none does, the user lets it or tells theirs.
  std::string starter;
  for (const auto& t : waiting) {
    if (auto id = models::launch_client_for(t.client, ai_.launch_clients()); !id.empty()) {
      starter = models::mcp_client_name(id);
      break;
    }
  }
  const bool by_itself = !ai_.launch_now().empty() && (!starter.empty() || ai_.launch_now() != "auto");
  const bool nobody = base::unix_now() - oldest >= (by_itself ? 30 : 3);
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
    if (ui::icon_button("start_client", Icon::Play, tr("Let it answer these agents"), false, starter.c_str())) (void)s_.chat.serve_agents();
  }
  return h + 6;
}

void ChatPanel::conversation(const Model* m, bool inside_editor) {
  if (const auto text = std::exchange(s_.ask.chat_text, {}); !text.empty()) {
    field_.set(base::trim(field_.text()).empty() ? text : field_.text() + "\n" + text);
  }
  const float fs = ImGui::GetFontSize();
  const ImVec2 area = ImGui::GetCursorScreenPos();
  const ImVec2 avail = ImGui::GetContentRegionAvail();
  const float pad = std::round(fs * 1.0f);
  const float col = std::max(fs * 10, std::floor(std::min(avail.x - pad * 2, fs * 48)));
  const float x = area.x + std::floor((avail.x - col) * 0.5f);
  const bool blank = cache_.empty() && s_.chat.waiting().empty();
  // The box: in the middle until there is a conversation, then at the bottom.
  const float edge = std::round(fs * 0.6f);
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(std::round(fs * 0.4f), std::round(fs * 0.5f)));
  const float box_h = field_.height(col - edge * 2, 9, hint(m).c_str()) + edge * 1.6f + std::round(fs * 2.1f);
  ImGui::PopStyleVar();
  const float wait_h = waiting_notice(0, 0, col, false);
  const float down = anim::ease_out(anim::on(ImGui::GetID("chat_down"), !blank, 0.32f));
  const float low = area.y + avail.y - box_h - pad;
  const float mid = std::min(low, area.y + std::max(fs * 9, (avail.y - box_h) * 0.46f));
  const float y = std::round(mid + (low - mid) * down);
  if (!blank) {
    const float h = y - wait_h - area.y - fs * 0.5f;
    ImGui::BeginChild("conversation", ImVec2(avail.x, std::max(fs * 2, h)), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
    sel_.begin();
    const bool at_bottom = ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 4;
    const float ind = x - ImGui::GetWindowPos().x;
    ImGui::Indent(ind);
    const bool busy = s_.chat.busy();
    for (std::size_t n = 0; n < turns_.size(); ++n) {
      const auto& t = turns_[n];
      const bool last = n + 1 == turns_.size();
      const bool running = last && busy;
      ImGui::PushID(static_cast<int>(t.user == ChatTurn::kNone ? 0 : t.user + 1));
      ImGui::Dummy(ImVec2(1, fs * (n == 0 ? 0.6f : 1.2f)));
      if (t.user != ChatTurn::kNone) user_turn(m, cache_[t.user], x, col);
      parts_of(t, col, running);
      for (std::size_t i : t.answers) {
        const bool end = i == t.answers.back();
        ImGui::PushID(static_cast<int>(i));
        ImGui::Dummy(ImVec2(1, fs * 0.3f));
        answer_turn(m, t, i, end ? left_[n] : ChatLeft{}, col, last && end);
        ImGui::PopID();
      }
      ImGui::PopID();
    }
    waiting_turns(m, x, col);
    if (m != nullptr && !m->active.empty()) {
      // Who works right now; a click opens every step.
      ImGui::Dummy(ImVec2(1, fs * 0.3f));
      for (const auto& r : m->active) {
        ImGui::PushID(r.journal.filename().string().c_str());
        const std::string label = tr_role(r.role) + " " + r.block + "  " + duration_text(base::unix_now() - r.started);
        if (ui::icon_button("watch", Icon::Agent, tr("Every step"), false, ui::ellipsize(label, col - fs * 3).c_str())) s_.open_live(r.journal.filename().string());
        ImGui::PopID();
      }
    }
    ImGui::Dummy(ImVec2(1, fs * 0.8f));
    ImGui::Unindent(ind);
    if (scroll_ > 0) {
      ImGui::SetScrollY(ImGui::GetScrollMaxY() + avail.y);
      --scroll_;  // again on the next frames: the height of boxes is known a frame after they are drawn
    }
    sel_.end();
    ImGui::EndChild();
    if (!at_bottom && scroll_ == 0) {  // back to the newest message
      const float d = std::round(fs * 2.0f);
      ImGui::SetCursorScreenPos(ImVec2(x + (col - d) * 0.5f, y - wait_h - d - fs * 0.8f));
      ImGui::BeginChild("to_end", ImVec2(d, d), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar);
      if (ui::round_button("end", Icon::ChevronDown, d, theme::kCardHead, theme::kText)) scroll_ = 1;
      ImGui::EndChild();
    }
  }
  if (down < 0.99f) start_screen(m, area, avail, x, col, y, box_h, 1.0f - down);
  (void)waiting_notice(x, y - wait_h, col, true);
  input_box(m, ImVec2(x, y), col, box_h, inside_editor);
  ImGui::SetCursorScreenPos(ImVec2(area.x, area.y + avail.y));
  ImGui::Dummy(ImVec2(0, 0));
}

// --- window -----------------------------------------------------------------------------------

void ChatPanel::draw(const Model* m, bool inside_editor) {
  sync();
  if (s_.ask.chat_tab >= 0) tab_ = std::exchange(s_.ask.chat_tab, -1);
  // Agents have run (not only the assistant, whose steps are here): their steps are one click away.
  if (m != nullptr && (!m->active.empty() || std::ranges::any_of(m->runs, [](const analysis::RunRow& r) { return r.role != "assistant"; }))) {
    ImGui::SetCursorPos(ImVec2(ImGui::GetCursorPosX() + ImGui::GetFontSize() * 0.4f, ImGui::GetCursorPosY() + 2));
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ui::text_tabs("chat_tabs", {{tr("Dialog"), 0}, {tr("Agents"), static_cast<int>(m->active.size())}}, &tab_);
    const ImVec2 p = ImGui::GetWindowPos();
    const float y = ImGui::GetItemRectMax().y;
    if (!inside_editor && tiles_.alone()) {
      const ImVec2 after = ImGui::GetCursorScreenPos();
      ImGui::SetCursorScreenPos(ImVec2(ImGui::GetItemRectMax().x + 4, at.y + (y - at.y - ImGui::GetFrameHeight()) * 0.5f));
      if (tiles_.header(Tile::Chat, "")) s_.shown.chat = false;
      ImGui::SetCursorScreenPos(after);
    }
    ImGui::GetWindowDrawList()->AddLine(ImVec2(p.x, y), ImVec2(p.x + ImGui::GetWindowWidth(), y), ImGui::GetColorU32(theme::col(theme::kBorder)));
  } else {
    tab_ = 0;
    if (!inside_editor && tiles_.alone()) {
      ImGui::SetCursorPos(ImVec2(ImGui::GetFontSize() * 0.9f, 8));
      if (tiles_.header(Tile::Chat, tr("Chat"))) s_.shown.chat = false;
    }
  }
  if (tab_ == 0) {
    conversation(m, inside_editor);
    return;
  }
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10, 8));
  ImGui::BeginChild("live", ImVec2(0, 0), ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoBackground);
  ImGui::PopStyleVar();
  live_.draw(m);
  ImGui::EndChild();
}

void ChatPanel::draw_window(const Model* m) {
  s_.chat.tick();  // a message that waited goes out, also while the chat is not to be seen
  // A project without blocks has the chat in the middle of the window (draw_editor); with its first
  // blocks the schema takes that place and the conversation goes on in its own panel.
  const bool inside = s_.conversation(m);
  if (was_inside_ && !inside && m != nullptr && !m->snap->blocks.empty() && !cache_.empty()) s_.shown.chat = true;
  if (m != nullptr) was_inside_ = inside;
  if (!s_.shown.chat || inside) return;
  if (s_.ask.chat_window) {
    ImGui::SetNextWindowFocus();
    s_.ask.chat_window = false;
  }
  // A tile like the panels (ADR 0032): a column of its own at the right by default.
  if (tiles_.begin(Tile::Chat, tr("Chat"), &s_.shown.chat, theme::kSideBg, ImVec2(0, 0), ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
    draw(m, false);
  }
  ImGui::End();
}

}  // namespace kk::gui
