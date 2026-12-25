// The page of a ready block (docs/adr/0103): what it is, the variants of its code, and the way into the project.
#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <set>
#include <utility>

#include "kk/analysis/snapshot.hpp"
#include "kk/base/text.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/theme_colors.hpp"
#include "kk/gui/widgets.hpp"
#include "kk/shop/taking.hpp"
#include "library.hpp"
#include "node_look.hpp"

namespace kk::gui {

namespace {

bool has(const std::vector<std::string>& all, const std::string& x) { return std::ranges::contains(all, x); }

// One way of several, side by side; true when it was clicked.
bool way(const std::string& text, bool on, const std::string& why_not = {}) {
  ImGui::PushStyleColor(ImGuiCol_Button, theme::col(on ? theme::kAccentSoft : theme::kLift, on ? 0.18f : 0.03f));
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, theme::col(on ? theme::kAccentSoft : theme::kLift, on ? 0.24f : 0.09f));
  ImGui::PushStyleColor(ImGuiCol_ButtonActive, theme::col(theme::kAccentSoft, 0.3f));
  ImGui::PushStyleColor(ImGuiCol_Border, theme::col(on ? theme::kAccentSoft : theme::kBorderStrong, on ? 0.6f : 0.8f));
  ImGui::PushStyleColor(ImGuiCol_Text, theme::col(on ? theme::kText : why_not.empty() ? theme::kTextMuted : theme::kTextFaint));
  ui::same_line_if_fits(ui::button_width(text.c_str()), 6);
  const bool pressed = ImGui::Button(text.c_str());
  ImGui::PopStyleColor(5);
  if (!why_not.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", why_not.c_str());
  ui::hand_on_hover();
  return pressed;
}

// The word before a row of ways.
void row_name(const char* text) {
  const float x = ImGui::GetCursorPosX();
  ImGui::AlignTextToFramePadding();
  ui::muted("%s", text);
  ImGui::SameLine(0, 0);
  ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX() + 8, x + ImGui::GetFontSize() * 5));
  ImGui::Dummy(ImVec2(0, ImGui::GetFrameHeight()));
}

// The first word of a row of tabs stands over the text below it.
void tabs_over_text(const char* id, const std::vector<ui::TextTab>& tabs, int* chosen) {
  ImGui::SetCursorPosX(std::max(0.0f, ImGui::GetCursorPosX() - std::round(ImGui::GetFontSize() * 0.6f)));
  (void)ui::text_tabs(id, tabs, chosen);
}

}  // namespace

Languages Library::languages_of(const std::vector<std::string>& nodes) const {
  Languages out{.own = {}, .whole = shop::languages_of(*seen_, nodes)};
  for (const auto& id : nodes) {
    const auto& n = *seen_->find(id);
    for (const auto* x : n.block ? std::vector<const shop::Node*>{&n} : shop::with_taken(*seen_, n)) {
      for (const auto& l : x->languages()) {
        if (!has(out.own, l)) out.own.push_back(l);
      }
    }
  }
  std::ranges::sort(out.own);
  return out;
}

std::string Library::language_of(const Model& m, const std::vector<std::string>& nodes) const {
  return language_to_show(m.shop, languages_of(nodes), {nodes == std::vector{chosen_} ? language_there_ : "", language_, needed_.filter.language});
}

shop::TakeOptions Library::how(const Model& m, const std::vector<std::string>& nodes, const std::vector<std::string>& bases) const {
  shop::TakeOptions out;
  out.into = into_.value_or(m.snap->block(s_.req.scope) != nullptr ? s_.req.scope : "");
  out.language = language_to_take(m.shop, language_of(m, nodes));
  out.bases = bases;
  out.anyway = anyway_ && m.shop.imported;
  if (const auto* b = m.snap->block(caller_.value_or(s_.req.selected)); b != nullptr && b->kind != "group") out.users = {b->id};
  return out;
}

void Library::take(const std::vector<std::string>& nodes, const shop::TakeOptions& how, const Model& m) {
  s_.worker.take_nodes(nodes, how);
  waiting_ = m.took.count + 1;
  took_on_ = chosen_;
}

