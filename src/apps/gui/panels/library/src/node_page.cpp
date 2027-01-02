// The page of a ready block (docs/adr/0103): what it is, the variants of its code, and the way into the project.
#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <set>
#include <utility>

#include "kk/analysis/snapshot.hpp"
#include "kk/base/platform.hpp"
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
  out.into = level(m);
  out.language = language_to_take(m.shop, language_of(m, nodes));
  out.bases = bases;
  out.anyway = anyway_ && m.shop.imported;
  return out;
}

void Library::take(const std::vector<std::string>& nodes, const shop::TakeOptions& how, const Model& m) {
  s_.worker.take_nodes(nodes, how);
  waiting_ = m.took.count + 1;
  took_on_ = chosen_;
}

// Its blocks, cards and code as a project in a tab of its own, which nothing is changed in (docs/adr/0111). It is laid out anew each time in a
// folder of this program, never in the project.
void Library::look_button(const Model& m, const shop::Node& n) {
  if (languages_of({n.id}).own.empty()) return;  // no code yet
  const auto label = with_icon(Icon::Eye, tr("Look inside"));
  ui::same_line_if_fits(ui::button_width(label.c_str()));
  if (!ImGui::Button(label.c_str())) return;
  shop::TakeOptions how{.into = {}, .language = language_of(m, {n.id}), .users = {}, .bases = bases_};
  const std::string variant = how.language + (bases_.empty() ? "" : "." + bases_.front());
  const auto folder = base::data_home() / "karkas" / "looks" / variant / n.id;
  std::error_code ec;
  std::filesystem::remove_all(folder, ec);
  const auto laid = shop::lay_alone(*seen_, n, how, folder);
  if (!laid || !laid->empty()) {
    s_.worker.say(laid ? laid->front() : laid.error().message);
    return;
  }
  s_.ask.tab = State::Ask::Another{.root = folder, .seen = {.block = "", .library = n.id, .variant = variant}};
}

// The schema says where it was let go (State::Ask::library_drop); what it becomes is a change like any other, shown on that place.
void Library::take_dropped(const Model& m) {
  if (seen_ == nullptr) return;  // nobody has seen the list yet
  if (dropped_ && !busy(m)) {
    if (m.took.error.empty()) {
      s_.req.change = m.took.change;
      s_.lit.ghost = true;
      s_.lit.ghost_shown = dropped_->here ? m.took.change : "";  // inside a closed group: that one is opened
      s_.lit.dropped = {.change = m.took.change, .here = dropped_->here, .x = dropped_->x, .y = dropped_->y};
    } else {
      open(dropped_->node);  // its page says why not
      took_on_ = chosen_;
    }
    dropped_.reset();
  }
  if (!s_.ask.library_drop || busy(m)) return;
  const auto drop = *std::exchange(s_.ask.library_drop, std::nullopt);
  const auto* n = seen_->find(drop.node);
  if (n == nullptr) return;
  if (!may_take(m)) return open(n->id);
  const auto have = languages_of({n->id});
  const bool shown = n->id == chosen_ && drop.variant.empty();  // on its page a variant may be chosen
  auto options = how(m, {n->id}, shown ? bases_ : needed_.filter.base.empty() ? std::vector<std::string>{} : std::vector{needed_.filter.base});
  if (!shown || options.language.empty()) options.language = language_to_take(m.shop, language_to_show(m.shop, have, {}));
  if (!drop.variant.empty()) {  // it was looked at in this one
    options.language = shop::language_of(drop.variant);
    const auto on = shop::base_of(drop.variant);
    options.bases = on.empty() ? std::vector<std::string>{} : std::vector{on};
  }
  options.into = drop.into;
  if (!drop.user.empty()) options.users = {drop.user};
  take({n->id}, options, m);
  took_on_ = n->id;
  dropped_ = drop;
}

