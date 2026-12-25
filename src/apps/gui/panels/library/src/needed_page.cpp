// The block somebody needs, drawn as a block of the schema whose lines are typed (docs/adr/0103), and what a model says to it.
#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>
#include <utility>

#include "kk/base/text.hpp"
#include "kk/gui/anim.hpp"
#include "kk/gui/block_look.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/theme_colors.hpp"
#include "kk/gui/widgets.hpp"
#include "library.hpp"
#include "node_look.hpp"

namespace kk::gui {

namespace {

constexpr float kWidest = 46;  // of the page, in letters

struct Example {
  const char* id;
  std::string title, words;
  std::vector<std::string> functions, gives;
};
std::vector<Example> examples_of_use() {
  return {
      {"sign_in", tr("Sign in by password, guessing is slowed down"), tr("sign in"), {"sign_in(name, password)"}, {tr("the password is never stored as it is")}},
      {"queue", tr("A queue of work that survives a restart"), tr("queue of work"), {"add(job, urgency)", "take()", "done(job)"}, {tr("jobs survive a restart")}},
      {"pages", tr("Pages that are remembered for a minute"), "", {"put(key, value)", "get(key)"}, {tr("a page is gone when its time is over")}},
  };
}

// The description as a request to the chat.
std::string request_of(const shop::Wanted& w, const shop::Catalogue& c) {
  std::string out = tr("Write a block that the library does not have.");
  if (!w.words.empty()) out += "\n" + w.words;
  for (const auto& f : w.functions) out += "\n- " + say("function: {}", f);
  for (const auto& g : w.gives) {
    const auto text = guarantee_of(c, g);
    out += "\n- " + say("guarantee: {}", text.empty() ? g : text);
  }
  return out;
}

// Work goes on: an arc that turns.
void turning(float size) {
  const ImVec2 a = ImGui::GetCursorScreenPos();
  const ImVec2 c(a.x + size * 0.5f, a.y + size * 0.5f);
  auto* dl = ImGui::GetWindowDrawList();
  const auto from = static_cast<float>(std::fmod(anim::enabled() ? ImGui::GetTime() * 4.5 : 0.0, 2 * std::numbers::pi));
  dl->PathArcTo(c, size * 0.38f, from, from + std::numbers::pi_v<float> * 1.4f, 24);
  dl->PathStroke(ImGui::GetColorU32(theme::col(theme::kAccentSoft)), 0, std::max(1.5f, size * 0.12f));
  ImGui::Dummy(ImVec2(size, size));
  anim::keep_moving();
}

}  // namespace

void Library::needed_page(const Model& m) {
  const float fs = ImGui::GetFontSize();
  const float width = std::min(ImGui::GetContentRegionAvail().x, fs * kWidest);
  card(width);
  ImGui::Dummy(ImVec2(0, fs * 0.3f));
  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width);
  const bool runs = errand_.state().running;
  if (runs) {
    if (ImGui::Button(with_icon(Icon::Stop, tr("Stop")).c_str())) errand_.stop();
  } else {
    ImGui::BeginDisabled(!wanted_.described());
    if (ui::primary_button(with_icon(Icon::Sparkle, tr("Find with AI")))) ask();
    ImGui::EndDisabled();
  }
  if (wanted_.described()) {
    ImGui::SameLine();
    if (ui::icon_button("clear", Icon::Trash, tr("Forget the description"))) {
      needed_.clear();
      words_.set("");
      errand_.stop();
      answer_.reset();
      no_ai_.clear();
    }
  }
  if (!wanted_.described()) {
    wrapped(tr("Name what you know of it: a function, a guarantee, or a few words in the search. Each line is looked up at once, without AI."), theme::col(theme::kTextMuted));
    examples();
  }
  answer(m);
  combinations(m);
  ImGui::PopTextWrapPos();
}

