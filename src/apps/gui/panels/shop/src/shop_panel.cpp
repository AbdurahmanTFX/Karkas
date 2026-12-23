#include "kk/gui/shop_panel.hpp"

#include <fmt/format.h>
#include <imgui.h>

#include <algorithm>
#include <utility>

#include "kk/analysis/snapshot.hpp"
#include "kk/base/text.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/gui/icons.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/theme_colors.hpp"
#include "kk/gui/widgets.hpp"
#include "kk/project/claim.hpp"
#include "kk/project/lang.hpp"

namespace kk::gui {

namespace {

constexpr const char* kKit = "kit";

template <class... A>
std::string say(const char* text, A&&... a) {
  return fmt::format(fmt::runtime(tr(text)), std::forward<A>(a)...);
}

const char* group_title(const std::string& group) {
  if (group == "app") return tr("The program");
  if (group == "data") return tr("Data");
  if (group == "game") return tr("Games");
  if (group == "reliability") return tr("Reliability");
  if (group == "web") return tr("Users and requests");
  if (group == "work") return tr("Work and events");
  if (group == kKit) return tr("Kits");
  return group.empty() ? tr("Others") : group.c_str();
}

std::string language_name(const std::string& id) {
  const auto* l = project::language_by_id(id);
  return l != nullptr ? l->name : id;
}

const std::string& purpose_of(const shop::Node& n) { return lang() == Lang::Ru && !n.ru.empty() ? n.ru : n.purpose; }

std::string guarantee_of(const shop::Node& n, std::size_t i) {
  if (lang() == Lang::Ru) {
    if (const auto ru = n.gives_ru.find(n.block->gives[i].id); ru != n.gives_ru.end()) return ru->second;
  }
  return i < n.block->invs.size() ? n.block->invs[i].text : n.block->gives[i].claim.str();
}

void wrapped(const std::string& text, ImVec4 color) {
  ImGui::PushTextWrapPos(0);
  ImGui::TextColored(color, "%s", text.c_str());
  ImGui::PopTextWrapPos();
}

void tooltip(const std::string& text) {
  if (text.empty() || !ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal) || !ImGui::BeginTooltip()) return;
  ImGui::PushTextWrapPos(ImGui::GetFontSize() * 30);
  ImGui::TextUnformatted(text.c_str());
  ImGui::PopTextWrapPos();
  ImGui::EndTooltip();
}

// A box and what it stands for beside it, in as many lines as that takes; a click on the text counts too.
bool box(const char* id, const std::string& text, bool* on, const char* tip = nullptr) {
  bool changed = ImGui::Checkbox(id, on);
  if (tip != nullptr && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip);
  ui::hand_on_hover();
  ImGui::SameLine(0, 6);
  ImGui::AlignTextToFramePadding();
  wrapped(text, theme::col(theme::kText));
  if (ImGui::IsItemClicked()) {
    *on = !*on;
    changed = true;
  }
  ui::hand_on_hover();
  return changed;
}

bool has(const std::vector<std::string>& all, const std::string& x) { return std::ranges::find(all, x) != all.end(); }

// The languages these nodes can be taken in here, what one of them works with counted too.
std::vector<std::string> languages_for(const Model& m, const shop::Catalogue& c, const std::vector<std::string>& nodes) {
  std::vector<std::string> out;
  const auto all_have = [&](const std::string& id) {
    return std::ranges::all_of(nodes, [&](const auto& name) {
      const auto* n = c.find(name);
      return n != nullptr && std::ranges::all_of(shop::with_taken(c, *n), [&](const auto* x) { return has(x->languages(), id); });
    });
  };
  for (const char* id : {"python", "javascript", "cpp"}) {
    if ((m.shop.open || has(m.shop.languages, id)) && all_have(id)) out.emplace_back(id);
  }
  return out;
}

}  // namespace

void ShopPanel::read_anew(const Model& m) {
  if (seen_ == m.shop.nodes && words_found_ == words_) return;
  const auto& c = *m.shop.nodes;
  if (seen_ != m.shop.nodes) {
    seen_ = m.shop.nodes;
    code_.clear();
    for (const auto& n : c.nodes) {
      std::vector<std::string> code;
      for (const auto& id : n.languages()) {
        const double noticed = n.noticed(id);
        code.push_back(noticed < 0 ? say("{}: not measured", language_name(id)) : say("{}: its tests notice {:.0f} % of small wrong changes", language_name(id), 100 * noticed));
      }
      code_[n.id] = base::join(code, "\n");
    }
    std::erase_if(needs_, [&](const auto& x) { return !shop::need_of(c, x); });
    tick("", false);
  }
  words_found_ = words_;
  found_.clear();
  for (const auto* n : shop::find_words(c, words_)) found_.push_back(n->id);
}

