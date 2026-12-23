#include "kk/gui/selectable.hpp"

#include <imgui_internal.h>

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <functional>
#include <optional>
#include <utility>

#include "kk/gui/i18n.hpp"
#include "kk/gui/icons.hpp"
#include "kk/gui/theme.hpp"

namespace kk::gui::ui {

namespace {

// The start of the character at or before byte `off`.
std::size_t char_start(std::string_view s, std::size_t off) {
  off = std::min(off, s.size());
  while (off > 0 && off < s.size() && (static_cast<unsigned char>(s[off]) & 0xC0) == 0x80) --off;
  return off;
}

// A text with the looks of its spans: how wide a part of it is, which byte is at a place.
class Ruler {
 public:
  Ruler(std::string_view text, ImFont* font, float size, const std::vector<TextSpan>* spans)
      : s_(text), base_{.font = font}, scale_(size / font->FontSize), spans_(spans) {}

  // The parts of [b, e) that have one look: f(begin, end, look), whose font is never empty.
  template <class F>
  void parts(std::size_t b, std::size_t e, F f) const {
    if (spans_ == nullptr) {
      if (b < e) f(b, e, base_);
      return;
    }
    auto it = std::upper_bound(spans_->begin(), spans_->end(), b, [](std::size_t v, const TextSpan& t) { return v < t.at; });
    TextSpan look = it == spans_->begin() ? base_ : *std::prev(it);
    while (b < e) {
      const std::size_t next = it == spans_->end() ? e : std::min(e, std::max(b, it->at));
      if (look.font == nullptr) look.font = base_.font;
      if (next > b) f(b, next, look);
      b = next;
      if (it != spans_->end() && it->at <= b) look = *it++;
    }
  }
  [[nodiscard]] float size_of(const ImFont* font) const { return font->FontSize * scale_; }
  [[nodiscard]] float width(std::size_t b, std::size_t e) const {
    float w = 0;
    parts(b, e, [&](std::size_t pb, std::size_t pe, const TextSpan& look) {
      w += look.font->CalcTextSizeA(size_of(look.font), FLT_MAX, 0.0f, s_.data() + pb, s_.data() + pe).x;
    });
    return w;
  }
  // The byte in [b, e) nearest to `x`, from where b is drawn; with `part` 1 the letter that is at `x`, e behind the last one.
  [[nodiscard]] std::size_t at(std::size_t b, std::size_t e, float x, float part = 0.5f) const {
    std::size_t out = e;
    float acc = 0;
    parts(b, e, [&](std::size_t p, std::size_t pe, const TextSpan& look) {
      while (out == e && p < pe) {
        unsigned int c = 0;
        const int n = std::max(1, ImTextCharFromUtf8(&c, s_.data() + p, s_.data() + pe));
        const float w = look.font->GetCharAdvance(static_cast<ImWchar>(c)) * scale_;
        if (acc + w * part > x) out = p;
        acc += w;
        p += static_cast<std::size_t>(n);
      }
    });
    return out;
  }
  // The end of the line that begins at `b`: the words of [b, e) that fit into `width`, a part of the first one when it alone does not.
  [[nodiscard]] std::size_t line_end(std::size_t b, std::size_t e, float width) const {
    std::size_t end = b;
    float x = 0;
    for (std::size_t p = b; p < e;) {
      std::size_t word = p;
      while (word < e && !blank(s_[word])) ++word;
      x += this->width(p, word);
      if (x > width) break;
      end = word;
      p = word;
      while (p < e && blank(s_[p])) ++p;
      x += this->width(word, p);
    }
    if (end > b) return end;
    float acc = 0;
    while (end < e) {
      const auto next = std::min(e, end + static_cast<std::size_t>(std::max(1, ImTextCountUtf8BytesFromChar(s_.data() + end, s_.data() + e))));
      acc += this->width(end, next);
      if (acc > width && end > b) break;
      end = next;
    }
    return end;
  }
  static bool blank(char c) { return c == ' ' || c == '\t'; }