// Looks like a block on the schema: a tinted head, a square for each function on its left edge.
void Library::card(float width) {
  const float fs = ImGui::GetFontSize(), head = std::round(fs * 2.2f), row = std::round(fs * 2.1f), gap = std::round(fs * 0.4f);
  const ImVec2 a = ImGui::GetCursorScreenPos();
  const float inner = width - fs * 1.6f;
  const std::string purpose = needed_.words.empty() ? std::string() : ui::ellipsize(base::replace_all(needed_.words, "\n", " "), inner);
  const float top = head + (purpose.empty() ? 0 : row * 0.9f);
  const auto functions = needed_.functions.size(), gives = needed_.gives.size();
  const ImVec2 b(a.x + width, a.y + top + gap * 3 + row * static_cast<float>(functions + gives));
  auto* dl = ImGui::GetWindowDrawList();
  const ImU32 tint = theme::kAccentSoft;
  dl->AddRectFilled(ImVec2(a.x + 2, a.y + 4), ImVec2(b.x + 2, b.y + 4), theme::shade(60), 9.0f);
  dl->AddRectFilled(a, b, ImGui::GetColorU32(theme::col(theme::kCardBg)), 9.0f);
  dl->AddRectFilled(a, ImVec2(b.x, a.y + head), ImGui::GetColorU32(theme::col(theme::mix(theme::kCardBg, tint, 0.26f))), 9.0f, ImDrawFlags_RoundCornersTop);
  dl->AddRect(a, b, ImGui::GetColorU32(theme::col(theme::mix(theme::kBorderStrong, tint, 0.5f))), 9.0f, 0, 1.5f);
  dl->AddText(ImVec2(a.x + fs * 0.7f, a.y + (head - fs) * 0.5f), ImGui::GetColorU32(theme::col(theme::kText)), with_icon(Icon::Cube, tr("The block you need")).c_str());
  if (!purpose.empty()) dl->AddText(ImVec2(a.x + fs * 0.7f, a.y + head + gap), ImGui::GetColorU32(theme::col(theme::kTextMuted)), purpose.c_str());
  typing_ = false;
  float y = a.y + top + gap;
  const auto rows = [&](std::vector<std::string>& lines, bool function) {
    ImGui::PushID(function ? "functions" : "gives");
    for (std::size_t i = 0; i < lines.size(); ++i) {
      ImGui::SetCursorScreenPos(ImVec2(a.x, y));
      line(lines, i, function, width);
      y += row;
    }
    ImGui::PopID();
  };
  rows(needed_.functions, true);
  dl->AddLine(ImVec2(a.x + fs * 0.7f, y + gap * 0.5f), ImVec2(b.x - fs * 0.7f, y + gap * 0.5f), ImGui::GetColorU32(theme::col(theme::kBorder)));
  y += gap;
  rows(needed_.gives, false);
  tidy(needed_.functions, typing_);
  tidy(needed_.gives, typing_);
  ImGui::SetCursorScreenPos(ImVec2(a.x, b.y));
  ImGui::Dummy(ImVec2(width, 0));
}

void Library::line(std::vector<std::string>& lines, std::size_t i, bool function, float width) {
  const float fs = ImGui::GetFontSize(), h = std::round(fs * 2.1f), side = std::min(fs * 13, width * 0.36f);
  const ImVec2 a = ImGui::GetCursorScreenPos();
  auto* dl = ImGui::GetWindowDrawList();
  const bool empty = base::trim(lines[i]).empty();
  if (function) {
    const float k = std::round(fs * 0.3f), y = std::round(a.y + h * 0.5f);
    dl->AddRectFilled(ImVec2(a.x - k, y - k), ImVec2(a.x + k, y + k), ImGui::GetColorU32(theme::col(empty ? theme::kTextFaint : theme::kPurple)), 1.5f);
  } else {
    dl->AddText(ImVec2(a.x + fs * 0.6f, a.y + (h - fs) * 0.5f), ImGui::GetColorU32(theme::col(empty ? theme::kTextFaint : theme::kTeal)), icon(Icon::Shield));
  }
  const float left = function ? fs * 0.5f : fs * 1.7f, room = width - left - side - fs * 0.5f;
  ImGui::PushID(static_cast<int>(i));
  if (const auto text = function ? std::string() : guarantee_of(*seen_, lines[i]); !text.empty()) {  // ticked on the page of its block
    ImGui::SetCursorScreenPos(ImVec2(a.x + left, a.y + (h - ImGui::GetFrameHeight()) * 0.5f));
    if (ui::icon_button("drop", Icon::Close, tr("Not needed"))) lines[i].clear();
    ImGui::SameLine(0, 4);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(ui::ellipsize(text, room - ImGui::GetFrameHeight() - 4).c_str());
    tooltip(text);
  } else {
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, theme::col(theme::kLift, 0.04f));
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, theme::col(theme::kLift, 0.06f));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(std::round(fs * 0.4f), std::round((h - fs) * 0.5f) - 1));
    ImGui::SetCursorScreenPos(ImVec2(a.x + left, a.y + 1));
    ImGui::SetNextItemWidth(room);
    if (next_line_ == std::pair(function, i)) {
      ImGui::SetKeyboardFocusHere();
      next_line_.reset();
    }
    const char* hint = function ? (i > 0 ? tr("another function") : tr("Function: put(key, value) -> bool")) : i > 0 ? tr("another guarantee") : tr("Guarantee: survives a restart");
    if (ImGui::InputTextWithHint("##line", hint, &lines[i], ImGuiInputTextFlags_EnterReturnsTrue) && !empty) next_line_ = std::pair(function, i + 1);
    typing_ = typing_ || ImGui::IsItemActive();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(3);
  }
  if (!empty) {
    ImGui::SetCursorScreenPos(ImVec2(a.x + width - side, a.y));
    has_it(static_cast<std::size_t>(std::count_if(lines.begin(), lines.begin() + static_cast<std::ptrdiff_t>(i), [](const auto& x) { return !base::trim(x).empty(); })), function, side - fs * 0.6f);
  }
  ImGui::PopID();
}

