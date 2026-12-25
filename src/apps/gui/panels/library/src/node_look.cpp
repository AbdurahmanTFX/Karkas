#include "node_look.hpp"

#include <fmt/format.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <iterator>
#include <utility>

#include "kk/base/text.hpp"
#include "kk/gui/anim.hpp"
#include "kk/gui/block_look.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/theme_colors.hpp"
#include "kk/gui/widgets.hpp"
#include "kk/project/lang.hpp"

namespace kk::gui {

namespace {

using IconOf = std::pair<std::string_view, Icon>;
// Each topic has a color of the palette too, that of its place here.
constexpr std::array<IconOf, 7> kTopics = {{
    {"app", Icon::Windows}, {"data", Icon::Database}, {"game", Icon::Gamepad}, {"reliability", Icon::Shield}, {"web", Icon::Globe}, {"work", Icon::Clock}, {kKit, Icon::Layers},
}};
constexpr std::array<IconOf, 27> kIcons = {{
    {"cache", Icon::Bolt},          {"circuit_breaker", Icon::Shield}, {"event_bus", Icon::Wave},       {"feature_flags", Icon::Flag},   {"fixed_step", Icon::Clock},
    {"idempotency", Icon::Copy},    {"job_queue", Icon::Layers},       {"logger", Icon::Terminal},      {"login", Icon::User},           {"messages", Icon::Chat},
    {"migrations", Icon::ArrowUp},  {"object_pool", Icon::Refresh},    {"outbox", Icon::Send},          {"pager", Icon::Book},           {"passwords", Icon::Lock},
    {"permissions", Icon::Key},     {"rate_limiter", Icon::Gauge},     {"retry", Icon::Refresh},        {"router", Icon::Changes},       {"save_file", Icon::Import},
    {"scheduler", Icon::Clock},     {"search_index", Icon::Search},    {"sessions", Icon::Ticket},      {"settings", Icon::Sliders},     {"state_machine", Icon::Schema},
    {"undo", Icon::Undo},           {"validator", Icon::CheckCircle},
}};

}  // namespace

std::string topic_title(const std::string& group) {
  if (group == "app") return tr("The program");
  if (group == "data") return tr("Data");
  if (group == "game") return tr("Games");
  if (group == "reliability") return tr("Reliability");
  if (group == "web") return tr("Users and requests");
  if (group == "work") return tr("Work and events");
  if (group == kKit) return tr("Kits");
  return group.empty() ? tr("Others") : group;
}

ImVec4 topic_color(const std::string& group) { return palette_color(static_cast<std::size_t>(std::ranges::find(kTopics, group, &IconOf::first) - kTopics.begin())); }

Icon node_icon(const shop::Node& n) {
  if (const auto own = std::ranges::find(kIcons, n.id, &IconOf::first); own != kIcons.end() && n.online) return own->second;
  const auto topic = std::ranges::find(kTopics, n.group, &IconOf::first);
  return topic != kTopics.end() ? topic->second : Icon::Cube;
}

std::string language_name(const std::string& id) {
  const auto* l = project::language_by_id(id);
  return l != nullptr ? l->name : id;
}

const std::string& purpose_of(const shop::Node& n) { return lang() == Lang::Ru && !n.ru.empty() ? n.ru : n.purpose; }

const std::string& own_words(const std::string& text, const std::string& ru) { return lang() == Lang::Ru && !ru.empty() ? ru : text; }

std::string right_name(const std::string& kind) {
  if (kind == "net") return tr("the network");
  if (kind == "files") return tr("files");
  if (kind == "process") return tr("other programs");
  if (kind == "env") return tr("the environment");
  return kind;
}

std::string guarantee_of(const shop::Node& n, std::size_t i) {
  if (!n.block || i >= n.block->gives.size()) return {};
  if (lang() == Lang::Ru) {
    if (const auto ru = n.gives_ru.find(n.block->gives[i].id); ru != n.gives_ru.end()) return ru->second;
  }
  return i < n.block->invs.size() ? n.block->invs[i].text : n.block->gives[i].claim.str();
}

std::string guarantee_of(const shop::Catalogue& c, const std::string& ref) {
  const auto dot = ref.rfind(".G");
  const auto* n = dot == std::string::npos ? nullptr : c.find(ref.substr(0, dot));
  if (n == nullptr || !n->block) return {};
  const auto it = std::ranges::find(n->block->gives, ref, [](const auto& g) { return g.ref(); });
  return it == n->block->gives.end() ? std::string() : guarantee_of(*n, static_cast<std::size_t>(it - n->block->gives.begin()));
}

const std::string& text_of(const shop::Base& b) { return lang() == Lang::Ru && !b.ru.empty() ? b.ru : b.text; }

std::string named(const shop::Node& n, const std::string& base) {
  const auto* on = n.stands_on(base);
  return on == nullptr ? n.id : say("{} on {}", n.id, on->name);
}

std::string variant_name(const shop::Node& n, const std::string& language, const std::string& base) {
  const auto* on = n.stands_on(base);
  const std::string name = language.empty() ? "" : language_name(language);
  if (on == nullptr) return name;
  return name.empty() ? on->name : say("{} on {}", name, on->name);
}

Icon match_icon(shop::Match m) { return m == shop::Match::Yes ? Icon::Check : m == shop::Match::Near ? Icon::Near : Icon::Minus; }

ImVec4 match_color(shop::Match m) {
  return theme::col(m == shop::Match::Yes ? theme::kGreen : m == shop::Match::Near ? theme::kOrange : theme::kTextFaint);
}

namespace {

// Latin and Cyrillic letters; the others stay.
std::string lowered(std::string_view text) {
  std::string out = base::to_lower(text);
  for (std::size_t i = 0; i + 1 < out.size(); ++i) {
    const auto lead = static_cast<unsigned char>(out[i]), next = static_cast<unsigned char>(out[i + 1]);
    if (lead != 0xD0) continue;
    if (next >= 0x90 && next <= 0x9F) {  // А to П
      out[i + 1] = static_cast<char>(next + 0x20);
    } else if (next >= 0xA0 && next <= 0xAF) {  // Р to Я
      out[i] = static_cast<char>(0xD1);
      out[i + 1] = static_cast<char>(next - 0x20);
    } else if (next == 0x81) {  // Ё
      out[i] = static_cast<char>(0xD1);
      out[i + 1] = static_cast<char>(0x91);
    }
    ++i;
  }
  return out;
}

// What is chosen of many: a field that looks them up, under it those that fit. In the popup that is open; true when something was chosen.
bool search_choice(const char* any, std::string* value, const Options& options) {
  static std::string typed;  // only one such list is open at a time
  const float fs = ImGui::GetFontSize(), line = ImGui::GetTextLineHeightWithSpacing();
  float width = std::max(fs * 12, ImGui::CalcTextSize(any).x);
  for (const auto& [_, title] : options) width = std::max(width, ImGui::CalcTextSize(title.c_str()).x);
  width += fs * 3;  // the tick of the chosen one, the scroll bar
  if (ImGui::IsWindowAppearing()) {
    typed.clear();
    ImGui::SetKeyboardFocusHere();
  }
  ImGui::SetNextItemWidth(width);
  const bool enter = ImGui::InputTextWithHint("##find", with_icon(Icon::Search, tr("Search")).c_str(), &typed, ImGuiInputTextFlags_EnterReturnsTrue);
  const auto found = matching(options, typed);
  const bool all = base::trim(typed).empty();
  bool chosen = false;
  if (enter && !all && !found.empty()) {
    *value = found.front().first;
    chosen = true;
  }
  const auto rows = std::clamp<std::size_t>(found.size() + (all ? 1 : 0), 1, 12);
  ImGui::BeginChild("##options", ImVec2(width, line * static_cast<float>(rows) + fs * 0.5f));
  if (all && ImGui::MenuItem(any, nullptr, value->empty())) {
    value->clear();
    chosen = true;
  }
  for (const auto& [id, title] : found) {
    if (!ImGui::MenuItem((title + "###" + id).c_str(), nullptr, *value == id)) continue;
    *value = id;
    chosen = true;
  }
  if (found.empty()) ui::muted("%s", tr("Nothing found"));
  ImGui::EndChild();
  return chosen;
}

}  // namespace

Options matching(const Options& options, const std::string& typed) {
  const auto wanted = lowered(base::trim(typed));
  Options out;
  std::ranges::copy_if(options, std::back_inserter(out), [&](const auto& o) { return base::contains(lowered(o.second), wanted) || base::contains(lowered(o.first), wanted); });
  return out;
}

void choice(const char* id, const std::string& name, const char* any, std::string* value, const Options& options) {
  const auto it = std::ranges::find(options, *value, &std::pair<std::string, std::string>::first);
  const bool on = it != options.end();
  const float fs = ImGui::GetFontSize(), pad = std::round(fs * 0.55f), mark = std::round(fs * 1.1f);
  const std::string text = ui::ellipsize(on ? it->second : name, std::max(fs * 3, ImGui::GetContentRegionMax().x - pad * 2 - mark));
  const ImVec2 size(ImGui::CalcTextSize(text.c_str()).x + pad * 2 + mark, ImGui::GetFrameHeight());
  ui::same_line_if_fits(size.x, 6);
  const ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + size.x, a.y + size.y);
  if (ImGui::InvisibleButton(id, size, ImGuiButtonFlags_EnableNav)) ImGui::OpenPopup(id);
  const float hot = anim::on(ImGui::GetItemID(), ImGui::IsItemHovered() || ImGui::IsPopupOpen(id), 0.12f);
  ui::hand_on_hover();
  const ImU32 color = ImGui::GetColorU32(theme::col(on ? theme::kAccentSoft : theme::mix(theme::kTextMuted, theme::kText, hot)));
  auto* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(a, b, ImGui::GetColorU32(theme::col(on ? theme::kAccentSoft : theme::kLift, (on ? 0.13f : 0.03f) + 0.05f * hot)), 6.0f);
  dl->AddRect(a, b, ImGui::GetColorU32(theme::col(on ? theme::kAccentSoft : theme::kBorderStrong, on ? 0.45f : 0.8f)), 6.0f);
  dl->AddText(ImVec2(a.x + pad, a.y + (size.y - fs) * 0.5f), color, text.c_str());
  ui::chevron(dl, ImVec2(b.x - pad - mark * 0.25f, (a.y + b.y) * 0.5f), fs * 0.7f, 1.0f, color);
  ImGui::SetNextWindowPos(ImVec2(a.x, b.y + 4), ImGuiCond_Appearing);
  if (!ImGui::BeginPopup(id)) return;
  if (any != nullptr) {
    if (search_choice(any, value, options)) ImGui::CloseCurrentPopup();
  } else {
    for (const auto& [x, title] : options) {
      if (ImGui::MenuItem((title + "###" + x).c_str(), nullptr, *value == x)) *value = x;
    }
  }
  ImGui::EndPopup();
}