 private:
  std::string_view s_;
  TextSpan base_;
  float scale_;
  const std::vector<TextSpan>* spans_;
};

bool word_byte(unsigned char c) { return c >= 0x80 || std::isalnum(c) != 0 || c == '_'; }
bool joiner(unsigned char c) { return c == '.' || c == '-' || c == '/' || c == ':'; }

}  // namespace

std::vector<std::pair<std::size_t, std::size_t>> wrap_lines(std::string_view text, ImFont* font, float size, float width,
                                                            const std::vector<TextSpan>* spans) {
  std::vector<std::pair<std::size_t, std::size_t>> out;
  float scale = size / font->FontSize;
  const Ruler ruler(text, font, size, spans);
  const bool mixed = spans != nullptr && std::ranges::any_of(*spans, [&](const TextSpan& t) { return t.font != nullptr && t.font != font; });
  const char* base = text.data();
  std::size_t pos = 0;
  while (true) {
    std::size_t nl = text.find('\n', pos);
    std::size_t le = nl == std::string_view::npos ? text.size() : nl;
    if (le == pos) {
      if (nl != std::string_view::npos || out.empty()) out.emplace_back(pos, pos);
    } else {
      std::size_t p = pos;
      while (p < le) {
        auto we = mixed ? ruler.line_end(p, le, width) : static_cast<std::size_t>(font->CalcWordWrapPositionA(scale, base + p, base + le, width) - base);
        if (we <= p) we = p + static_cast<std::size_t>(std::max(1, ImTextCountUtf8BytesFromChar(base + p, base + le)));
        we = std::min(we, le);
        out.emplace_back(p, we);
        p = we;
        while (p < le && (text[p] == ' ' || text[p] == '\t')) ++p;  // a wrapped line starts at its word
      }
    }
    if (nl == std::string_view::npos) break;
    pos = nl + 1;
    if (pos == text.size()) break;  // a final line break adds no empty line
  }
  return out;
}

std::pair<std::size_t, std::size_t> word_at(std::string_view s, std::size_t off) {
  off = char_start(s, off);
  if (s.empty()) return {0, 0};
  if (off >= s.size()) off = s.size() - 1;
  auto in_word = [&](std::size_t i) {
    auto c = static_cast<unsigned char>(s[i]);
    if (word_byte(c)) return true;
    // A joiner between two word characters belongs to the word (rules.round, T-0001, a/b.cpp).
    return joiner(c) && i > 0 && i + 1 < s.size() && word_byte(static_cast<unsigned char>(s[i - 1])) &&
           word_byte(static_cast<unsigned char>(s[i + 1]));
  };
  if (!in_word(off)) {
    // Not on a word: the character itself.
    std::size_t e = off + static_cast<std::size_t>(std::max(1, ImTextCountUtf8BytesFromChar(s.data() + off, s.data() + s.size())));
    return {off, std::min(e, s.size())};
  }
  std::size_t b = off;
  while (b > 0 && in_word(b - 1)) --b;
  std::size_t e = off;
  while (e < s.size() && in_word(e)) ++e;
  return {char_start(s, b), e};
}

std::vector<TextSpan> ksl_spans(std::string_view text) {
  const ImU32 comment = theme::kTextMuted;
  const ImU32 record = theme::kPurple;
  const ImU32 directive = theme::kAccentSoft;
  const ImU32 level = theme::kOrange;
  const ImU32 section = theme::kTextMuted;
  std::vector<TextSpan> out;
  std::size_t pos = 0;
  while (pos <= text.size()) {
    std::size_t nl = text.find('\n', pos);
    std::size_t le = nl == std::string_view::npos ? text.size() : nl;
    std::string_view line = text.substr(pos, le - pos);
    if (!line.empty()) {
      if (line.starts_with("--- ")) {
        out.push_back({pos, section});
      } else if (line[0] == '#') {
        out.push_back({pos, comment});
      } else {
        // The head: the directive (KSL aligns values at column 8) or "L2 worker" of a trail line.
        std::size_t end = line.find(' ');
        bool is_level = line.size() > 1 && line[0] == 'L' && line[1] >= '0' && line[1] <= '9';
        if (is_level && end != std::string_view::npos) {
          auto next = line.find_first_not_of(' ', end);
          end = next == std::string_view::npos ? std::string_view::npos : line.find(' ', next);
        }
        if (end == std::string_view::npos) end = line.size();
        out.push_back({pos, line[0] == '@' ? record : is_level ? level : directive});
        out.push_back({pos + end, 0});
      }
    }
    if (nl == std::string_view::npos) break;
    out.push_back({nl, 0});
    pos = nl + 1;
  }
  return out;
}

const TextSelect::Layout& TextSelect::layout(ImGuiID id, std::string_view text, ImFont* font, float size, float width, const std::vector<TextSpan>* spans) {
  auto& l = cache_[id];
  std::size_t h = std::hash<std::string_view>{}(text);
  if (l.hash != h || l.font != font || std::fabs(l.size - size) > 0.01f || std::fabs(l.width - width) > 0.5f || l.lines.empty()) {
    l.hash = h;
    l.font = font;
    l.size = size;
    l.width = width;
    l.lines = wrap_lines(text, font, size, width, spans);
    l.max_w = 0;
    const Ruler ruler(text, font, size, spans);
    for (const auto& [b, e] : l.lines) l.max_w = std::max(l.max_w, ruler.width(b, e));
  }
  l.used = frame_;
  return l;
}

void TextSelect::begin() {
  ++frame_;
  inside_ = false;
  ends_seen_ = 0;
  parts_n_ = 0;
  parts_.clear();
  pressed_on_text_ = false;
  have_target_ = false;
  first_piece_ = last_piece_ = 0;
  last_size_ = 0;
  message_ = {};
  if (frame_ % 600 == 0) {
    std::erase_if(cache_, [&](const auto& kv) { return kv.second.used < frame_ - 600; });
  }
}

void TextSelect::clear() {
  anchor_ = focus_ = Pos{};
  dragging_ = false;
  selected_.clear();
}

TextSelect::Touch TextSelect::text(const char* id, std::string_view s, ImVec4 color, ImFont* font, const std::vector<TextSpan>* spans) {
  if (font != nullptr) ImGui::PushFont(font);
  const auto cell = std::exchange(cell_, std::nullopt);
  ImGuiWindow* win = ImGui::GetCurrentWindow();
  ImGuiID pid = ImGui::GetID(id);
  ImFont* f = ImGui::GetFont();
  float fs = ImGui::GetFontSize();
  const Ruler ruler(s, f, fs, spans);
  ImVec2 pos = ImGui::GetCursorScreenPos();
  float wrap_pos = win->DC.TextWrapPos;
  float width = wrap_pos >= 0.0f ? ImGui::CalcWrapWidthForPos(pos, wrap_pos) : ImGui::GetContentRegionAvail().x;
  width = std::max(width, fs * 2);
  const Layout& l = layout(pid, s, f, fs, width, spans);
  float lh = std::round(fs * leading_);
  auto n_lines = static_cast<int>(std::max<std::size_t>(1, l.lines.size()));
  float h = lh * static_cast<float>(n_lines);
  // An item of its own: a press holds the mouse until it is released (the drag selects, the
  // window does not move), hovering respects windows and popups over it.
  ImVec2 size(std::max(1.0f, l.max_w), h);
  const ImRect words(pos, ImVec2(pos.x + size.x, pos.y + size.y));
  const ImRect bb = cell ? ImRect(cell->from, cell->to) : words;
  ImGui::ItemSize(size);
  bool visible = ImGui::ItemAdd(bb, pid);
  bool hovered = false;
  bool held = false;
  bool pressed = visible && ImGui::ButtonBehavior(bb, pid, &hovered, &held, static_cast<int>(ImGuiButtonFlags_PressedOnClick) | static_cast<int>(ImGuiButtonFlags_MouseButtonLeft));
  if (first_piece_ == 0) first_piece_ = pid;
  last_piece_ = pid;
  last_size_ = s.size();

  // The part of this piece inside the selection (pieces come in order: between the two ends
  // everything is selected).
  std::size_t sb = 0;
  std::size_t se = 0;
  if (anchor_.piece != 0) {
    bool a = anchor_.piece == pid;
    bool z = focus_.piece == pid;
    const bool empty_cell = cell && s.empty() && (a || z || inside_);  // it keeps its place in the row
    if (a && z) {
      sb = std::min(anchor_.off, focus_.off);
      se = std::max(anchor_.off, focus_.off);
      ends_seen_ += 2;
    } else if (a || z) {
      std::size_t off = a ? anchor_.off : focus_.off;
      if (!inside_) {
        sb = off;
        se = s.size();
      } else {
        sb = 0;
        se = off;
      }
      inside_ = !inside_;
      ++ends_seen_;
    } else if (inside_) {
      sb = 0;
      se = s.size();
    }
    sb = char_start(s, sb);
    se = char_start(s, std::min(se, s.size()));
    if (se > sb || empty_cell) {
      if (parts_n_++ > 0) parts_ += cell && cell->column > 0 ? '\t' : '\n';
      parts_.append(s.substr(sb, se - sb));
    }
  }

  ImGuiIO& io = ImGui::GetIO();
  auto line_at = [&](ImVec2 m) { return l.lines[static_cast<std::size_t>(std::clamp(static_cast<int>((m.y - pos.y) / lh), 0, static_cast<int>(l.lines.size()) - 1))]; };
  auto off_at = [&](ImVec2 m) -> std::size_t {
    if (l.lines.empty()) return 0;
    const auto [lb, le] = line_at(m);
    return ruler.at(lb, le, m.x - pos.x);
  };
  Touch touch;
  if (hovered && !l.lines.empty() && words.Contains(io.MousePos)) {
    const auto [lb, le] = line_at(io.MousePos);
    if (const auto c = ruler.at(lb, le, io.MousePos.x - pos.x, 1.0f); c < le) touch.at = c;
  }
  touch.clicked = hovered && dragging_ && !has_selection() && anchor_.piece == pid && ImGui::IsMouseReleased(ImGuiMouseButton_Left);
  if (hovered || held) ImGui::SetMouseCursor(ImGuiMouseCursor_TextInput);
  if (pressed) {
    pressed_on_text_ = true;
    std::size_t off = off_at(io.MousePos);
    int clicks = ImGui::GetMouseClickedCount(ImGuiMouseButton_Left);
    if (clicks >= 3) {
      anchor_ = {pid, 0};
      focus_ = {pid, s.size()};
      dragging_ = false;
    } else if (clicks == 2) {
      auto [wb, we] = word_at(s, off);
      anchor_ = {pid, wb};
      focus_ = {pid, we};
      dragging_ = false;
    } else if (io.KeyShift && anchor_.piece != 0) {
      focus_ = {pid, off};
      dragging_ = true;
    } else {
      anchor_ = focus_ = {pid, off};
      dragging_ = true;
    }
  }
  if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
    menu_piece_.assign(message_.empty() ? s : message_);
    open_menu_ = true;
  }
  // While dragging: the place under the mouse — in the last piece that starts above it; of the cells of its row in the last one that
  // starts left of it.
  const bool beyond = cell && cell->column > 0 && io.MousePos.x < cell->from.x && io.MousePos.y < cell->to.y;
  if (dragging_ && !beyond) {
    float my = io.MousePos.y;
    if (my >= bb.Min.y) {
      have_target_ = true;
      target_ = my < pos.y + h ? Pos{pid, off_at(io.MousePos)} : Pos{pid, s.size()};
    } else if (!have_target_) {
      have_target_ = true;
      target_ = Pos{pid, 0};
    }
  }