void Library::has_it(std::size_t i, bool function, float width) {
  const shop::Row* best = nullptr;
  for (const auto& h : hits_) {
    const auto& rows = function ? h.functions : h.gives;
    if (i >= rows.size()) return;  // typed in this frame: it is looked up in the next one
    if (rows[i].match == shop::Match::No || (best != nullptr && rows[i].match != shop::Match::Yes)) continue;
    best = &rows[i];
    if (best->match == shop::Match::Yes) break;
  }
  const float fs = ImGui::GetFontSize(), h = std::round(fs * 2.1f);
  const auto match = best == nullptr ? shop::Match::No : best->match;
  const std::string text = best == nullptr ? std::string(tr("in no block")) : named(*seen_->find(best->node), best->base);
  const std::string shown = with_icon(match_icon(match), ui::ellipsize(text, width - fs * 1.7f));
  const ImVec2 a = ImGui::GetCursorScreenPos();
  const float w = ImGui::CalcTextSize(shown.c_str()).x;
  ImGui::SetCursorScreenPos(ImVec2(a.x + width - w, a.y));
  if (ImGui::InvisibleButton("who", ImVec2(w, h), ImGuiButtonFlags_EnableNav) && best != nullptr) open(best->node, best->base);
  if (best != nullptr) ui::hand_on_hover();
  ImGui::GetWindowDrawList()->AddText(ImVec2(a.x + width - w, a.y + (h - fs) * 0.5f), ImGui::GetColorU32(match_color(match)), shown.c_str());
  tooltip(match == shop::Match::Yes ? say("{} has it", text) : match == shop::Match::Near ? say("{} has something like it", text) : tr("No block of the library has this line. AI may read it in another way."));
}

void Library::examples() {
  heading(tr("For example"));
  for (const auto& x : examples_of_use()) {
    if (!ui::icon_button(x.id, Icon::Sketch, nullptr, false, x.title.c_str())) continue;
    needed_.clear();
    needed_.words = x.words;
    words_.set(needed_.words);
    needed_.functions = x.functions;
    needed_.gives = x.gives;
  }
}

