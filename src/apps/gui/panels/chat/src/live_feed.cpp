#include "kk/gui/live_feed.hpp"

#include <fmt/format.h>
#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <set>
#include <string>

#include "kk/base/text.hpp"
#include "kk/gui/ai_link.hpp"
#include "kk/gui/block_look.hpp"
#include "kk/gui/feed.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/gui/icons.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/theme_colors.hpp"
#include "kk/gui/time_text.hpp"
#include "kk/gui/widgets.hpp"
#include "kk/gui/worker.hpp"
#include "kk/models/clients.hpp"
#include "text_lines.hpp"

namespace kk::gui {

namespace {

const theme::Ink kAgent{theme::kTeal};

const theme::Ink kThink{theme::kTextMuted};

const theme::Ink kCall{theme::kAccentSoft};

const theme::Ink kResult{theme::kTextMuted};

}  // namespace

// --- live feed --------------------------------------------------------------------------------

void LiveFeed::draw_step(const FeedRun& run, const FeedStep& s, std::size_t i) {
  ImGui::PushID(static_cast<int>(i));
  std::string key = run.journal + "#" + std::to_string(i);
  bool open = open_.contains(key);
  auto toggle = [&](bool more) {
    if (!more) return;
    if (ImGui::SmallButton(open ? tr("less") : tr("more"))) {
      if (open) {
        open_.erase(key);
      } else {
        open_.insert(key);
      }
    }
    ui::hand_on_hover();
  };
  switch (s.kind) {
    case FeedStep::Kind::Start: {
      ImGui::TextColored(kAgent, "%s", with_icon(Icon::Play, fmt::format("{} {} · {}", tr("start"), when(s.ts), tr_role(s.title))).c_str());
      auto [head, more] = head_lines(s.text, open ? 100000 : 4);
      ImGui::Indent();
      sel_.text("task", head, kResult, theme::mono_font());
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
      sel_.text("think", head, kThink);
      toggle(more || open);
      ImGui::Unindent();
      break;
    }
    case FeedStep::Kind::Text: {
      ImGui::Indent();
      sel_.text("text", s.text, ImGui::GetStyleColorVec4(ImGuiCol_Text));
      ImGui::Unindent();
      break;
    }
    case FeedStep::Kind::Call: {
      ImGui::TextColored(kCall, "%s", (std::string("→ ") + s.title).c_str());
      auto [head, more] = head_lines(s.text, open ? 100000 : (s.title == "report" || s.title == "dispatch" ? 12 : 3));
      ImGui::Indent();
      sel_.text("args", head, ImGui::GetStyleColorVec4(ImGuiCol_Text), theme::mono_font());
      toggle(more || open);
      ImGui::Unindent();
      break;
    }
    case FeedStep::Kind::Result: {
      ImVec4 c = s.error ? theme::col(theme::kRed) : kResult;
      ImGui::TextColored(c, "%s", (std::string("← ") + s.title + (s.error ? "  " + std::string(tr("error")) : "")).c_str());
      auto [head, more] = head_lines(s.text, open ? 100000 : (s.error ? 6 : 2));
      ImGui::Indent();
      sel_.text("res", head, c, theme::mono_font());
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
      sel_.text("err", s.text, theme::col(theme::kRed));
      break;
    case FeedStep::Kind::Cancelled:
      ImGui::TextColored(theme::col(theme::kYellow), "%s", with_icon(Icon::Stop, tr("stopped by the user")).c_str());
      break;
  }
  ImGui::PopID();
}

void LiveFeed::draw(const Model* m) {
  if (m == nullptr) return;
  // The run to show: the chosen one, or (following) the newest active run.
  if (s_.live.follow && !m->active.empty()) {
    const auto* newest = &m->active.front();
    for (const auto& a : m->active) {
      if (a.started > newest->started) newest = &a;
    }
    auto j = newest->journal.filename().string();
    if (j != s_.live.journal) {
      s_.live.journal = j;
      s_.live.seen = 0;
    }
  }
  if (s_.live.journal.empty() && !m->runs.empty()) s_.live.journal = m->runs.back().journal;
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
      s_.live.journal = journal;
      s_.live.follow = false;
      s_.live.seen = 0;
      picked = true;
    }
    ui::hand_on_hover();
    auto* dl = ImGui::GetWindowDrawList();
    ui::row_highlight(dl, ImGui::GetItemID(), mn, mx, ImGui::IsItemHovered(), journal == s_.live.journal);
    const float a = is_active ? static_cast<float>(0.6 + 0.4 * std::sin(s_.pulse * 5.0)) : 1.0f;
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
          (a.ticket.empty() ? std::string() : a.ticket + "  ") + duration_text(base::unix_now() - a.started), true);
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
    if (list_w_ <= 0) list_w_ = std::min(260.0f, avail_w * 0.32f);
    list_w_ = std::clamp(list_w_, 160.0f, std::max(160.0f, avail_w - 260.0f));
    ImGui::BeginChild("runs", ImVec2(list_w_, avail_h), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
    list();
    ImGui::EndChild();
    ImGui::SameLine(0, 2);
    ui::vsplitter("live_split", &list_w_, 160.0f, 260.0f, avail_w, avail_h);
    ImGui::SameLine(0, 8);
  } else {
    // A narrow panel: the run is chosen from a list that opens over its steps.
    std::string label = tr("Run of an agent");
    if (!s_.live.journal.empty()) {
      const FeedRun& r = s_.feed.load(s_.live.journal);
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
  if (s_.live.journal.empty()) {
    ui::muted("%s", tr("No agent has run yet"));
    ImGui::EndChild();
    return;
  }
  const FeedRun& run = s_.feed.load(s_.live.journal);
  bool is_active = active.contains(s_.live.journal);
  const std::string state = is_active ? duration_text(base::unix_now() - run.start)
                                      : fmt::format("{}  {}  ${:.3f}", run.outcome, duration_text(run.end - run.start), run.cost);
  ImGui::AlignTextToFramePadding();
  ImGui::TextColored(is_active ? theme::col(theme::kYellow) : theme::col(theme::kTextMuted), "%s", ui::ellipsize(run.model + "  " + state, ImGui::GetContentRegionAvail().x).c_str());
  ImGui::SetItemTooltip("%s", (when(run.start) + (run.end > 0 ? " - " + when(run.end) : "")).c_str());
  if (!run.ticket.empty()) {
    ui::same_line_if_fits(ui::icon_button_width(Icon::Ticket, run.ticket.c_str()), 8);
    if (ui::icon_button("run_ticket", Icon::Ticket, tr("Open the ticket"), false, run.ticket.c_str())) {
      s_.req.ticket = run.ticket;
      s_.ask.bottom_tab = "tickets";
      s_.settings.show_bottom = true;
    }
  }
  if (is_active) {
    for (const auto& a : m->active) {
      if (a.journal.filename().string() != s_.live.journal) continue;
      ui::same_line_if_fits(a.stopping ? ImGui::CalcTextSize(tr("Stopping...")).x : ui::icon_button_width(Icon::Stop, nullptr), 4);
      if (a.stopping) {
        ui::muted("%s", tr("Stopping..."));
      } else if (ui::icon_button("stop_run", Icon::Stop, ui::tip(tr("Stop"), tr("After its current step")).c_str())) {
        s_.worker.stop_run(a.journal);
      }
    }
  }
  if (!s_.live.follow && !m->active.empty() && !is_active) {
    ui::same_line_if_fits(ui::icon_button_width(Icon::Eye, nullptr), 4);
    if (ui::icon_button("follow", Icon::Eye, tr("Who works now"))) s_.live.follow = true;
  }
  ui::same_line_if_fits(ui::icon_button_width(Icon::Copy, ""), 4);
  std::string all;
  for (const auto& s : run.steps) all += s.title + (s.title.empty() ? "" : ": ") + s.text + "\n\n";
  ui::copy_button("copy_run", all);
  ImGui::Separator();
  ImGui::BeginChild("feed", ImVec2(0, 0));
  sel_.begin();
  bool at_bottom = ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 4;
  for (std::size_t i = 0; i < run.steps.size(); ++i) {
    draw_step(run, run.steps[i], i);
    ImGui::Spacing();
  }
  if (is_active) {
    float a = static_cast<float>(0.6 + 0.4 * std::sin(s_.pulse * 5.0));
    // A turn no MCP client has taken waits for it: say for whom and how long, not that the agent thinks.
    std::string doing = tr("Thinking...");
    if (const auto* w = waiting_turn(ai_.mcp_waiting(), run.journal)) {
      const std::string who = w->client.empty() ? std::string(tr("an MCP client")) : models::mcp_client_name(w->client);
      doing = fmt::format(fmt::runtime(tr("Waits for {} ({})")), who, duration_text(base::unix_now() - w->ts));
    }
    ImGui::TextColored(theme::col(theme::kYellow, a), "%s", with_icon(Icon::Agent, doing).c_str());
  }
  // New steps scroll into view while the reader is at the bottom (or just opened the run).
  if (run.steps.size() != s_.live.seen && (at_bottom || s_.live.seen == 0)) ImGui::SetScrollHereY(1.0f);
  s_.live.seen = run.steps.size();
  sel_.end();
  ImGui::EndChild();
  ImGui::EndChild();
}

}  // namespace kk::gui
