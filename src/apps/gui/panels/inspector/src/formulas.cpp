// The formal promises of a block, in the inspector: the formulas of its parts (docs/adr/0095), each guarantee with what stands
// behind it; a click opens the code that shows it, the tick confirms it. A model writes them on request, the price is told first.
#include <fmt/format.h>
#include <imgui.h>

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/gui/icons.hpp"
#include "kk/gui/inspector.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/theme_colors.hpp"
#include "kk/gui/widgets.hpp"
#include "kk/gui/worker.hpp"  // guarantees::Sheet comes with the model

namespace kk::gui {

namespace {

constexpr std::size_t kMostRows = 60;  // of one list

// "tests: 2, notice 80 % of wrong changes"
std::string stands_on(const guarantees::Sheet::Give& g) {
  std::vector<std::string> out;
  if (g.trust == "human") out.emplace_back(tr("confirmed by a human"));
  if (g.trust == "requirement") out.emplace_back(tr("from a document"));
  if (!g.tests.empty()) out.push_back(fmt::format(fmt::runtime(tr("tests: {}")), g.tests.size()));
  if (g.kill >= 0) out.push_back(fmt::format(fmt::runtime(tr("notice {} % of wrong changes")), static_cast<int>(g.kill * 100 + 0.5)));
  if (out.empty()) out.emplace_back(tr("read from the code, no test"));
  if (g.inner) out.emplace_back(tr("for this block only"));
  return base::join(out, ", ");
}

// The mono text over the lines it needs; true when it was clicked.
bool claim_text(const std::string& id, const std::string& text, ImVec4 color) {
  const float width = ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight() - 4;  // room for the tick
  ImGui::PushFont(theme::mono_font());
  ImGui::PushStyleColor(ImGuiCol_Text, color);
  const ImVec2 at = ImGui::GetCursorScreenPos();
  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width);
  ImGui::TextUnformatted(text.c_str());
  ImGui::PopTextWrapPos();
  ImGui::PopStyleColor();
  ImGui::PopFont();
  const ImVec2 size = ImGui::GetItemRectSize();
  ImGui::SetCursorScreenPos(at);
  const bool clicked = ImGui::InvisibleButton(id.c_str(), ImVec2(std::max(size.x, 1.0f), std::max(size.y, 1.0f)));
  if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
  return clicked;
}

// A line below a claim, wrapped at the edge of the panel.
void note(const std::string& text, ImVec4 color) {
  ImGui::PushTextWrapPos(0);
  ImGui::TextColored(color, "%s", text.c_str());
  ImGui::PopTextWrapPos();
}

void tip(const std::string& text) {
  if (text.empty() || !ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort) || !ImGui::BeginTooltip()) return;
  ImGui::PushTextWrapPos(ImGui::GetFontSize() * 34);
  ImGui::TextUnformatted(text.c_str());
  ImGui::PopTextWrapPos();
  ImGui::EndTooltip();
}

// Where a need is met, in words (guarantees::Met).
std::string met_by(const guarantees::Sheet::Need& n) {
  constexpr std::string_view kTrusted = "trusted ";
  if (n.open) return tr("needed, nobody gives it");
  if (n.by == "unknown") return tr("who gives it is not known: a block it uses has no promises yet");
  if (n.by == "outside") return tr("given by the surroundings: a person, the system, another program");
  if (n.by.starts_with(kTrusted)) return fmt::format(fmt::runtime(tr("expected of {}, on its word")), n.by.substr(kTrusted.size()));
  return std::string(tr("needed from")) + " " + n.by;
}

// The needs of several parts that say the same, once.
std::vector<std::vector<const guarantees::Sheet::Need*>> alike(const std::vector<guarantees::Sheet::Need>& needs) {
  std::vector<std::vector<const guarantees::Sheet::Need*>> out;
  for (const auto& n : needs) {
    const auto it = std::ranges::find_if(out, [&](const auto& same) { return same.front()->claim == n.claim && same.front()->by == n.by && same.front()->open == n.open; });
    if (it == out.end()) out.push_back({&n});
    else it->push_back(&n);
  }
  return out;
}

