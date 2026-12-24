#include "kk/gui/theme.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <filesystem>
#include <span>
#include <utility>
#include <vector>

#include "kk/gui/anim.hpp"
#include "kk/gui/icons.hpp"

namespace kk::gui {
std::vector<std::span<const unsigned char>> ui_fonts();  // generated: assets/fonts (ADR 0071)
}

namespace kk::gui::theme {

namespace {
// Of the interface on a display of scale 1, and of the schema everywhere.
constexpr float kTextPx = 15.0f;
constexpr ImVec2 kItemSpacing(8, 6);

ImFont* g_ui = nullptr;
ImFont* g_heading = nullptr;
ImFont* g_title = nullptr;
ImFont* g_mono = nullptr;
ImFont* g_icons_big = nullptr;
ImFont* g_icons_huge = nullptr;
ImFont* g_display = nullptr;
ImFont* g_md[4] = {};  // Markdown: [bold + 2 * italic], [0] unused (the UI font)
ImFont* g_md_h[3] = {};  // Markdown headings of levels 1..3

std::string first_existing(const std::vector<std::string>& candidates) {
  for (const auto& c : candidates) {
    std::error_code ec;
    if (!c.empty() && std::filesystem::exists(c, ec)) return c;
  }
  return {};
}
}  // namespace

ImVec4 col(ImU32 c) { return ImGui::ColorConvertU32ToFloat4(c); }
ImVec4 col(ImU32 c, float alpha) {
  ImVec4 v = col(c);
  v.w = alpha;
  return v;
}
ImVec4 oklch(float lightness, float chroma, float hue, float alpha) {
  const float a = chroma * std::cos(hue * 3.14159265f / 180.0f), b = chroma * std::sin(hue * 3.14159265f / 180.0f);
  auto cube = [](float v) { return v * v * v; };
  const float l = cube(lightness + 0.3963377774f * a + 0.2158037573f * b);
  const float m = cube(lightness - 0.1055613458f * a - 0.0638541728f * b);
  const float s = cube(lightness - 0.0894841775f * a - 1.2914855480f * b);
  auto gamma = [](float v) {
    v = std::clamp(v, 0.0f, 1.0f);
    return v <= 0.0031308f ? 12.92f * v : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f;
  };
  return ImVec4(gamma(4.0767416621f * l - 3.3077115913f * m + 0.2309699292f * s), gamma(-1.2684380046f * l + 2.6097574011f * m - 0.3413193965f * s),
                gamma(-0.0041960863f * l - 0.7034186147f * m + 1.7076147010f * s), alpha);
}
ImVec4 accent(float alpha) {
  ImVec4 a = col(kAccent);
  a.w = alpha;
  return a;
}
ImU32 with_alpha(ImU32 c, float alpha) {
  ImVec4 v = col(c);
  v.w *= alpha;
  return ImGui::ColorConvertFloat4ToU32(v);
}
ImU32 mix(ImU32 a, ImU32 b, float t) {
  ImVec4 x = col(a), y = col(b);
  return ImGui::ColorConvertFloat4ToU32(ImVec4(x.x + (y.x - x.x) * t, x.y + (y.y - x.y) * t, x.z + (y.z - x.z) * t, x.w + (y.w - x.w) * t));
}

namespace {
void apply_colors();
}

void apply(float scale) {
  ImGuiStyle& s = ImGui::GetStyle();
  s = ImGuiStyle();
  ImGui::StyleColorsDark(&s);
  s.WindowPadding = ImVec2(12, 10);
  s.FramePadding = ImVec2(10, 5);
  s.CellPadding = ImVec2(8, 5);
  s.ItemSpacing = kItemSpacing;
  s.ItemInnerSpacing = ImVec2(6, 4);
  s.IndentSpacing = 16;
  s.ScrollbarSize = 10;
  s.GrabMinSize = 10;
  s.WindowBorderSize = 0;
  s.ChildBorderSize = 1;
  s.PopupBorderSize = 1;
  s.FrameBorderSize = 1;  // inputs and buttons with a hairline, as cards are
  s.TabBorderSize = 0;
  s.TabCloseButtonMinWidthUnselected = 72;  // no cross right beside the icon of a tab that shows nothing else
  s.TabBarBorderSize = 1;
  s.TabBarOverlineSize = 0;
  s.WindowRounding = 10;
  s.ChildRounding = 8;
  s.FrameRounding = 6;
  s.PopupRounding = 8;
  s.ScrollbarRounding = 8;
  s.GrabRounding = 6;
  s.TabRounding = 6;
  s.WindowTitleAlign = ImVec2(0.0f, 0.5f);
  s.SeparatorTextBorderSize = 1;
  s.DockingSeparatorSize = 1;
  s.WindowMenuButtonPosition = ImGuiDir_None;  // no collapse triangle on docked panels
  apply_colors();
  s.ScaleAllSizes(scale);
}

namespace {

const Palette* g_used = &kPalettes[0];
bool g_light = false;
Colors g_from = kPalettes[0].dark;
float g_way = 1.0f;  // 0..1 from g_from to the used palette
float g_day = 0.0f, g_day_from = 0.0f;  // 0 = dark, 1 = light
unsigned g_version = 1;

Colors between(const Colors& a, const Colors& b, float t) {
  using All = std::array<ImU32, sizeof(Colors) / sizeof(ImU32)>;
  auto x = std::bit_cast<All>(a);
  const auto y = std::bit_cast<All>(b);
  for (std::size_t i = 0; i < x.size(); ++i) x[i] = mix(x[i], y[i], t);
  return std::bit_cast<Colors>(x);
}

void show(const Colors& c) {
  g_colors = c;
  ++g_version;
  if (ImGui::GetCurrentContext() != nullptr) apply_colors();
}

void arrive() {
  g_day = g_light ? 1.0f : 0.0f;
  show(g_light ? g_used->light : g_used->dark);
}

void apply_colors() {
  ImVec4* c = ImGui::GetStyle().Colors;
  auto rgb = [](int r, int g, int b, float a = 1.0f) {
    return ImVec4(static_cast<float>(r) / 255.0f, static_cast<float>(g) / 255.0f, static_cast<float>(b) / 255.0f, a);
  };
  c[ImGuiCol_Text] = col(kText);
  c[ImGuiCol_TextDisabled] = col(kTextMuted);
  c[ImGuiCol_WindowBg] = col(kSideBg);
  c[ImGuiCol_ChildBg] = rgb(0, 0, 0, 0.0f);
  c[ImGuiCol_PopupBg] = col(kCardBg);
  c[ImGuiCol_Border] = col(kBorder);
  c[ImGuiCol_BorderShadow] = rgb(0, 0, 0, 0.0f);
  c[ImGuiCol_FrameBg] = col(kInputBg);
  c[ImGuiCol_FrameBgHovered] = col(mix(kInputBg, kCardBg, 0.4f));
  c[ImGuiCol_FrameBgActive] = col(mix(kInputBg, kCardBg, 0.6f));
  c[ImGuiCol_TitleBg] = col(kTitleBg);
  c[ImGuiCol_TitleBgActive] = col(kTitleBg);
  c[ImGuiCol_TitleBgCollapsed] = col(kTitleBg);
  c[ImGuiCol_MenuBarBg] = col(kMenuBg);
  c[ImGuiCol_ScrollbarBg] = rgb(0, 0, 0, 0.0f);
  c[ImGuiCol_ScrollbarGrab] = col(kBorderStrong, 0.6f);
  c[ImGuiCol_ScrollbarGrabHovered] = col(kBorderStrong);
  c[ImGuiCol_ScrollbarGrabActive] = col(kTextFaint);
  c[ImGuiCol_CheckMark] = col(kAccentSoft);
  c[ImGuiCol_SliderGrab] = col(kAccentSoft);
  c[ImGuiCol_SliderGrabActive] = col(kText);
  c[ImGuiCol_Button] = col(kCardHead);
  c[ImGuiCol_ButtonHovered] = col(mix(kCardHead, kBorderStrong, 0.45f));
  c[ImGuiCol_ButtonActive] = col(kSelected);
  c[ImGuiCol_Header] = col(kSelected);          // list selection
  c[ImGuiCol_HeaderHovered] = col(kHover);      // list hover
  c[ImGuiCol_HeaderActive] = col(mix(kSelected, kAccent, 0.3f));
  c[ImGuiCol_Separator] = col(kBorder);
  c[ImGuiCol_SeparatorHovered] = col(kAccentSoft, 0.7f);
  c[ImGuiCol_SeparatorActive] = col(kAccentSoft);
  c[ImGuiCol_ResizeGrip] = rgb(0, 0, 0, 0.0f);
  c[ImGuiCol_ResizeGripHovered] = col(kAccentSoft, 0.5f);
  c[ImGuiCol_ResizeGripActive] = col(kAccentSoft, 0.9f);
  c[ImGuiCol_Tab] = rgb(0, 0, 0, 0.0f);
  c[ImGuiCol_TabHovered] = col(kLift, 0.05f);
  c[ImGuiCol_TabSelected] = rgb(0, 0, 0, 0.0f);  // the line under it says which one is chosen
  c[ImGuiCol_TabSelectedOverline] = col(kAccentSoft);
  c[ImGuiCol_TabDimmed] = rgb(0, 0, 0, 0.0f);
  c[ImGuiCol_TabDimmedSelected] = rgb(0, 0, 0, 0.0f);
  c[ImGuiCol_TabDimmedSelectedOverline] = col(kBorderStrong);
  c[ImGuiCol_DockingPreview] = col(kAccentSoft, 0.35f);
  c[ImGuiCol_DockingEmptyBg] = col(kEditorBg);
  c[ImGuiCol_TableHeaderBg] = col(kTitleBg);
  c[ImGuiCol_TableBorderStrong] = col(kBorder);
  c[ImGuiCol_TableBorderLight] = col(kBorder, 0.7f);
  c[ImGuiCol_TableRowBg] = rgb(0, 0, 0, 0.0f);
  c[ImGuiCol_TableRowBgAlt] = col(kLift, 0.018f);
  c[ImGuiCol_TextSelectedBg] = col(kAccent, 0.45f);
  c[ImGuiCol_NavCursor] = col(kAccentSoft);
  c[ImGuiCol_ModalWindowDimBg] = rgb(10, 12, 16, g_light ? 0.28f : 0.5f);
  c[ImGuiCol_TextLink] = col(kAccentSoft);
  c[ImGuiCol_PlotHistogram] = col(kGreen);
}

}  // namespace

const Palette& used() { return *g_used; }
bool light() { return g_light; }
Colors colors_of(const Palette& p) { return between(p.dark, p.light, g_day); }
ImU32 shade(int alpha) { return IM_COL32(0, 0, 0, g_light ? alpha * 3 / 10 : alpha); }
unsigned version() { return g_version; }

void use(std::string_view key, bool light, bool glide) {
  const auto* at = std::ranges::find_if(kPalettes, [&](const Palette& p) { return key == p.key; });
  const Palette* next = at != kPalettes.end() ? at : &kPalettes[0];
  if (next == g_used && light == g_light && g_way >= 1.0f) return;
  g_used = next;
  g_light = light;
  g_from = g_colors;
  g_day_from = g_day;
  g_way = glide && anim::enabled() ? 0.0f : 1.0f;
  if (g_way >= 1.0f) arrive();
}

void begin_frame() {
  if (g_way >= 1.0f) return;
  g_way = std::min(1.0f, g_way + ImGui::GetIO().DeltaTime / 0.28f);
  if (g_way >= 1.0f) {
    arrive();
    return;
  }
  const float t = anim::ease_out(g_way);
  g_day = g_day_from + ((g_light ? 1.0f : 0.0f) - g_day_from) * t;
  show(between(g_from, g_light ? g_used->light : g_used->dark, t));
  anim::keep_moving();
}

void load_fonts(float scale, const std::string& configured_ui_font) {
  ImGuiIO& io = ImGui::GetIO();
  float size = kTextPx * scale;
  // Inter and JetBrains Mono, embedded (ADR 0071): regular, medium, semibold, mono.
  const auto embedded = ui_fonts();
  auto ui = first_existing({configured_ui_font});
  auto symbols = first_existing({"/usr/share/fonts/TTF/DejaVuSans.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"});
  const ImWchar* cyr = io.Fonts->GetGlyphRangesCyrillic();
  // Greek, punctuation, letterlike symbols, arrows, math operators (≤ ≥ ≠ ≈ ∞), technical
  // signs, shapes and dingbats come from DejaVu when the UI font lacks them (agents write them).
  static const ImWchar extra[] = {0x0370, 0x03FF, 0x2000, 0x206F, 0x2100, 0x214F, 0x2190, 0x21FF, 0x2200, 0x22FF, 0x2300, 0x23FF,
                                  0x2500, 0x25FF, 0x2600, 0x26FF, 0x2700, 0x27BF, 0x27F0, 0x27FF, 0x2900, 0x297F, 0};
  auto add = [&](const std::string& file, float px, const ImWchar* ranges, bool merge) -> ImFont* {
    if (file.empty()) return nullptr;
    ImFontConfig cfg;
    cfg.MergeMode = merge;
    cfg.OversampleH = 2;
    cfg.PixelSnapH = false;
    return io.Fonts->AddFontFromFileTTF(file.c_str(), px, &cfg, ranges);
  };
  // An embedded font (0 Inter Regular, 1 Medium, 2 SemiBold, 3 JetBrains Mono); the atlas never frees it.
  auto add_embedded = [&](std::size_t i, float px, const ImWchar* ranges, bool merge) -> ImFont* {
    if (i >= embedded.size()) return nullptr;
    ImFontConfig cfg;
    cfg.MergeMode = merge;
    cfg.OversampleH = 2;
    cfg.PixelSnapH = false;
    cfg.FontDataOwnedByAtlas = false;
    return io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(embedded[i].data()), static_cast<int>(embedded[i].size()), px, &cfg,
                                          ranges);
  };
  static const ImWchar ui_ranges[] = {0x0020, 0x024F, 0x0300, 0x036F, 0x0400, 0x052F, 0x2000, 0x206F, 0x20A0, 0x20CF, 0x2100, 0x214F,
                                      0x2190, 0x21FF, 0x2200, 0x22FF, 0};
  g_ui = ui.empty() ? add_embedded(0, size, ui_ranges, false) : add(ui, size, cyr, false);
  if (g_ui == nullptr) g_ui = io.Fonts->AddFontDefault();
  add(symbols, size, extra, true);
  add_icon_glyphs(g_ui, size);
  g_heading = add_embedded(2, 12.0f * scale, ui_ranges, false);
  if (g_heading == nullptr) {
    g_heading = g_ui;
  } else {
    add(symbols, 12.0f * scale, extra, true);
    add_icon_glyphs(g_heading, 12.0f * scale);
  }
  g_title = add_embedded(2, 18.0f * scale, ui_ranges, false);
  if (g_title == nullptr) g_title = g_heading;
  // Large names of blocks drawn as cards when the schema is zoomed out (ADR 0023): the same
  // semibold font rasterized big, so a name shown large stays sharp.
  g_display = add_embedded(2, 28.0f * scale, ui_ranges, false);
  if (g_display == nullptr) g_display = g_heading;
  // Big icons (activity bar): a font with only the icon glyphs, rasterized at that size.
  static const ImWchar space[] = {0x20, 0x20, 0};
  g_icons_big = add_embedded(0, 22.0f * scale, space, false);
  if (g_icons_big != nullptr) add_icon_glyphs(g_icons_big, 22.0f * scale);
  g_icons_huge = add_embedded(0, 46.0f * scale, space, false);  // cards of the schema and of the start page
  if (g_icons_huge != nullptr) add_icon_glyphs(g_icons_huge, 46.0f * scale);
  // The terminal draws frames and bars with box drawing and block elements: JetBrains Mono's own, aligned to the cells.
  static const ImWchar mono_ranges[] = {0x0020, 0x024F, 0x0300, 0x036F, 0x0400, 0x052F, 0x2000, 0x206F, 0x20A0, 0x20CF, 0x2100, 0x214F,
                                        0x2190, 0x21FF, 0x2200, 0x22FF, 0x2500, 0x259F, 0};
  g_mono = add_embedded(3, 13.5f * scale, mono_ranges, false);
  if (g_mono == nullptr) g_mono = g_ui;
  add(symbols, 13.5f * scale, extra, true);
  // Markdown of notes (ADR 0040): bold (Inter SemiBold), italic (the system's) and larger bold headings.
  static const ImWchar md_ranges[] = {0x0020, 0x024F, 0x0370, 0x03FF, 0x0400, 0x052F, 0x2000, 0x206F, 0x20A0, 0x20CF,
                                      0x2100, 0x214F, 0x2190, 0x21FF, 0x2200, 0x22FF, 0};
  auto italic = first_existing({"/usr/share/fonts/noto/NotoSans-Italic.ttf", "/usr/share/fonts/TTF/DejaVuSans-Oblique.ttf",
                                "/usr/share/fonts/truetype/dejavu/DejaVuSans-Oblique.ttf",
                                "/usr/share/fonts/liberation/LiberationSans-Italic.ttf"});
  auto bold_italic = first_existing({"/usr/share/fonts/noto/NotoSans-BoldItalic.ttf", "/usr/share/fonts/TTF/DejaVuSans-BoldOblique.ttf",
                                     "/usr/share/fonts/truetype/dejavu/DejaVuSans-BoldOblique.ttf",
                                     "/usr/share/fonts/liberation/LiberationSans-BoldItalic.ttf"});
  g_md[1] = add_embedded(2, size, md_ranges, false);
  g_md[2] = add(italic, size, md_ranges, false);
  g_md[3] = bold_italic.empty() ? g_md[1] : add(bold_italic, size, md_ranges, false);
  const float heading_scale[3] = {1.55f, 1.3f, 1.12f};
  for (int i = 0; i < 3; ++i) g_md_h[i] = add_embedded(2, size * heading_scale[i], md_ranges, false);
  io.FontDefault = g_ui;
  io.Fonts->Build();
  rasterize_icon_glyphs();
}