void Library::node_page(const Model& m, const shop::Node& n) {
  const float fs = ImGui::GetFontSize();
  title(m, n);
  if (answer_ && asked_ == wanted_) {
    if (const auto* x = answer_->about(n.id)) {
      wrapped(with_icon(Icon::Sparkle, x->why), theme::col(theme::kAccentSoft));
      if (!x->lacks.empty()) wrapped(say("Lacks: {}", x->lacks), theme::col(theme::kOrange));
    }
  }
  ImGui::Dummy(ImVec2(0, fs * 0.2f));
  variants(m, n);
  ImGui::Dummy(ImVec2(0, fs * 0.2f));
  taking(m, n);
  ImGui::Dummy(ImVec2(0, fs * 0.4f));
  if (!n.block) {
    heading(tr("Blocks inside"));
    std::vector<const shop::Node*> inside;
    for (const auto* x : shop::with_taken(*seen_, n)) inside.push_back(x);
    small_rows(inside);
    return;
  }
  tabs_over_text("page_tabs", {{.text = tr("About")}, {.text = tr("Code")}}, &tab_);
  const ImVec2 at = ImGui::GetWindowPos();
  const float y = ImGui::GetItemRectMax().y;
  ImGui::GetWindowDrawList()->AddLine(ImVec2(at.x, y), ImVec2(at.x + ImGui::GetWindowWidth() - 1, y), ImGui::GetColorU32(theme::col(theme::kBorder)));
  if (tab_ == 0) about(m, n);
  else code(m, n);
}

void Library::title(const Model&, const shop::Node& n) {
  const float fs = ImGui::GetFontSize(), side = std::round(fs * 3.8f);
  const ImVec2 a = ImGui::GetCursorScreenPos();
  tile(ImGui::GetWindowDrawList(), a, side, node_icon(n), topic_color(n.group));
  ImGui::SetCursorScreenPos(ImVec2(a.x + side + fs, a.y));
  ImGui::BeginGroup();
  ImGui::PushFont(theme::title_font());
  ImGui::TextUnformatted(ui::ellipsize(n.id, ImGui::GetContentRegionAvail().x).c_str());
  ImGui::PopFont();
  if (ui::chip("topic", topic_title(n.group), ImGui::ColorConvertFloat4ToU32(topic_color(n.group)), tr("Show this topic"))) {
    needed_.filter.group = n.group;
    page_open_ = false;
  }
  const std::string from = n.online ? std::string(tr("from the internet")) : n.folder.empty() ? std::string(tr("comes with Karkas")) : say("from {}", n.folder);
  std::vector<std::string> facts{say("version {}", n.version), from};
  if (!n.author.empty()) facts.insert(facts.begin() + 1, say("by {}", n.author));
  for (const auto& text : facts) {
    ui::same_line_if_fits(ImGui::CalcTextSize(text.c_str()).x, fs);
    ImGui::AlignTextToFramePadding();
    ui::muted("%s", ui::ellipsize_path(text, ImGui::GetContentRegionAvail().x).c_str());
  }
  ImGui::EndGroup();
  ImGui::SetCursorScreenPos(ImVec2(a.x, std::max(a.y + side, ImGui::GetItemRectMax().y) + fs * 0.7f));
  wrapped(purpose_of(n), theme::col(theme::kText));
}

// The languages and what the code stands on there, its own or that of what comes with it. Each block takes the first base it has.
void Library::variants(const Model& m, const shop::Node& n) {
  const auto languages = languages_of({n.id}).own;
  if (languages.empty()) {
    if (n.block) wrapped(tr("No code yet: the agents write it by the cases of its card"), theme::col(theme::kTextMuted));
    return;
  }
  const auto language = language_of(m, {n.id});
  row_name(tr("Language"));
  for (const auto& l : languages) {
    if (way(language_name(l) + "###" + l, l == language, takes_language(m.shop, l) ? "" : say("The project has no {}", language_name(l)))) {
      language_ = l;
      language_there_.clear();
      took_on_.reset();  // what the last try said was of another variant
    }
  }
  // What each base is to the blocks that come: whose code stands on it in this language, or only in another one.
  struct On {
    const shop::Base* base;
    std::vector<const shop::Node*> nodes;
  };
  std::vector<On> all;
  std::vector<std::string> without;
  for (const auto* x : shop::with_taken(*seen_, n)) {
    if (!has(x->languages(), language)) without.push_back(x->id);
    for (const auto& b : x->bases) {
      auto it = std::ranges::find(all, b.id, [](const On& o) { return o.base->id; });
      if (it == all.end()) it = all.insert(all.end(), {&b, {}});
      if (x == &n) it->base = &b;  // what it means for the block itself
      if (has(x->variants(), language + "." + b.id)) it->nodes.push_back(x);
    }
  }
  std::erase_if(bases_, [&](const auto& b) { return std::ranges::none_of(all, [&](const On& o) { return o.base->id == b && !o.nodes.empty(); }); });
  if (!all.empty()) {
    row_name(tr("Base"));
    if (way(tr("Own code"), bases_.empty())) {
      bases_.clear();
      took_on_.reset();
    }
    for (const auto& o : all) {
      const bool on = has(bases_, o.base->id);
      if (!way(o.base->name + "###" + o.base->id, on, o.nodes.empty() ? say("Not in {}", language_name(language)) : "") || o.nodes.empty()) continue;
      took_on_.reset();
      if (on) std::erase(bases_, o.base->id);
      else bases_ = with_base(n, std::move(bases_), o.base->id);
    }
  }
  for (const auto& o : all) {
    if (!has(bases_, o.base->id)) continue;
    std::vector<std::string> ids, needs;
    for (const auto* x : o.nodes) {
      ids.push_back(x->id);
      if (const auto it = x->install.find(language + "." + o.base->id); it != x->install.end() && !has(needs, it->second)) needs.push_back(it->second);
    }
    wrapped(has(ids, n.id) ? text_of(*o.base) : o.base->name + ": " + base::join(ids, ", "), theme::col(theme::kTextMuted));
    if (!needs.empty()) wrapped(say("Needs {}", base::join(needs, ", ")), theme::col(theme::kOrange));
  }
  if (!without.empty()) wrapped(say("Without code in {}: {}. The agents write it by the cases of the card", language_name(language), base::join(without, ", ")), theme::col(theme::kOrange));
  if (!n.block) return;
  if (const double noticed = n.noticed(variant_to_show(n, language, bases_)); noticed >= 0) wrapped(say("Its tests notice {:.0f} % of small wrong changes in this code", 100 * noticed), theme::col(theme::kTextMuted));
}