void Library::carry(const Model& m, const shop::Node& n) {
  if (!ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceNoHoldToOpenOthers)) return;
  std::string why_not;
  if (m.shop.taken.contains(n.id)) why_not = tr("In the project");
  else if (const auto w = waiting_for(m.changes, n.id)) why_not = say("{} waits for your approval", w->change->id);
  ImGui::SetDragDropPayload(why_not.empty() ? kLibraryDrag : "nothing to drop", n.id.c_str(), n.id.size() + 1);
  ImGui::TextUnformatted(with_icon(node_icon(n), n.id).c_str());
  if (!why_not.empty()) ImGui::TextColored(theme::col(theme::kOrange), "%s", why_not.c_str());
  else if (s_.shown.tab != kSchemaTab) s_.ask.editor_tab = kSchemaTab;  // there it is let go
  ImGui::EndDragDropSource();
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
  if (!s_.only_looks()) publishing(n);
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
    s_.show_side(SideView::Library);
  }
  const std::string from = n.online ? std::string(tr("from the internet")) : say("from {}", n.folder);
  std::vector<std::string> facts{say("version {}", n.version), from};
  if (!n.author.empty()) facts.insert(facts.begin() + 1, say("by {}", n.author));
  ui::same_line_if_fits(ui::icon_button_width(Icon::Bookmark, tr("In Saved")), 6);
  const bool kept = saved(n.id);
  if (ui::icon_button("save", Icon::Bookmark, kept ? tr("Remove from the saved ones") : tr("Put it aside: it is found under Saved, in every project"), kept, kept ? tr("In Saved") : tr("Save"))) save(n.id, !kept);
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
  Options offered;
  for (const auto& l : languages_to_offer(m.shop, languages, language)) offered.emplace_back(l, language_name(l));
  if (auto chosen = language; choice("language", language_name(language), nullptr, &chosen, offered), chosen != language) {
    language_ = chosen;
    language_there_.clear();
    took_on_.reset();  // what the last try said was of another variant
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
    std::vector<std::string> ids;
    for (const auto* x : o.nodes) ids.push_back(x->id);
    wrapped(has(ids, n.id) ? text_of(*o.base) : o.base->name + ": " + base::join(ids, ", "), theme::col(theme::kTextMuted));
  }
  // What has to be installed for the code that would come, of the block and of what it brings; and what the licences of it ask.
  std::vector<std::string> needs, asks;
  for (const auto* x : shop::with_taken(*seen_, n)) {
    const auto variant = variant_to_show(*x, language, bases_);
    if (auto it = shop::needs_of(*x, variant); !it.empty() && !has(needs, it)) needs.push_back(std::move(it));
    for (const auto& l : x->libs) {
      if (l.variant != variant || l.licence.empty()) continue;
      const auto of = shop::sharing(l.licence);
      if (of == shop::Sharing::Free) continue;
      asks.push_back(say(of == shop::Sharing::Whole ? "{} has the licence {}: your program has to be given away under it too"
                         : of == shop::Sharing::Files ? "{} has the licence {}: what you change in it has to be given away under it" : "{} has the licence {}: nobody here knows what it asks, read it first", l.name, l.licence));
    }
  }
  if (!needs.empty()) wrapped(say("Needs {}", base::join(needs, ", ")), theme::col(theme::kOrange));
  for (const auto& a : asks) wrapped(a, theme::col(theme::kOrange));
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
    s_.show_side(SideView::Changes);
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
  look_button(m, n);
  if (there) wrapped(tr("Only code that nobody has changed since it was taken is replaced"), theme::col(theme::kTextMuted));
  else wrapped((level(m).empty() ? std::string(tr("It comes to the top level.")) : say("It comes into the group {}.", level(m))) + " " + tr("Or drag it from the list to its place on the schema."), theme::col(theme::kTextMuted));
  if (none) wrapped(tr("No code in the language of the project: its card comes with the cases, the agents write it"), theme::col(theme::kTextMuted));
  else if (!ours) wrapped(say("The project has no {}", language_name(language)), theme::col(theme::kOrange));
  took(m, n.id);
}

std::string Library::level(const Model& m) const { return m.snap->block(s_.req.scope) != nullptr ? s_.req.scope : std::string(); }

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
  block(n);
  if (!n.modes.empty()) {
    heading(tr("Modes"));
    for (const auto& mode : n.modes) wrapped(mode.id + ": " + own_words(mode.text, mode.ru), theme::col(theme::kText));
  }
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

