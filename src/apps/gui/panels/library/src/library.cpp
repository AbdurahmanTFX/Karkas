#include "library.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <utility>

#include "kk/analysis/snapshot.hpp"
#include "kk/base/text.hpp"
#include "kk/gui/anim.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/gui/library_panel.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/theme_colors.hpp"
#include "kk/gui/widgets.hpp"
#include "node_look.hpp"

namespace kk::gui {

namespace {

// What the code of a found block has to stand on for the description, its lines before its words: "" = nothing.
std::string base_for(const shop::Hit* hit, const agents::Advice* advice) {
  if (advice != nullptr) return advice->base;
  if (hit == nullptr) return {};
  const auto it = std::ranges::find_if(hit->gives, [](const shop::Row& r) { return !r.base.empty(); });
  return it == hit->gives.end() ? hit->base : it->base;
}

}  // namespace

LibraryPanel::LibraryPanel(State& s, LibraryAccount& account, std::function<std::string()> ai_lacks, std::filesystem::path cli)
    : library_(std::make_unique<Library>(s, account, std::move(ai_lacks), std::move(cli))) {}
LibraryPanel::~LibraryPanel() = default;
void LibraryPanel::draw_list(const Model& m, bool update_here) { library_->draw_list(m, update_here); }
void LibraryPanel::draw_page(const Model& m) { library_->draw_page(m); }
void LibraryPanel::take_dropped(const Model& m) { library_->take_dropped(m); }
void LibraryPanel::draw_update() { library_->draw_update(); }

Library::Library(State& s, LibraryAccount& account, std::function<std::string()> ai_lacks, std::filesystem::path cli)
    : s_(s), account_(account), ai_lacks_(std::move(ai_lacks)), update_(s.root, cli, s.wake), errand_(s.root, std::move(cli), s.wake) {}

void Library::look_up(const Model& m) {
  const bool other = seen_ != m.shop.nodes;
  auto now = needed_.wanted();
  if (!other && now == wanted_) return;
  seen_ = m.shop.nodes;
  if (other) {
    functions_of_ = {};
    lacks_ = {};
  }
  wanted_ = std::move(now);
  hits_ = shop::match(*seen_, wanted_);
  together_ = shop::together(*seen_, wanted_);
  if (!other) return;
  if (seen_->find(chosen_) == nullptr) chosen_.clear();
}

std::vector<const agents::Advice*> Library::advised() const {
  std::vector<const agents::Advice*> out;
  if (!answer_) return out;
  for (const auto& x : answer_->given.blocks) {
    if (seen_->find(x.node) != nullptr) out.push_back(&x);
  }
  return out;
}

void Library::ask() {
  if (!wanted_.described()) return;
  open("");
  if (s_.tool) return hand_over();  // no model of Karkas: the user's AI has the library as its tool (docs/adr/0128)
  if (errand_.state().running && asked_ == wanted_) return;  // it is at it
  no_ai_ = ai_lacks_();
  if (!no_ai_.empty()) return;
  asked_ = wanted_;
  answer_.reset();
  errand_.start(ask_args(wanted_, lang() == Lang::Ru));
}

void Library::hear() {
  const auto now = errand_.state();
  if (now.running || now.count == heard_) return;
  heard_ = now.count;
  if (now.stopped) return;
  answer_ = now.error.empty() ? answer_from(now.answer) : Answer{.given = {}, .error = now.error};
  if (advised().size() < answer_->given.blocks.size()) s_.worker.reload_config();  // one may have come from the internet meanwhile (docs/adr/0118)
}

void Library::open(const std::string& node, const std::string& base) {
  chosen_ = node;
  s_.open_library();
  there_of_ = {};
  wished_ = base;
  if (node.empty()) return;
  bases_.clear();
  for (const auto& b : {base, needed_.filter.base}) {
    if (!b.empty() && bases_.empty()) bases_ = {b};
  }
}

bool Library::ready(const Model& m) {
  if (!m.shop.nodes) {
    wrapped(tr("Reading the library…"), theme::col(theme::kTextMuted));
    return false;
  }
  look_up(m);
  bring_first();
  hear();
  if (std::exchange(packed_, m.packed.count) != m.packed.count && m.packed.error.empty() && seen_->find(m.packed.node) != nullptr) open(m.packed.node);
  return true;
}

void Library::draw_page(const Model& m) {
  const float pad = std::round(ImGui::GetFontSize() * 0.8f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(pad, pad));
  // Each page keeps its own place.
  ImGui::BeginChild(("page_" + chosen_).c_str(), ImVec2(0, 0), ImGuiChildFlags_AlwaysUseWindowPadding);
  ImGui::PopStyleVar();
  if (closed()) way_in();
  else if (ready(m)) page(m);
  ImGui::EndChild();
}

void Library::as_it_is_there(const Model& m) {
  const auto* n = seen_->find(chosen_);
  const auto now = std::pair(chosen_, n == nullptr ? std::nullopt : as_taken(m.shop, *n, shop::with_taken(*seen_, *n)));
  if (std::exchange(there_of_, now) == now) return;
  language_there_ = now.second ? now.second->language : "";
  if (now.second) bases_ = now.second->bases;
  began_ = chosen(m);
  if (const auto base = std::exchange(wished_, ""); n != nullptr && !base.empty()) bases_ = with_base(*n, std::move(bases_), base);
}

std::pair<std::string, std::vector<std::string>> Library::chosen(const Model& m) const {
  auto bases = bases_;
  std::ranges::sort(bases);
  return {chosen_.empty() ? "" : language_of(m, {chosen_}), std::move(bases)};
}

void Library::page(const Model& m) {
  as_it_is_there(m);
  if (const auto* n = seen_->find(chosen_); n != nullptr) node_page(m, *n);
  else needed_page(m);
}

// --- the list, in the side bar --------------------------------------------------------------------------------

void Library::draw_list(const Model& m, bool update_here) {
  if (closed()) return way_in();
  if (!ready(m)) return;
  search(update_here);
  ImGui::Dummy(ImVec2(0, 2));
  shelves();
  filters(m);
  news(m);
  ImGui::Dummy(ImVec2(0, 2));
  ImGui::BeginChild("library_list", ImVec2(0, 0));
  list(m);
  ImGui::EndChild();
}

// What the block must do, in a few words; Enter gives it to the AI together with the rest of the description.
void Library::search(bool update_here) {
  const float fs = ImGui::GetFontSize();
  const float w = ImGui::GetContentRegionAvail().x - (update_here ? ui::icon_button_width(Icon::Refresh, nullptr) + std::round(fs * 0.3f) : 0);
  const ImVec2 a = ImGui::GetCursorScreenPos();
  const float edge = std::round(fs * 0.3f);
  const float d = std::round(fs * 1.8f);  // the round button
  const float before = std::round(fs * 1.9f);
  const float field = std::max(w - before - d - edge * 2, 1.0f);
  const char* hint = tr("What the block must do");
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(std::round(fs * 0.2f), std::round(fs * 0.65f)));
  const float h = std::max(words_.height(field, 4, hint), d + edge * 2);
  const ImVec2 b(a.x + w, a.y + h);
  auto* dl = ImGui::GetWindowDrawList();
  const float on = anim::on(ImGui::GetID("words_on"), words_.active(), 0.18f);
  ui::glow(dl, a, b, 9.0f, theme::kAccentSoft, on * 0.5f, 7.0f);
  dl->AddRectFilled(a, b, ImGui::GetColorU32(theme::col(theme::kInputBg)), 9.0f);
  dl->AddRect(a, b, ImGui::GetColorU32(theme::col(theme::mix(theme::kBorderStrong, theme::kAccentSoft, on))), 9.0f);
  dl->AddText(ImVec2(a.x + std::round(fs * 0.6f), a.y + std::round(fs * 0.65f)), ImGui::GetColorU32(theme::col(theme::mix(theme::kTextMuted, theme::kAccentSoft, on))), icon(Icon::Search));
  ImGui::SetCursorScreenPos(ImVec2(a.x + before, a.y));
  if (std::exchange(s_.ask.library_box, false)) ImGui::SetKeyboardFocusHere();
  const bool enter = words_.draw("##words", field, 4, hint);
  ImGui::PopStyleVar();
  needed_.words = words_.text();
  const bool runs = errand_.state().running;
  const bool can = runs || wanted_.described();
  ImGui::SetCursorScreenPos(ImVec2(b.x - d - edge, b.y - d - edge));
  ImGui::BeginDisabled(!can);
  const bool pressed = ui::round_button("ask", runs ? Icon::Stop : Icon::Sparkle, d, can ? theme::kAccent : 0, can ? IM_COL32_WHITE : theme::kTextFaint, runs ? tr("Stop") : tr("Find with AI (Enter)"));
  ImGui::EndDisabled();
  if (pressed && runs) errand_.stop();
  else if (pressed || enter) ask();
  if (update_here) {
    ImGui::SetCursorScreenPos(ImVec2(b.x + std::round(fs * 0.3f), a.y + std::round((d + edge * 2 - fs - 8.0f) / 2)));
    draw_update();
  }
  ImGui::SetCursorScreenPos(ImVec2(a.x, b.y));
  ImGui::Dummy(ImVec2(w, 0));
}