void more_rows(std::size_t all) {
  if (all > kMostRows) ui::muted("%s", fmt::format(fmt::runtime(tr("and {} more")), all - kMostRows).c_str());
}

}  // namespace

void Inspector::guarantee_row(const guarantees::Sheet::Give& g, const std::string& part) {
  ImGui::PushID(g.ref.c_str());
  ImGui::AlignTextToFramePadding();
  const auto look = g.behind                  ? std::pair(Icon::Warning, theme::kOrange)
                    : g.trust == "human"       ? std::pair(Icon::CheckCircle, theme::kGreen)
                    : g.trust == "test"        ? std::pair(Icon::Flask, theme::kTeal)
                    : g.trust == "requirement" ? std::pair(Icon::Book, theme::kPurple)
                                               : std::pair(Icon::Code, theme::kTextMuted);
  ImGui::TextColored(theme::col(look.second), "%s", icon(look.first));
  ImGui::SameLine(0, 6);
  std::string more = g.ref + "\n" + g.means;
  if (!g.doubt.empty()) more += std::string(tr("doubt")) + ": " + g.doubt + "\n";
  for (const auto& e : g.evidence) more += fmt::format("{}  {}:{}\n", e.function, e.path, e.line);
  for (const auto& t : g.tests) more += std::string(tr("test")) + ": " + t + "\n";
  if (claim_text("claim", g.claim, theme::col(theme::kText)) && !g.evidence.empty()) s_.open_file(g.evidence.front().path, g.evidence.front().line);
  tip(std::string(base::trim(more)));
  // Nothing to confirm where a human did and the code stayed.
  if (!part.empty() && (g.behind || g.trust != "human")) {
    ImGui::SameLine(0, 4);
    if (!s_.only_looks() && ui::icon_button("confirm", Icon::Check, tr("Confirm: I looked at it and it holds for the code as it is"))) s_.worker.confirm_guarantees(part, {g.ref.substr(g.ref.rfind('.') + 1)});
  }
  ImGui::Indent(ImGui::GetFontSize() * 1.4f);
  if (g.behind) note(tr("its code changed, nobody looked at it since"), theme::col(theme::kOrange));
  note(stands_on(g), theme::col(theme::kTextMuted));
  ImGui::Unindent(ImGui::GetFontSize() * 1.4f);
  ImGui::PopID();
}

void Inspector::need_row(const std::vector<const guarantees::Sheet::Need*>& same) {
  const auto& n = *same.front();
  ImGui::PushID(n.ref.c_str());
  ImGui::AlignTextToFramePadding();
  ImGui::TextColored(theme::col(n.open ? theme::kRed : theme::kTextMuted), "%s", icon(n.open ? Icon::Error : Icon::Link));
  ImGui::SameLine(0, 6);
  (void)claim_text("need", n.claim + (same.size() > 1 ? fmt::format("  ×{}", same.size()) : ""), theme::col(theme::kTextMuted));
  std::string more;
  for (std::size_t i = 0; i < same.size() && i < 12; ++i) more += same[i]->ref + "\n";
  tip(more + std::string(base::trim(n.means)));
  ImGui::Indent(ImGui::GetFontSize() * 1.4f);
  note(met_by(n), theme::col(theme::kTextMuted));
  ImGui::Unindent(ImGui::GetFontSize() * 1.4f);
  ImGui::PopID();
}