void tabs_over_text(const char* id, const std::vector<ui::TextTab>& tabs, int* chosen) {
  ImGui::SetCursorPosX(std::max(0.0f, ImGui::GetCursorPosX() - std::round(ImGui::GetFontSize() * 0.6f)));
  (void)ui::text_tabs(id, tabs, chosen);
}

void heading(const std::string& text) {
  ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() * 0.2f));
  ImGui::PushFont(theme::heading_font());
  ImGui::TextColored(theme::col(theme::kTextMuted), "%s", text.c_str());
  ImGui::PopFont();
}

float tag(ImDrawList* dl, ImVec2 at, const std::string& text, ImU32 color) {
  ImFont* f = theme::heading_font();
  const float fs = std::round(f->FontSize * ImGui::GetIO().FontGlobalScale * 0.95f);
  const ImVec2 b(at.x + f->CalcTextSizeA(fs, FLT_MAX, 0, text.c_str()).x + 10, at.y + fs + 4);
  dl->AddRectFilled(at, b, ImGui::GetColorU32(theme::col(color, 0.12f)), 4.0f);
  dl->AddText(f, fs, ImVec2(at.x + 5, at.y + 2), ImGui::GetColorU32(theme::col(color)), text.c_str());
  return b.x + 5;
}

void tile(ImDrawList* dl, ImVec2 at, float size, Icon ic, ImVec4 color) {
  const ImVec2 b(at.x + size, at.y + size);
  dl->AddRectFilled(at, b, ImGui::GetColorU32(with_alpha(color, theme::light() ? 0.16f : 0.20f)), size * 0.2f);
  ImFont* f = theme::icon_font_huge();
  const float fs = std::round(size * 0.54f);
  dl->AddText(f, fs, ImVec2(std::round(at.x + (size - fs) * 0.5f), std::round(at.y + (size - fs) * 0.5f)), ImGui::GetColorU32(color), icon(ic));
}