ImFont* ui_font() { return g_ui; }
ImFont* heading_font() { return g_heading; }
ImFont* title_font() { return g_title != nullptr ? g_title : g_heading; }
ImFont* display_font() { return g_display != nullptr ? g_display : g_heading; }
ImFont* mono_font() { return g_mono; }
ImFont* icon_font_big() { return g_icons_big != nullptr ? g_icons_big : g_ui; }
ImFont* icon_font_huge() { return g_icons_huge != nullptr ? g_icons_huge : icon_font_big(); }

ImFont* md_font(bool bold, bool italic) {
  ImFont* f = g_md[(bold ? 1 : 0) + (italic ? 2 : 0)];
  if (f == nullptr && bold && italic) f = g_md[1];
  return f != nullptr ? f : g_ui;
}

ImFont* md_heading_font(int level) {
  if (level >= 1 && level <= 3 && g_md_h[level - 1] != nullptr) return g_md_h[level - 1];
  return md_font(true, false);
}

namespace {

float g_window_scale = 0;  // of the fonts for the text of the window, while that of the schema is in use, else 0
ImVec2 g_window_spacing;

float schema_scale() { return kTextPx / g_ui->FontSize; }

void use_text(float scale, ImVec2 spacing) {
  ImGui::GetIO().FontGlobalScale = scale;
  ImGui::PushFont(ImGui::GetFont());  // takes the scale over
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, spacing);
}

void back_to(float scale) {
  ImGui::PopStyleVar();
  ImGui::GetIO().FontGlobalScale = scale;
  ImGui::PopFont();
}

}  // namespace

float text_scale() { return (g_window_scale > 0 ? g_window_scale : ImGui::GetIO().FontGlobalScale) / schema_scale(); }

ImVec2 schema_letter() {
  const SchemaText schema;
  return ImVec2(ImGui::CalcTextSize("abcdefghijklmnopqrstuvwxyz").x / 26.0f, ImGui::GetTextLineHeightWithSpacing());
}

SchemaText::SchemaText() {
  g_window_scale = ImGui::GetIO().FontGlobalScale;
  g_window_spacing = ImGui::GetStyle().ItemSpacing;
  use_text(schema_scale(), kItemSpacing);
}

SchemaText::~SchemaText() { back_to(std::exchange(g_window_scale, 0.0f)); }

WindowText::WindowText() { use_text(g_window_scale, g_window_spacing); }

WindowText::~WindowText() { back_to(schema_scale()); }

}  // namespace kk::gui::theme