// A group or the project: the parts that are behind, and what stands at its border.
void Inspector::outside_rows(const Model& m, const guarantees::Sheet& f) {
  if (!f.stale.empty()) note(fmt::format(fmt::runtime(tr("parts whose code changed since: {}")), f.stale.size()), theme::col(theme::kOrange));
  for (std::size_t i = 0; i < f.stale.size() && i < kMostRows; ++i) {
    ImGui::PushID(static_cast<int>(i));
    if (claim_text("stale", f.stale[i], theme::col(theme::kText))) s_.go_to(m, f.stale[i].substr(0, f.stale[i].find(':')));
    ImGui::PopID();
  }
  more_rows(f.stale.size());
  if (f.stale.empty() && f.gives.empty() && f.needs.empty()) note(tr("in order: no code changed since"), theme::col(theme::kTextMuted));
  if (!f.gives.empty()) note(tr("Others may rely on"), theme::col(theme::kTextMuted));
  for (std::size_t i = 0; i < f.gives.size() && i < kMostRows; ++i) guarantee_row(f.gives[i], "");
  more_rows(f.gives.size());
  const auto needs = alike(f.needs);
  if (!needs.empty()) note(tr("Expected from outside"), theme::col(theme::kTextMuted));
  for (std::size_t i = 0; i < needs.size() && i < kMostRows; ++i) need_row(needs[i]);
  more_rows(needs.size());
}

void Inspector::formulas(const Model& m, const std::string& scope) {
  const auto* f = m.formulas && m.formulas->scope == scope ? m.formulas.get() : nullptr;
  if (m.formulas_come) ui::muted("%s", tr("being read…"));
  else if (f == nullptr || f->marked == 0) ui::muted("%s", tr("None yet"));
  if (f != nullptr && !f->leaf && f->marked > 0) outside_rows(m, *f);
  if (f != nullptr && f->leaf) {
    for (const auto& p : f->parts) {
      const std::string head = fmt::format("{}  {}###{}", p.name, fmt::format(fmt::runtime(tr("{} lines")), p.lines), p.id);
      const bool open = ImGui::TreeNodeEx(head.c_str(), f->parts.size() <= 6 && !p.gives.empty() ? ImGuiTreeNodeFlags_DefaultOpen : ImGuiTreeNodeFlags_None);
      tip(base::join(p.functions, ", "));
      if (!open) continue;
      if (p.gives.empty()) ui::muted("%s", tr("no promises yet"));
      if (p.behind) {
        ImGui::PushID("whole");
        ImGui::AlignTextToFramePadding();
        note(tr("there is new or changed code nobody looked at"), theme::col(theme::kOrange));
        if (!s_.only_looks() && ui::icon_button("confirm", Icon::Check, tr("Confirm the whole part: I looked at its code, the promises say what it does"))) s_.worker.confirm_guarantees(p.id, {});
        ImGui::PopID();
      }
      for (std::size_t i = 0; i < p.gives.size() && i < kMostRows; ++i) guarantee_row(p.gives[i], p.id);
      more_rows(p.gives.size());
      for (std::size_t i = 0; i < p.needs.size() && i < kMostRows; ++i) need_row({&p.needs[i]});
      more_rows(p.needs.size());
      ImGui::TreePop();
    }
  }
  if (scope.empty() || s_.only_looks() || s_.tool) return;  // the whole project is marked from the command line, after its price
  ImGui::Spacing();
  const bool again = f != nullptr && f->marked > 0;
  if (ui::icon_button("write_formulas", Icon::Agent, tr("A model reads the code part by part and writes what each part guarantees"), false, again ? tr("Bring up to date") : tr("Write the promises"))) ImGui::OpenPopup("formulas_ask");
  if (ImGui::BeginPopup("formulas_ask")) {
    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 22);
    ImGui::TextUnformatted(tr("A model reads the code of the parts without promises or behind their code. [spec] budget_usd of karkas.toml stops it."));
    ImGui::PopTextWrapPos();
    if (ImGui::Button(tr("Only the price"))) {
      s_.run_command("/spec mark " + scope + " --dry-run");
      ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ui::primary_button(with_icon(Icon::Agent, tr("Write")))) {
      s_.run_command("/spec mark " + scope);
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }
}

}  // namespace kk::gui