  if (visible && !l.lines.empty()) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImU32 sel_col = ImGui::GetColorU32(ImGuiCol_TextSelectedBg);
    ImU32 col = ImGui::GetColorU32(color);
    int first = std::max(0, static_cast<int>((dl->GetClipRectMin().y - pos.y) / lh));
    int last = std::min(static_cast<int>(l.lines.size()) - 1, static_cast<int>((dl->GetClipRectMax().y - pos.y) / lh));
    for (int i = first; i <= last; ++i) {
      const auto& [lb, le] = l.lines[static_cast<std::size_t>(i)];
      float y = pos.y + lh * static_cast<float>(i);
      float ty = y + std::floor((lh - fs) * 0.5f);
      if (se > sb && se > lb && sb <= le) {
        std::size_t a = std::max(sb, lb);
        std::size_t b = std::min(se, le);
        float x0 = pos.x + ruler.width(lb, a);
        float x1 = pos.x + ruler.width(lb, b);
        if (se > le) x1 += fs * 0.3f;  // the line break is selected too
        if (x1 > x0) dl->AddRectFilled(ImVec2(x0, y), ImVec2(x1, y + lh), sel_col);
      }
      float x = pos.x;
      ruler.parts(lb, le, [&](std::size_t p, std::size_t e, const TextSpan& look) {
        const float high = ruler.size_of(look.font);
        const float w = ruler.width(p, e);
        const float top = look.font == f ? ty : y + std::floor((lh - high) * 0.5f);
        if (look.back != 0) dl->AddRectFilled(ImVec2(x - 2, top - 1), ImVec2(x + w + 2, top + high + 1), look.back, 3.0f);
        // ImGui cuts the place of a text down to a whole pixel: the blank before bold words lost one by it.
        dl->AddText(look.font, high, ImVec2(std::round(x), top), look.color == 0 ? col : look.color, s.data() + p, s.data() + e);
        x += w;
      });
    }
  }
  if (font != nullptr) ImGui::PopFont();
  return touch;
}