void Library::in_project(const Model& m, const shop::Node& n) {
  const auto at = m.shop.taken.find(n.id);
  const bool one = at != m.shop.taken.end();  // a kit is no block
  const auto variant = one ? variant_name(n, at->second.language, at->second.base) : "";
  ImGui::AlignTextToFramePadding();
  ImGui::TextColored(theme::col(theme::kGreen), "%s", with_icon(Icon::CheckCircle, variant.empty() ? std::string(tr("In the project")) : say("In the project: {}", variant)).c_str());
  if (!one) return;
  ui::same_line_if_fits(ui::icon_button_width(Icon::Schema, at->second.block.c_str()), 8);
  if (ui::icon_button("show", Icon::Schema, tr("Show it on the schema"), false, at->second.block.c_str())) s_.go_to(m, at->second.block);
}

void Library::waits(const Model&, const shop::Node& n, const Waiting& w) {
  const auto variant = n.block && w.from.node == n.id ? variant_name(n, w.from.lang, w.from.base) : "";
  wrapped(with_icon(Icon::Clock, say("{} waits for your approval", w.change->id) + (variant.empty() ? "" : ": " + variant)), theme::col(theme::kOrange));
  // "takes cache from the library; cache needs Node 22.13+": what there is to know beside that.
  const auto& reason = w.change->reason.value;
  if (const auto notes = reason.find("; "); notes != std::string::npos) wrapped(std::string_view(reason).substr(notes + 2), theme::col(theme::kTextMuted));
  if (ui::primary_button(with_icon(Icon::Check, tr("Approve")))) s_.worker.approve_change(w.change->id);
  ImGui::SameLine();
  if (ImGui::Button(tr("Look at the change"))) {
    s_.req.change = w.change->id;
    s_.shown.side = SideView::Changes;
    if (!std::exchange(s_.settings.show_side, true)) s_.settings_changed();
  }
}

void Library::taking(const Model& m, const shop::Node& n) {
  const auto all = shop::with_taken(*seen_, n);
  const bool there = there_of_.second && there_of_.second->whole;
  if (there) in_project(m, n);
  for (const auto* x : all) {
    if (!there && x != (n.block ? &n : all.front())) continue;  // a part of it alone is on its way: that is not this block
    if (const auto w = waiting_for(m.changes, x->id)) return waits(m, n, *w);
  }
  if (there && chosen(m) == began_) return;
  const auto languages = languages_of({n.id}).own;
  const auto language = language_of(m, {n.id});
  const bool ours = languages.empty() || takes_language(m.shop, language);
  const bool none = !languages.empty() && std::ranges::none_of(languages, [&](const auto& l) { return takes_language(m.shop, l); });
  if (m.shop.imported) {
    wrapped(tr("The project has code of its own. A ready block in the place of code that works changes what the program does: that is your decision."), theme::col(theme::kOrange));
    ImGui::Checkbox(tr("Take it all the same"), &anyway_);
  }
  ImGui::BeginDisabled(!may_take(m) || (!ours && !none));
  auto options = how(m, {n.id}, bases_);
  if (there) {  // it stays where it is, and whoever calls it does
    options.into.clear();
    options.users.clear();
    if (ui::primary_button(with_icon(Icon::Refresh, tr("Replace with this variant")))) take({n.id}, options, m);
  } else if (ui::primary_button(with_icon(Icon::Plus, tr("Take into the project")))) {
    take({n.id}, options, m);
  }
  ImGui::EndDisabled();
  ui::hand_on_hover();
  if (there) wrapped(tr("Only code that nobody has changed since it was taken is replaced"), theme::col(theme::kTextMuted));
  else where(m);
  if (none) wrapped(tr("No code in the language of the project: its card comes with the cases, the agents write it"), theme::col(theme::kTextMuted));
  else if (!ours) wrapped(say("The project has no {}", language_name(language)), theme::col(theme::kOrange));
  took(m, n.id);
}