// What came of it says news().
void Library::draw_update() {
  if (closed()) return;
  const bool runs = update_.state().running;
  const auto what = ui::tip(runs ? tr("Stop") : tr("Update"), tr("Brings new blocks and newer versions from the internet; the code of the project stays as it is"));
  if (!ui::icon_button("update", runs ? Icon::Stop : Icon::Refresh, what.c_str())) return;
  if (runs) update_.stop();
  else update_.start({"shop", "update", "--json"});
}

void Library::bring_first() {
  if (brought_first_ || !account_.offered() || std::ranges::any_of(seen_->nodes, &shop::Node::online)) return;
  brought_first_ = true;
  update_.start({"shop", "update", "--json"});
}

void Library::nothing_there() {
  if (update_.state().running) return;  // news() says so
  ImGui::Spacing();
  wrapped(account_.offered() ? tr("No blocks lie on this computer yet: the arrows above bring them from the library.")
                             : tr("The library in the internet is switched off ([shop] library of karkas.toml), and there are no blocks of your own yet."),
          theme::col(theme::kTextMuted));
}

bool Library::saved(const std::string& node) const { return std::ranges::contains(s_.settings.library_saved, node); }

void Library::save(const std::string& node, bool on) {
  auto& all = s_.settings.library_saved;
  std::erase(all, node);
  if (on) all.insert(all.begin(), node);
  s_.settings_changed();
}