// As it stands on the schema, and as the one somebody describes: its functions on the left edge, below them what it guarantees.
void Library::block(const shop::Node& n) {
  const float fs = ImGui::GetFontSize(), head = std::round(fs * 2.2f), gap = std::round(fs * 0.4f), edge = std::round(fs * 0.3f);
  ImGui::Dummy(ImVec2(0, gap));
  const ImVec2 at = ImGui::GetCursorScreenPos(), a(at.x + edge, at.y);  // the squares stand out
  const float width = std::max(fs * 8, std::min(ImGui::GetContentRegionAvail().x - edge * 2, fs * kWidestCard));
  const float left = std::round(fs * 0.9f), after_shield = std::round(fs * 2.1f), mark = std::round(fs * 2);
  const auto tall = [&](const std::string& text, float room) { return ImGui::CalcTextSize(text.c_str(), nullptr, false, room).y + std::round(fs * 1.1f); };
  const float room = width - left * 2, room_of_gives = width - after_shield - mark;
  const std::string made = made_with_.empty() ? std::string() : say("made with {}", made_with_);
  float height = head + gap * 3 + (made.empty() ? 0 : tall(made, room));
  for (const auto& f : functions_) height += tall(f, room);
  for (std::size_t i = 0; i < n.block->gives.size(); ++i) height += tall(guarantee_of(n, i), room_of_gives);
  block_ground(a, ImVec2(a.x + width, a.y + height), head, with_icon(node_icon(n), n.id), topic_color(n.group));

  auto* dl = ImGui::GetWindowDrawList();
  float y = a.y + head + gap;
  const auto put = [&](const std::string& text, float from, float wide, ImVec4 color) {
    ImGui::SetCursorScreenPos(ImVec2(a.x + from, y + std::round(fs * 0.55f)));
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + wide);
    ImGui::PushStyleColor(ImGuiCol_Text, color);
    ImGui::TextUnformatted(text.c_str());
    ImGui::PopStyleColor();
    ImGui::PopTextWrapPos();
  };
  if (!made.empty()) {
    put(made, left, room, theme::col(theme::kTextMuted));
    y += tall(made, room);
  }
  for (const auto& f : functions_) {
    function_square(a.x, y + fs * 1.05f, theme::kPurple);
    put(f, left, room, theme::col(theme::kText));
    y += tall(f, room);
  }
  dl->AddLine(ImVec2(a.x + fs * 0.7f, y + gap * 0.5f), ImVec2(a.x + width - fs * 0.7f, y + gap * 0.5f), ImGui::GetColorU32(theme::col(theme::kBorder)));
  y += gap;
  // A click on a guarantee makes it a line of the block somebody needs.
  ImGui::PushID("gives");
  for (std::size_t i = 0; i < n.block->gives.size(); ++i) {
    const auto& g = n.block->gives[i];
    const auto text = guarantee_of(n, i);
    const float h = tall(text, room_of_gives);
    const bool on = needed_.needs(g.ref());
    ImGui::SetCursorScreenPos(ImVec2(a.x + 2, y));
    ImGui::PushID(static_cast<int>(i));
    if (ImGui::InvisibleButton("need", ImVec2(width - 4, h), ImGuiButtonFlags_EnableNav)) needed_.need(g.ref(), !on);
    ImGui::PopID();
    ui::hand_on_hover();
    const bool hot = ImGui::IsItemHovered();
    const auto cases = std::ranges::count_if(n.block->proofs, [&](const auto& p) { return p.ref() == g.ref(); });
    tooltip(say("cases: {}", cases) + "    " + g.claim.str() + "\n" + tr("Tick what you need: it becomes a line of the block you need, and the library finds who has all of it."));
    ui::row_highlight(dl, ImGui::GetItemID(), ImVec2(a.x + 2, y), ImVec2(a.x + width - 2, y + h), hot, on);
    dl->AddText(ImVec2(a.x + fs * 0.6f, y + std::round(fs * 0.55f)), ImGui::GetColorU32(theme::col(theme::kTeal)), icon(Icon::Shield));
    if (on || hot) dl->AddText(ImVec2(a.x + width - std::round(fs * 1.5f), y + std::round(fs * 0.55f)), ImGui::GetColorU32(theme::col(on ? theme::kGreen : theme::kTextMuted)), icon(on ? Icon::Check : Icon::Plus));
    put(text, after_shield, room_of_gives, theme::col(theme::kText));
    y += h;
  }
  ImGui::PopID();
  ImGui::SetCursorScreenPos(ImVec2(at.x, a.y + height));
  ImGui::Dummy(ImVec2(width, gap));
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