void Library::answer(const Model& m) {
  const float fs = ImGui::GetFontSize();
  const auto now = errand_.state();
  if (now.running) {
    ImGui::Spacing();
    turning(fs * 1.3f);
    ImGui::SameLine(0, fs * 0.5f);
    ImGui::TextUnformatted(say("AI reads the library, {:.0f} s", now.seconds).c_str());
    if (!now.progress.empty()) wrapped(now.progress, theme::col(theme::kTextFaint));
    return;
  }
  if (!no_ai_.empty() && !(no_ai_ = ai_lacks_()).empty()) {
    ImGui::Spacing();
    wrapped(no_ai_, theme::col(theme::kOrange));
    wrapped(tr("Each line is looked up without AI too, but only AI reads the meaning."), theme::col(theme::kTextMuted));
    if (ImGui::Button(with_icon(Icon::Chip, tr("Connect an AI")).c_str())) s_.open_settings(true, SettingsPage::AiConnect);
    return;
  }
  if (!answer_) return;
  if (!answer_->error.empty()) {
    ImGui::Spacing();
    wrapped(answer_->error, theme::col(theme::kRed));
    return;
  }
  heading(answer_->given.blocks.empty() ? tr("The library has no such block") : tr("AI suggests"));
  if (asked_ != wanted_) wrapped(tr("This is the answer to the description as it was before."), theme::col(theme::kTextFaint));
  for (const auto& x : answer_->given.blocks) {
    const auto& n = *seen_->find(x.node);
    const float side = std::round(fs * 2.4f), left = side + std::round(fs * 0.8f), pad = std::round(fs * 0.4f);
    const float width = std::min(ImGui::GetContentRegionAvail().x, fs * kWidest), room = width - left - pad * 2;
    const std::string lacks = x.lacks.empty() ? std::string() : say("Lacks: {}", x.lacks);
    const auto tall = [&](const std::string& text) { return text.empty() ? 0.0f : ImGui::CalcTextSize(text.c_str(), nullptr, false, room).y + 3; };
    const float h = std::max(side, fs + 5 + tall(x.why) + tall(lacks)) + pad * 2;
    const ImVec2 a = ImGui::GetCursorScreenPos();
    ImGui::PushID(x.node.c_str());
    if (ImGui::InvisibleButton("advice", ImVec2(width, h), ImGuiButtonFlags_EnableNav)) open(x.node, x.base);
    ui::hand_on_hover();
    auto* dl = ImGui::GetWindowDrawList();
    ui::row_highlight(dl, ImGui::GetItemID(), a, ImVec2(a.x + width, a.y + h), ImGui::IsItemHovered(), false);
    ImGui::PopID();
    tile(dl, ImVec2(a.x + pad, a.y + pad), side, node_icon(n), topic_color(n.group));
    float y = a.y + pad;
    dl->AddText(ImVec2(a.x + pad + left, y), ImGui::GetColorU32(theme::col(theme::kText)), named(n, x.base).c_str());
    y += fs + 5;
    for (const auto& [text, color] : {std::pair(x.why, theme::kTextMuted), std::pair(lacks, theme::kOrange)}) {
      if (text.empty()) continue;
      dl->AddText(ImGui::GetFont(), fs, ImVec2(a.x + pad + left, y), ImGui::GetColorU32(theme::col(color)), text.c_str(), nullptr, room);
      y += tall(text);
    }
  }
  if (const auto& g = answer_->given; !g.model.empty()) ui::muted("%s", (g.model + (g.cost > 0 ? fmt::format(", ${:.4f}", g.cost) : "")).c_str());
  if (answer_->given.missing.empty()) return;
  wrapped(answer_->given.missing, theme::col(theme::kTextMuted));
  if (ImGui::Button(with_icon(Icon::Chat, tr("Let the chat write it")).c_str())) {
    s_.ask.chat_text = request_of(asked_, *seen_);
    s_.ask_about({});
    if (m.snap->blocks.empty() && !s_.design) s_.ask.editor_tab = kSchemaTab;  // there the chat is the first tab
  }
}

// The smallest choices that give the guarantees of the description between them, when that takes more than one block.
void Library::combinations(const Model& m) {
  if (together_.options.empty() || together_.options.front().nodes.size() < 2) return;
  heading(tr("Together they give more"));
  for (std::size_t i = 0; i < together_.options.size(); ++i) {
    const auto& o = together_.options[i];
    ImGui::PushID(static_cast<int>(i));
    ImGui::BeginDisabled(!may_take(m));
    if (ImGui::Button(with_icon(Icon::Plus, tr("Take")).c_str())) take(o.nodes, how(m, o.nodes, needed_.filter.base.empty() ? std::vector<std::string>{} : std::vector{needed_.filter.base}), m);
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    std::vector<std::string> along;
    std::ranges::copy_if(o.blocks, std::back_inserter(along), [&](const auto& x) { return !std::ranges::contains(o.nodes, x); });
    wrapped(base::join(o.nodes, " + ") + (along.empty() ? "" : " (" + say("also: {}", base::join(along, ", ")) + ")"), theme::col(theme::kText));
    ImGui::PopID();
  }
  took(m, "");
}

}  // namespace kk::gui