void Library::way_in() {
  const auto& now = account_.now();
  const ImVec2 wide(std::min(ImGui::GetContentRegionAvail().x, ImGui::GetFontSize() * 22), 0);
  ImGui::PushID("account");
  ImGui::PushFont(theme::title_font());
  wrapped(tr("Sign in to open the library"), theme::col(theme::kText));
  ImGui::PopFont();
  wrapped(tr("With your GitHub or Google account, on the page of the library. After that the blocks on this computer need no internet."), theme::col(theme::kTextMuted));
  ImGui::Dummy(ImVec2(0, 4));
  if (now.signs_in) {
    if (now.code.empty()) {
      wrapped(tr("Asking the library…"), theme::col(theme::kTextMuted));
    } else {
      wrapped(tr("Say yes on the page in the browser. It has to show this code:"), theme::col(theme::kTextMuted));
      ImGui::PushFont(theme::title_font());
      ImGui::TextUnformatted(now.code.c_str());
      ImGui::PopFont();
      if (ImGui::Button(tr("Open the page again"))) account_.open_page();
      ui::same_line_if_fits(ui::button_width(tr("Cancel")));
    }
    if (ImGui::Button(tr("Cancel"))) account_.stop();
  } else {
    if (ImGui::Button(with_icon(Icon::User, tr("Sign in")).c_str(), wide)) account_.sign_in();
    if (!now.error.empty()) wrapped(now.error, theme::col(theme::kOrange));
  }
  ImGui::PopID();
}

void Library::shelves() {
  const auto count = s_.settings.library_saved.size();
  tabs_over_text("shelves", {{.text = tr("All of them")}, {.text = tr("Saved"), .note = count == 0 ? "" : std::to_string(count)}}, &shelf_);
  only_saved_ = shelf_ == 1;
  ImGui::Dummy(ImVec2(0, 2));
}

void Library::filters(const Model& m) {
  std::map<std::string, std::string> topics, languages, bases;
  for (const auto& n : seen_->nodes) {
    topics.emplace(n.group, topic_title(n.group));
    for (const auto& l : n.languages()) languages.emplace(l, language_name(l));
    for (const auto& b : n.bases) bases.emplace(b.id, b.name);
  }
  auto& f = needed_.filter;
  const auto language = f.language;
  ImGui::SetCursorPosX(ImGui::GetCursorPosX() - 6);  // each one stands so far behind the one before it
  ImGui::Dummy(ImVec2(0, 0));
  choice("topic", tr("Topic"), tr("Any topic"), &f.group, Options(topics.begin(), topics.end()));
  choice("language", tr("Language"), tr("Any language"), &f.language, Options(languages.begin(), languages.end()));
  if (f.language != language) language_.clear();
  if (!bases.empty()) choice("base", tr("Base"), tr("Any base"), &f.base, Options(bases.begin(), bases.end()));
  if (m.shop.taken.empty()) only_taken_ = false;
  if (m.shop.taken.empty()) return;
  ui::same_line_if_fits(ui::icon_button_width(Icon::Check, tr("In the project")), 6);
  if (ui::icon_button("only_taken", Icon::Check, tr("Only the blocks the project has"), only_taken_, tr("In the project"))) only_taken_ = !only_taken_;
}