void ShopPanel::show_the_change(const Model& m) {
  if (waiting_ == 0 || m.shop.takes < waiting_) return;
  waiting_ = 0;
  if (m.shop.change.empty()) return;  // the error is shown where the button is
  needs_.clear();
  choice_ = {};
  s_.req.change = m.shop.change;
  s_.shown.side = SideView::Changes;
}

void ShopPanel::draw(const Model& m) {
  if (!m.shop.nodes) {
    ui::muted("%s", tr("Reading the shop…"));
    return;
  }
  read_anew(m);
  show_the_change(m);
  if (level_ != s_.req.scope) how_.into = level_ = s_.req.scope;  // into the group on the screen, until another one is chosen
  if (const auto* into = m.snap->block(how_.into); into == nullptr || into->kind != "group") how_.into.clear();
  const auto& c = *m.shop.nodes;
  ui::search_box("##shop_words", &words_, tr("What is needed: cache, sign in, retry"), ImGui::GetContentRegionAvail().x, false, false);
  ImGui::Spacing();
  if (!needs_.empty()) needed(m, c);
  const auto* n = c.find(chosen_);
  const float room = ImGui::GetContentRegionAvail().y;
  if (list_h_ <= 0) list_h_ = room * 0.42f;
  list_h_ = std::clamp(list_h_, 90.0f, std::max(90.0f, room - 160.0f));
  ImGui::BeginChild("nodes", ImVec2(0, n != nullptr ? list_h_ : 0));
  list(m, c);
  ImGui::EndChild();
  if (n == nullptr) return;
  ui::hsplitter("shop_split", &list_h_, 90.0f, 160.0f, room, ImGui::GetContentRegionAvail().x);
  details(m, c, *n);
}

void ShopPanel::list(const Model& m, const shop::Catalogue& c) {
  if (!words_.empty()) {
    if (found_.empty()) ui::muted("%s", tr("Nothing in the shop is about that"));
    for (const auto& id : found_) {
      if (const auto* n = c.find(id)) row(m, *n);
    }
    return;
  }
  std::map<std::string, std::vector<const shop::Node*>> groups;
  for (const auto& n : c.nodes) groups[n.group].push_back(&n);
  const auto show = [&](const std::string& group) {
    if (!ui::section(ui::counted(group_title(group), groups[group].size(), ("###shop_" + group).c_str()).c_str())) return;
    for (const auto* n : groups[group]) row(m, *n);
  };
  for (const auto& [group, _] : std::map(groups)) {
    if (group != kKit) show(group);
  }
  if (groups.contains(kKit)) show(kKit);
  for (const auto& p : c.problems) wrapped(p, theme::col(theme::kOrange));
}

// Two lines: its name and what it is for; a check when the project has it.
void ShopPanel::row(const Model& m, const shop::Node& n) {
  const float line = ImGui::GetTextLineHeight();
  ImGui::PushID(n.id.c_str());
  const bool on = chosen_ == n.id;
  if (ImGui::Selectable("##node", on, 0, ImVec2(0, line * 2.15f))) chosen_ = on ? std::string() : n.id;
  ui::hand_on_hover();
  tooltip(purpose_of(n));
  const ImVec2 a = ImGui::GetItemRectMin();
  const ImVec2 b = ImGui::GetItemRectMax();
  auto* dl = ImGui::GetWindowDrawList();
  const char* sign = icon(n.block ? Icon::Cube : Icon::Layers);
  const float x = a.x + ImGui::CalcTextSize(sign).x + 8;
  const float end = m.shop.taken.contains(n.id) ? b.x - line * 1.4f : b.x - 4;
  dl->AddText(ImVec2(a.x + 2, a.y + 1), ImGui::GetColorU32(theme::col(n.block ? theme::kAccentSoft : theme::kPurple)), sign);
  dl->AddText(ImVec2(x, a.y + 1), ImGui::GetColorU32(ImGuiCol_Text), ui::ellipsize(n.id, end - x).c_str());
  dl->AddText(ImVec2(x, a.y + line + 2), ImGui::GetColorU32(ImGuiCol_TextDisabled), ui::ellipsize(purpose_of(n), b.x - x - 4).c_str());
  if (end < b.x - 4) dl->AddText(ImVec2(end + line * 0.2f, a.y + 1), ImGui::GetColorU32(theme::col(theme::kGreen)), icon(Icon::Check));
  ImGui::PopID();
}

