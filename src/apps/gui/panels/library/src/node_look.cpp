#include "node_look.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <utility>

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
  if (const auto own = std::ranges::find(kIcons, n.id, &IconOf::first); own != kIcons.end() && n.folder.empty()) return own->second;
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
  if (ImGui::MenuItem(any, nullptr, !on)) value->clear();
  ImGui::Separator();
  for (const auto& [x, title] : options) {
    if (ImGui::MenuItem((title + "###" + x).c_str(), nullptr, *value == x)) *value = x;
  }
  ImGui::EndPopup();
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

void tooltip(const std::string& text) {
  if (text.empty() || !ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal) || !ImGui::BeginTooltip()) return;
  ImGui::PushTextWrapPos(ImGui::GetFontSize() * 30);
  ImGui::TextUnformatted(text.c_str());
  ImGui::PopTextWrapPos();
  ImGui::EndTooltip();
}

}  // namespace kk::gui