// Whether the last update is done, what it could not bring, and what the library says of the blocks the project took (docs/adr/0105).
void Library::news(const Model& m) {
  if (const auto now = update_.state(); !now.running && now.count != updated_) {
    updated_ = now.count;
    brought_.reset();
    not_updated_ = now.error;
    if (!now.stopped && now.error.empty()) {
      brought_ = shop::updated_from(now.answer);
      s_.worker.reload_config();  // the blocks are read anew
    }
  }
  const auto muted = theme::col(theme::kTextMuted), orange = theme::col(theme::kOrange);
  if (update_.state().running) wrapped(tr("Updating…"), muted);
  if (!not_updated_.empty()) wrapped(not_updated_, orange);
  if (brought_) {
    if (brought_->problems.empty() && !update_.state().running) wrapped(tr("Updated"), muted);
    for (const auto& p : brought_->problems) wrapped(say("Not brought: {}", p), orange);
  }
  for (const auto& n : m.shop.news) {
    if (!n.withdrawn.empty()) wrapped(say("{}: version {} of {} was withdrawn: {}", n.block, n.version, n.node, n.withdrawn), orange);
    if (n.newer != 0) wrapped(say("{}: the library has version {} of {}, the project has version {}", n.block, n.newer, n.node, n.version), orange);
  }
  if (s_.only_looks()) return;
  ImGui::BeginDisabled(busy(m));
  if (std::ranges::any_of(m.shop.news, [](const auto& n) { return n.newer != 0; })) {
    if (ImGui::Button(with_icon(Icon::Refresh, tr("Renew in the project")).c_str())) take({}, {.renew = true}, m);
    tooltip(tr("Proposes a change with the newest versions. Code that was changed in the project stays as it is"));
  }
  if (!m.shop.idle.empty()) {
    wrapped(say("Nothing needs these any more, they came with other blocks: {}", base::join(m.shop.idle, ", ")), muted);
    if (ImGui::Button(with_icon(Icon::Trash, tr("Take them out")).c_str())) {
      s_.worker.tidy_library();
      waiting_ = m.took.count + 1;
      took_on_ = chosen_;
    }
  }
  ImGui::EndDisabled();
}

void Library::list(const Model& m) {
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, 2));
  if (!only_saved_) needed_row();
  const auto passes = [&](const shop::Node& n) { return (!only_taken_ || m.shop.taken.contains(n.id)) && (!only_saved_ || saved(n.id)); };
  const auto named = !only_saved_ && asked_ == wanted_ ? advised() : std::vector<const agents::Advice*>();
  if (!named.empty()) {
    heading(tr("AI suggests"));
    for (const auto* x : named) {
      const auto hit = std::ranges::find(hits_, x->node, [](const auto& h) -> const auto& { return h.node->id; });
      row(m, *seen_->find(x->node), hit == hits_.end() ? nullptr : &*hit, x);
    }
  }
  bool any = !named.empty();
  if (wanted_.described()) {
    bool headed = named.empty();
    for (const auto& h : hits_) {
      if (!passes(*h.node) || (!named.empty() && answer_->about(h.node->id) != nullptr)) continue;
      if (!std::exchange(headed, true)) heading(tr("Found by the description"));
      row(m, *h.node, &h, nullptr);
      any = true;
    }
  } else if (only_saved_) {
    for (const auto& id : std::vector(s_.settings.library_saved)) {  // a row may take itself out of it
      const auto hit = std::ranges::find(hits_, id, [](const auto& h) -> const auto& { return h.node->id; });
      if (seen_->find(id) == nullptr) gone_row(id);
      else if (hit != hits_.end() && passes(*hit->node)) row(m, *hit->node, nullptr, nullptr);
      else continue;
      any = true;
    }
  } else {
    std::map<std::string, std::vector<const shop::Node*>> topics;
    for (const auto& h : hits_) {
      if (passes(*h.node)) topics[h.node->group].push_back(h.node);
    }
    const auto show = [&](const std::string& topic) {
      any = true;
      if (!ui::section(ui::counted(topic_title(topic).c_str(), topics[topic].size(), ("###library_" + topic).c_str()).c_str())) return;
      for (const auto* n : topics[topic]) row(m, *n, nullptr, nullptr);
    };
    for (const auto& [topic, _] : std::map(topics)) {
      if (topic != kKit) show(topic);
    }
    if (topics.contains(kKit)) show(kKit);
  }
  if (!any && s_.settings.library_saved.empty() && only_saved_) {
    ImGui::Spacing();
    wrapped(with_icon(Icon::Bookmark, tr("Nothing is saved yet. The bookmark on a block puts it here.")), theme::col(theme::kTextMuted));
  } else if (seen_->nodes.empty()) {
    nothing_there();
  } else if (!any) {
    ImGui::Spacing();
    wrapped(tr("Nothing here is about that. Other words may find it, and AI reads the meaning."), theme::col(theme::kTextMuted));
    if ((needed_.filter != shop::Filter{} || only_taken_) && ImGui::Button(tr("Drop the filters"))) {
      needed_.filter = {};
      only_taken_ = false;
    }
  }
  for (const auto& p : seen_->problems) wrapped(p, theme::col(theme::kOrange));
  ImGui::PopStyleVar();
}