void ShopPanel::tick(const std::string& give, bool on) {
  std::erase(needs_, give);
  if (on) needs_.push_back(give);
  std::vector<project::Claim> claims;
  for (const auto& x : needs_) {
    if (auto claim = shop::need_of(*seen_, x)) claims.push_back(std::move(*claim));
  }
  choice_ = claims.empty() ? shop::Choice{} : shop::pick(*seen_, claims, 4);
}

// What was ticked in the details of the nodes, and the smallest choices that give all of it.
void ShopPanel::needed(const Model& m, const shop::Catalogue& c) {
  if (!ui::section(ui::counted(tr("Needed"), needs_.size(), "###shop_needs").c_str())) return;
  const float em = ImGui::GetFontSize();
  std::string gone;
  for (const auto& give : needs_) {
    const auto* n = c.find(give.substr(0, give.rfind(".G")));
    if (n == nullptr || !n->block) continue;
    const auto it = std::ranges::find(n->block->gives, give, [](const auto& g) { return g.ref(); });
    if (it == n->block->gives.end()) continue;
    ImGui::PushID(give.c_str());
    if (ui::icon_button("drop", Icon::Close, tr("Not needed"))) gone = give;
    ImGui::SameLine(0, 4);
    ImGui::AlignTextToFramePadding();
    const auto text = guarantee_of(*n, static_cast<std::size_t>(it - n->block->gives.begin()));
    ImGui::TextUnformatted(ui::ellipsize(text, ImGui::GetContentRegionAvail().x).c_str());
    tooltip(give + "\n" + text);
    ImGui::PopID();
  }
  if (!gone.empty()) tick(gone, false);
  if (!choice_.options.empty()) wrapped(tr("The smallest choices that give all of it"), theme::col(theme::kTextMuted));
  for (std::size_t i = 0; i < choice_.options.size(); ++i) {
    const auto& o = choice_.options[i];
    ImGui::PushID(static_cast<int>(i));
    const auto label = with_icon(Icon::Plus, tr("Take"));
    ImGui::BeginDisabled(waiting_ != 0 || (m.shop.imported && !how_.anyway));
    if (ImGui::Button(label.c_str())) take(m, o.nodes);
    ImGui::EndDisabled();
    ui::hand_on_hover();
    ImGui::SameLine(0, em * 0.5f);
    ImGui::AlignTextToFramePadding();
    const auto text = base::join(o.nodes, " + ") + (o.blocks.size() > o.nodes.size() ? " (" + base::join(o.blocks, ", ") + ")" : "");
    ImGui::TextUnformatted(ui::ellipsize(text, ImGui::GetContentRegionAvail().x).c_str());
    tooltip(text + (o.also.empty() ? "" : "\n" + say("also: {}", base::join(o.also, ", "))));
    ImGui::PopID();
  }
  ImGui::Spacing();
}

void ShopPanel::details(const Model& m, const shop::Catalogue& c, const shop::Node& n) {
  ImGui::BeginChild("node", ImVec2(0, 0));
  ImGui::PushFont(theme::title_font());
  ImGui::TextUnformatted(n.id.c_str());
  ImGui::PopFont();
  wrapped(purpose_of(n), theme::col(theme::kText));
  ImGui::Spacing();
  take_row(m, c, n);
  std::vector<std::string> comes;
  for (const auto* x : shop::with_taken(c, n)) {
    if (x != &n) comes.push_back(x->id);
  }
  if (!comes.empty()) wrapped(say(n.block ? "Works with {}: what the project lacks of it comes too" : "Brings {}", base::join(comes, ", ")), theme::col(theme::kTextMuted));
  ImGui::Spacing();
  if (n.block) {
    guarantees(n);
    if (ui::section(tr("Functions"))) {
      ImGui::PushFont(theme::mono_font());
      for (const auto& p : n.block->ports) wrapped(p.signature(), theme::col(theme::kText));
      ImGui::PopFont();
    }
    if (ui::section(tr("Code"))) wrapped(code_[n.id].empty() ? std::string(tr("None yet: the agents write it by the cases of its card")) : code_[n.id], theme::col(theme::kTextMuted));
  }
  ImGui::EndChild();
}