void Library::where(const Model& m) {
  Options groups, blocks;
  for (const auto& b : m.snap->blocks) (b.kind == "group" ? groups : blocks).emplace_back(b.id, b.kind == "group" ? say("In the group {}", b.id) : say("{} calls it", b.id));
  auto into = into_.value_or(m.snap->block(s_.req.scope) != nullptr ? s_.req.scope : "");
  auto caller = caller_.value_or(s_.req.selected);
  const auto was = std::pair(into, caller);
  if (!groups.empty()) choice("into", tr("At the top level"), tr("At the top level"), &into, groups);
  if (!blocks.empty()) choice("caller", tr("Nobody calls it yet"), tr("Nobody calls it yet"), &caller, blocks);
  if (into != was.first) into_ = into;
  if (caller != was.second) caller_ = caller;
}

void Library::took(const Model& m, const std::string& page) {
  if (took_on_ != page || waiting_ == 0) return;
  if (busy(m)) ui::muted("%s", tr("Writing the change…"));
  else if (!m.took.error.empty()) wrapped(m.took.error, theme::col(theme::kRed));
  else if (page.empty()) wrapped(say("{} waits for your approval", m.took.change), theme::col(theme::kOrange));
}

// --- the tabs --------------------------------------------------------------------------------------

void Library::small_rows(const std::vector<const shop::Node*>& nodes) {
  const float fs = ImGui::GetFontSize(), h = std::round(fs * 2.3f), side = std::round(fs * 1.7f);
  for (const auto* n : nodes) {
    ImGui::PushID(n->id.c_str());
    const ImVec2 a = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x;
    const std::vector<std::string> bases = bases_;
    if (row_button("small", h, false)) {
      open(n->id);
      bases_ = bases;
    }
    tooltip(purpose_of(*n));
    auto* dl = ImGui::GetWindowDrawList();
    tile(dl, ImVec2(a.x + 4, a.y + (h - side) * 0.5f), side, node_icon(*n), topic_color(n->group));
    const float x = a.x + side + fs, y = a.y + (h - fs) * 0.5f;
    const float name = ImGui::CalcTextSize(n->id.c_str()).x;
    dl->AddText(ImVec2(x, y), ImGui::GetColorU32(theme::col(theme::kText)), n->id.c_str());
    dl->AddText(ImVec2(x + name + fs, y), ImGui::GetColorU32(theme::col(theme::kTextMuted)), ui::ellipsize(purpose_of(*n), a.x + w - x - name - fs * 1.4f).c_str());
    ImGui::PopID();
  }
}