bool Library::row_button(const char* id, float height, bool chosen) {
  const ImVec2 a = ImGui::GetCursorScreenPos();
  const float w = ImGui::GetContentRegionAvail().x;
  ImGui::SetNextItemAllowOverlap();  // the small buttons on it
  const bool pressed = ImGui::InvisibleButton(id, ImVec2(std::max(1.0f, w), height), ImGuiButtonFlags_EnableNav);
  ui::hand_on_hover();
  ui::row_highlight(ImGui::GetWindowDrawList(), ImGui::GetItemID(), a, ImVec2(a.x + w, a.y + height), ImGui::IsItemHovered(), chosen);
  return pressed;
}

void Library::needed_row() {
  const float fs = ImGui::GetFontSize(), h = std::round(fs * 3.3f), side = std::round(fs * 2.4f), pad = std::round(fs * 0.45f);
  const ImVec2 a = ImGui::GetCursorScreenPos();
  const float w = ImGui::GetContentRegionAvail().x;
  if (row_button("needed", h, chosen_.empty())) open("");
  auto* dl = ImGui::GetWindowDrawList();
  tile(dl, ImVec2(a.x + pad, a.y + (h - side) * 0.5f), side, Icon::Pencil, theme::col(theme::kAccentSoft));
  const float x = a.x + pad + side + fs * 0.7f, room = a.x + w - pad - x;
  const std::size_t functions = wanted_.functions.size(), gives = wanted_.gives.size();
  const std::string about = functions + gives == 0 ? std::string(tr("Describe it line by line")) : say("functions: {}, guarantees: {}", functions, gives);
  dl->AddText(ImVec2(x, a.y + h * 0.5f - fs - 1), ImGui::GetColorU32(theme::col(theme::kText)), ui::ellipsize(tr("The block you need"), room).c_str());
  dl->AddText(ImVec2(x, a.y + h * 0.5f + 2), ImGui::GetColorU32(theme::col(theme::kTextMuted)), ui::ellipsize(about, room).c_str());
}

// The bookmark at the lower right corner of a row: it is there on what is saved, and under the mouse; among the saved ones it is a bin.
void Library::mark(const std::string& node, ImVec2 a, ImVec2 b) {
  const bool on = saved(node);
  if (!on && !ImGui::IsMouseHoveringRect(a, b)) return;
  const Icon what = only_saved_ ? Icon::Trash : Icon::Bookmark;
  ImGui::SetCursorScreenPos(ImVec2(b.x - ui::icon_button_width(what, nullptr) - 2, b.y - ImGui::GetFrameHeight() - 1));
  if (ui::icon_button("mark", what, on ? tr("Remove from the saved ones") : tr("Save"), on && !only_saved_)) save(node, !on);
}