// Into which group, for whom, in which language; the button.
void ShopPanel::take_row(const Model& m, const shop::Catalogue& c, const shop::Node& n) {
  if (const auto here = m.shop.taken.find(n.id); here != m.shop.taken.end()) {
    ImGui::TextColored(theme::col(theme::kGreen), "%s", icon(Icon::CheckCircle));
    ImGui::SameLine(0, 6);
    if (ImGui::SmallButton(say("In the project: {}", here->second).c_str())) s_.go_to(m, here->second);
    ui::hand_on_hover();
    return;
  }
  const float width = ImGui::GetContentRegionAvail().x;
  const auto& blocks = m.snap->blocks;
  if (std::ranges::any_of(blocks, [](const auto& b) { return b.kind == "group"; })) {
    ImGui::SetNextItemWidth(width);
    if (ImGui::BeginCombo("##into", (how_.into.empty() ? std::string(tr("At the top level")) : say("In the group {}", how_.into)).c_str())) {
      if (ImGui::Selectable(tr("At the top level"), how_.into.empty())) how_.into.clear();
      for (const auto& b : blocks) {
        if (b.kind == "group" && ImGui::Selectable(b.id.c_str(), how_.into == b.id)) how_.into = b.id;
      }
      ImGui::EndCombo();
    }
  }
  const auto languages = languages_for(m, c, {n.id});
  if (languages.size() > 1) {
    if (!has(languages, how_.language)) how_.language = languages.front();
    ImGui::SetNextItemWidth(width);
    if (ImGui::BeginCombo("##language", language_name(how_.language).c_str())) {
      for (const auto& id : languages) {
        if (ImGui::Selectable(language_name(id).c_str(), how_.language == id)) how_.language = id;
      }
      ImGui::EndCombo();
    }
  } else if (languages.empty() && n.block) {
    wrapped(tr("No code in the language of the project: its card comes with the cases, the agents write it"), theme::col(theme::kTextMuted));
  }
  if (const auto* b = m.snap->block(s_.req.selected); b != nullptr && b->kind != "group") {
    box("##call", say("{} calls it", b->id), &call_);
  } else if (!blocks.empty()) {
    wrapped(tr("Select the block that will call it: the link comes too"), theme::col(theme::kTextMuted));
  }
  if (m.shop.imported) {
    wrapped(tr("The project has code of its own. A ready block in the place of code that works changes what the program does: that is your decision."), theme::col(theme::kOrange));
    box("##anyway", tr("Take it all the same"), &how_.anyway);
  }
  ImGui::BeginDisabled(waiting_ != 0 || (m.shop.imported && !how_.anyway));
  if (ui::primary_button(with_icon(Icon::Plus, tr("Take into the project")))) take(m, {n.id});
  ImGui::EndDisabled();
  ui::hand_on_hover();
  if (waiting_ == 0 && !m.shop.error.empty()) wrapped(m.shop.error, theme::col(theme::kRed));
}

void ShopPanel::guarantees(const shop::Node& n) {
  if (!ui::section(ui::counted(tr("Guarantees"), n.block->gives.size(), "###shop_gives").c_str())) return;
  for (std::size_t i = 0; i < n.block->gives.size(); ++i) {
    const auto& g = n.block->gives[i];
    ImGui::PushID(static_cast<int>(i));
    bool on = has(needs_, g.ref());
    if (box("##need", guarantee_of(n, i), &on, tr("Needed: finds the smallest choice of blocks that gives everything ticked"))) tick(g.ref(), on);
    const auto cases = std::ranges::count_if(n.block->proofs, [&](const auto& p) { return p.ref() == g.ref(); });
    const float beside = ImGui::GetFrameHeight() + 6;
    ImGui::Indent(beside);
    wrapped(say("cases: {}", cases) + " · " + g.claim.str(), theme::col(theme::kTextMuted));
    ImGui::Unindent(beside);
    ImGui::PopID();
  }
}

void ShopPanel::take(const Model& m, const std::vector<std::string>& nodes) {
  auto how = how_;
  const auto languages = languages_for(m, *seen_, nodes);
  if (languages.size() < 2 && !m.shop.open) how.language.clear();  // nothing to choose
  else if (!has(languages, how.language)) how.language = languages.empty() ? "python" : languages.front();
  if (const auto* b = m.snap->block(s_.req.selected); call_ && b != nullptr && b->kind != "group") how.users = {b->id};
  how.anyway = how.anyway && m.shop.imported;
  s_.worker.take_nodes(nodes, how);
  waiting_ = m.shop.takes + 1;
}

}  // namespace kk::gui