void Library::about(const Model& m, const shop::Node& n) {
  const auto hit = std::ranges::find(hits_, &n, &shop::Hit::node);
  if (hit != hits_.end() && hit->functions.size() + hit->gives.size() > 0) {
    heading(tr("Of your description"));
    for (const auto* rows : {&hit->functions, &hit->gives}) {
      for (const auto& r : *rows) {
        const auto text = guarantee_of(*seen_, r.asked);
        ImGui::TextColored(match_color(r.match), "%s", icon(match_icon(r.match)));
        ImGui::SameLine(0, ImGui::GetFontSize() * 0.5f);
        // Of a kit the block that has it, and what its code has to stand on.
        const bool say_who = r.match != shop::Match::No && (r.node != n.id || !r.base.empty());
        wrapped((text.empty() ? r.asked : text) + (say_who ? " (" + named(*seen_->find(r.node), r.base) + ")" : ""), theme::col(r.match == shop::Match::No ? theme::kTextMuted : theme::kText));
      }
    }
  }
  const auto language = language_of(m, {n.id});
  const auto variant = variant_to_show(n, language, bases_);
  if (functions_of_ != std::pair(&n, variant)) {
    functions_of_ = {&n, variant};
    functions_.clear();
    made_with_ = shop::made_with(n, variant);
    for (const auto& p : variant.empty() ? n.block->ports : shop::functions_of(n, variant)) functions_.push_back(p.signature());
  }
  heading(tr("Functions"));
  if (!made_with_.empty()) wrapped(say("made with {}", made_with_), theme::col(theme::kTextMuted));
  const float fs = ImGui::GetFontSize(), side = std::round(fs * 0.55f);
  for (const auto& f : functions_) {  // a square before each, as at the edge of a block
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float y = std::round(at.y + (fs - side) * 0.5f);
    ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(at.x, y), ImVec2(at.x + side, y + side), ImGui::GetColorU32(theme::col(theme::kPurple)), 1.5f);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + fs * 1.2f);
    wrapped(f, theme::col(theme::kText));
  }
  if (!n.modes.empty()) {
    heading(tr("Modes"));
    for (const auto& mode : n.modes) wrapped(mode.id + ": " + own_words(mode.text, mode.ru), theme::col(theme::kText));
  }
  guarantees(n);
  if (!n.limits.empty()) {
    heading(tr("What it does not do"));
    for (const auto& l : n.limits) wrapped(own_words(l.text, l.ru), theme::col(theme::kText));
  }
  if (!n.rights.empty()) {
    heading(tr("What it does beside computing"));
    for (const auto& r : n.rights) wrapped(right_name(r.kind) + ": " + own_words(r.why, r.ru), theme::col(theme::kText));
  }
  std::vector<const shop::Node*> along;
  for (const auto* x : shop::with_taken(*seen_, n)) {
    if (x != &n) along.push_back(x);
  }
  if (along.empty()) return;
  heading(tr("Comes along"));
  small_rows(along);
}

void Library::guarantees(const shop::Node& n) {
  heading(tr("Guarantees"));
  wrapped(tr("Tick what you need: it becomes a line of the block you need, and the library finds who has all of it."), theme::col(theme::kTextMuted));
  ImGui::Spacing();
  for (std::size_t i = 0; i < n.block->gives.size(); ++i) {
    const auto& g = n.block->gives[i];
    ImGui::PushID(static_cast<int>(i));
    bool on = needed_.needs(g.ref());
    bool changed = ImGui::Checkbox("##need", &on);
    ui::hand_on_hover();
    ImGui::SameLine(0, 8);
    ImGui::BeginGroup();
    ImGui::AlignTextToFramePadding();
    wrapped(guarantee_of(n, i), theme::col(theme::kText));
    if (ImGui::IsItemClicked()) {
      on = !on;
      changed = true;
    }
    const auto cases = std::ranges::count_if(n.block->proofs, [&](const auto& p) { return p.ref() == g.ref(); });
    wrapped(say("cases: {}", cases) + "    " + g.claim.str(), theme::col(theme::kTextFaint));
    ImGui::EndGroup();
    if (changed) needed_.need(g.ref(), on);
    ImGui::PopID();
  }
}

// The files of the variant as they come into the project; they can be read and copied here.
void Library::code(const Model& m, const shop::Node& n) {
  const auto language = language_of(m, {n.id});
  const auto variant = variant_to_show(n, language, bases_);
  auto files = n.files_of(variant);
  if (files.empty()) {
    wrapped(tr("No code yet: the agents write it by the cases of its card"), theme::col(theme::kTextMuted));
    return;
  }
  std::vector<std::string> paths;
  for (const auto& [path, text] : files) paths.push_back(path);
  std::ranges::stable_partition(paths, [](const auto& x) { return !x.starts_with("tests/"); });
  int at = 0;
  std::vector<ui::TextTab> tabs;
  for (std::size_t i = 0; i < paths.size(); ++i) {
    if (paths[i] == file_) at = static_cast<int>(i);
    tabs.push_back({.text = std::filesystem::path(paths[i]).filename().string()});
  }
  tabs_over_text("files", tabs, &at);
  file_ = paths[static_cast<std::size_t>(at)];
  const auto shown = n.id + " " + variant + " " + file_;
  if (std::exchange(file_of_, shown) != shown) file_text_ = std::move(files[file_]);
  ImGui::PushFont(theme::mono_font());
  const float least = ImGui::GetTextLineHeight() * 14;
  ImGui::InputTextMultiline(("##" + shown).c_str(), &file_text_, ImVec2(-1, std::max(least, ImGui::GetContentRegionAvail().y)), ImGuiInputTextFlags_ReadOnly);
  ImGui::PopFont();
}

}  // namespace kk::gui