// A saved block the library has no more.
void Library::gone_row(const std::string& node) {
  const float h = std::round(ImGui::GetFontSize() * 3.3f), pad = std::round(ImGui::GetFontSize() * 0.45f);
  const ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + ImGui::GetContentRegionAvail().x, a.y + h);
  ImGui::PushID(node.c_str());
  ImGui::BeginGroup();
  ImGui::SetNextItemAllowOverlap();
  ImGui::InvisibleButton("gone", ImVec2(std::max(1.0f, b.x - a.x), h));
  auto* dl = ImGui::GetWindowDrawList();
  const float room = b.x - a.x - pad * 2;
  dl->AddText(ImVec2(a.x + pad, a.y + h * 0.5f - ImGui::GetFontSize() - 1), ImGui::GetColorU32(theme::col(theme::kTextMuted)), ui::ellipsize(node, room).c_str());
  dl->AddText(ImVec2(a.x + pad, a.y + h * 0.5f + 2), ImGui::GetColorU32(theme::col(theme::kOrange)),
              ui::ellipsize(tr("The library has it no more"), room - ui::icon_button_width(Icon::Trash, nullptr)).c_str());
  mark(node, a, b);
  ImGui::EndGroup();
  ImGui::PopID();
}

// As the extensions of an editor are listed: its picture, its name, what it is for, and what it is made of.
void Library::row(const Model& m, const shop::Node& n, const shop::Hit* hit, const agents::Advice* advice) {
  const float fs = ImGui::GetFontSize(), line = ImGui::GetTextLineHeight() + 3, pad = std::round(fs * 0.45f), side = std::round(fs * 2.4f);
  const float h = line * 3 + pad * 1.4f;
  const ImVec2 a = ImGui::GetCursorScreenPos();
  const float w = ImGui::GetContentRegionAvail().x;
  ImGui::PushID(n.id.c_str());
  ImGui::BeginGroup();
  if (row_button("node", h, chosen_ == n.id)) open(n.id, base_for(hit, advice));
  carry(m, n);
  tooltip(advice != nullptr ? advice->why : purpose_of(n));
  auto* dl = ImGui::GetWindowDrawList();
  tile(dl, ImVec2(a.x + pad, a.y + std::round((h - side) * 0.5f)), side, node_icon(n), topic_color(n.group));
  const float x = a.x + pad + side + std::round(fs * 0.7f), right = a.x + w - pad;
  float y = a.y + std::round(pad * 0.7f);
  // Beside the name: it is in the project already, or how much of the description it has.
  float end = right;
  const auto beside = [&](const std::string& text, ImU32 color) {
    end -= ImGui::CalcTextSize(text.c_str()).x;
    dl->AddText(ImVec2(end, y), ImGui::GetColorU32(theme::col(color)), text.c_str());
    end -= fs * 0.6f;
  };
  if (m.shop.taken.contains(n.id)) beside(icon(Icon::CheckCircle), theme::kGreen);
  if (hit != nullptr && hit->functions.size() + hit->gives.size() > 0) {
    const std::size_t asked = hit->functions.size() + hit->gives.size(), met = hit->met();
    beside(say("{} of {}", met, asked), met == asked ? theme::kGreen : met > 0 ? theme::kOrange : theme::kTextFaint);
  }
  if (advice != nullptr) beside(icon(Icon::Sparkle), theme::kAccentSoft);
  ImGui::PushFont(theme::md_font(true, false));
  dl->AddText(ImVec2(x, y), ImGui::GetColorU32(theme::col(theme::kText)), ui::ellipsize(n.id, end - x).c_str());
  ImGui::PopFont();
  y += line;
  dl->AddText(ImVec2(x, y), ImGui::GetColorU32(theme::col(theme::kTextMuted)), ui::ellipsize(purpose_of(n), right - x).c_str());
  y += line;
  // What it is made of: for a kit how many blocks it brings.
  float at = x;
  if (!n.block) {
    dl->AddText(ImVec2(at, y), ImGui::GetColorU32(theme::col(theme::kTextFaint)), say("blocks: {}", shop::with_taken(*seen_, n).size()).c_str());
  } else {
    for (const auto& l : languages_to_offer(m.shop, n.languages(), needed_.filter.language)) {
      const auto name = language_name(l);
      if (at + ImGui::CalcTextSize(name.c_str()).x > right) break;
      dl->AddText(ImVec2(at, y), ImGui::GetColorU32(theme::col(theme::kTextFaint)), name.c_str());
      at += ImGui::CalcTextSize(name.c_str()).x + fs * 0.7f;
    }
    for (const auto& b : n.bases) {
      if (at + ImGui::CalcTextSize(b.name.c_str()).x + 10 > right) break;
      at = tag(dl, ImVec2(at, y - 1), b.name, theme::kTeal);
    }
  }
  mark(n.id, a, ImVec2(a.x + w, a.y + h));
  ImGui::EndGroup();
  ImGui::PopID();
}

}  // namespace kk::gui