void wrapped(std::string_view text, ImVec4 color) {
  ImGui::PushTextWrapPos(0);
  ImGui::PushStyleColor(ImGuiCol_Text, color);
  ImGui::TextUnformatted(text.data(), text.data() + text.size());
  ImGui::PopStyleColor();
  ImGui::PopTextWrapPos();
}

void block_ground(ImVec2 a, ImVec2 b, float head, const std::string& name, ImVec4 tint) {
  const float fs = ImGui::GetFontSize();
  auto* dl = ImGui::GetWindowDrawList();
  const ImU32 color = ImGui::ColorConvertFloat4ToU32(tint);
  dl->AddRectFilled(ImVec2(a.x + 2, a.y + 4), ImVec2(b.x + 2, b.y + 4), theme::shade(60), 9.0f);
  dl->AddRectFilled(a, b, ImGui::GetColorU32(theme::col(theme::kCardBg)), 9.0f);
  dl->AddRectFilled(a, ImVec2(b.x, a.y + head), ImGui::GetColorU32(theme::col(theme::mix(theme::kCardBg, color, 0.26f))), 9.0f, ImDrawFlags_RoundCornersTop);
  dl->AddRect(a, b, ImGui::GetColorU32(theme::col(theme::mix(theme::kBorderStrong, color, 0.5f))), 9.0f, 0, 1.5f);
  dl->AddText(ImVec2(a.x + fs * 0.7f, a.y + (head - fs) * 0.5f), ImGui::GetColorU32(theme::col(theme::kText)), ui::ellipsize(name, b.x - a.x - fs * 1.4f).c_str());
}

void function_square(float edge, float middle, ImU32 color) {
  const float k = std::round(ImGui::GetFontSize() * 0.3f), y = std::round(middle);
  ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(edge - k, y - k), ImVec2(edge + k, y + k), ImGui::GetColorU32(theme::col(color)), 1.5f);
}

void tooltip(const std::string& text) {
  if (text.empty() || !ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal) || !ImGui::BeginTooltip()) return;
  ImGui::PushTextWrapPos(ImGui::GetFontSize() * 30);
  ImGui::TextUnformatted(text.c_str());
  ImGui::PopTextWrapPos();
  ImGui::EndTooltip();
}

}  // namespace kk::gui