void TextSelect::end() {
  ImGuiIO& io = ImGui::GetIO();
  if (dragging_) {
    if (have_target_) focus_ = target_;
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) dragging_ = false;
    // Dragging past the edge of the region scrolls it.
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    float top = w->InnerRect.Min.y;
    float bottom = w->InnerRect.Max.y;
    if (io.MousePos.y < top) ImGui::SetScrollY(std::max(0.0f, ImGui::GetScrollY() - (top - io.MousePos.y) * 0.3f));
    if (io.MousePos.y > bottom) ImGui::SetScrollY(std::min(ImGui::GetScrollMaxY(), ImGui::GetScrollY() + (io.MousePos.y - bottom) * 0.3f));
  }
  bool region_hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows);
  if (!pressed_on_text_ && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && region_hovered && !ImGui::IsAnyItemHovered()) clear();
  // An end that was not drawn this frame (its text is gone): no selection.
  if (!pressed_on_text_ && !dragging_ && anchor_.piece != 0 && ends_seen_ < 2) clear();
  if (anchor_.piece != 0) selected_ = parts_;
  bool focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
  if (focused && !io.WantTextInput) {
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_C) && !selected_.empty()) ImGui::SetClipboardText(selected_.c_str());
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_A) && first_piece_ != 0) {
      anchor_ = {first_piece_, 0};
      focus_ = {last_piece_, last_size_};
    }
  }
  if (open_menu_) {
    ImGui::OpenPopup("##text_menu");
    open_menu_ = false;
  }
  if (ImGui::BeginPopup("##text_menu")) {
    if (ImGui::MenuItem(with_icon(Icon::Copy, tr("Copy")).c_str(), nullptr, false, !selected_.empty())) {
      ImGui::SetClipboardText(selected_.c_str());
    }
    if (ImGui::MenuItem(tr("Copy the whole message"))) ImGui::SetClipboardText(menu_piece_.c_str());
    if (ImGui::MenuItem(tr("Select all")) && first_piece_ != 0) {
      anchor_ = {first_piece_, 0};
      focus_ = {last_piece_, last_size_};
    }
    ImGui::EndPopup();
  }
}

}  // namespace kk::gui::ui
