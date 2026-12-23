#include "kk/gui/markdown_text.hpp"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/base/markdown.hpp"
#include "kk/gui/icons.hpp"
#include "kk/gui/selectable.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/widgets.hpp"
#include "markdown_parts.hpp"

namespace kk::gui::ui {

namespace md = base::md;

namespace {

constexpr float kLeading = 1.45f;

void add_run(MdText& p, const md::Run& r) {
  TextSpan look{.at = p.text.size()};
  p.text += r.text.empty() ? r.href : r.text;  // an image without a text has its name
  if (r.code) {
    look.font = theme::mono_font();
    look.color = theme::kOrange;
    look.back = code_ground();
  } else if (r.bold || r.italic) {
    look.font = theme::md_font(r.bold, r.italic);
  }
  if (r.strike) look.color = theme::kTextMuted;
  if (!r.href.empty()) {
    look.color = theme::kAccentSoft;
    p.links.push_back({look.at, p.text.size(), r.href});
  }
  p.spans.push_back(look);
}

// The space over a block.
float gap(const md::Block& b, const md::Block& before, float em) {
  if (b.kind == md::Kind::Heading) return em * 0.9f;
  return em * (b.kind == md::Kind::Item && before.kind == md::Kind::Item ? 0.2f : 0.65f);
}

// How wide words are: on one line, and the longest of them.
struct Widths {
  float line = 0, word = 0;
};
Widths widths_of(const MdText& t, ImFont* font) {
  const float scale = ImGui::GetFontSize() / ImGui::GetFont()->FontSize;
  Widths w;
  float word = 0;
  for (std::size_t i = 0; i < t.spans.size(); ++i) {
    ImFont* f = t.spans[i].font != nullptr ? t.spans[i].font : font;
    const std::size_t end = i + 1 < t.spans.size() ? t.spans[i + 1].at : t.text.size();
    for (std::size_t b = t.spans[i].at; b < end;) {
      const bool blank = t.text[b] == ' ';
      const std::size_t e = std::min(end, blank ? t.text.find_first_not_of(' ', b) : t.text.find(' ', b));
      const float part = f->CalcTextSizeA(f->FontSize * scale, FLT_MAX, 0.0f, t.text.data() + b, t.text.data() + e).x;
      w.line += part;
      word = blank ? 0.0f : word + part;  // a word may go on in another look
      w.word = std::max(w.word, word);
      b = e;
    }
  }
  return w;
}

// Where the cells of a table are.
struct Grid {
  std::vector<float> columns;  // their widths, with the space around the words
  std::vector<float> rows;
  float width = 0;
};
Grid grid_of(const MdPiece& p, ImFont* head, float w, float pad, float line) {
  Grid g;
  const std::size_t cols = p.block.align.size();
  const auto font = [&](std::size_t row) { return row == 0 ? head : ImGui::GetFont(); };
  std::vector<Widths> most(cols);  // of the cells of a column, with the space around the words
  Widths all;
  for (std::size_t c = 0; c < cols; ++c) {
    for (std::size_t r = 0; r < p.rows.size(); ++r) {
      const auto x = widths_of(p.rows[r][c], font(r));
      most[c] = {std::max(most[c].line, x.line), std::max(most[c].word, x.word)};
    }
    most[c] = {std::ceil(most[c].line) + 1 + 2 * pad, std::ceil(most[c].word) + 1 + 2 * pad};
    all.line += most[c].line;
    all.word += most[c].word;
  }
  for (const auto& x : most) {
    // Each on one line, else its longest word and a share of the rest, else all shrunk to the room there is.
    float width = x.line;
    if (all.word > w) width = std::max(ImGui::GetFontSize() * 3, std::floor(x.word * w / all.word));
    else if (all.line > w) width = x.word + std::floor((w - all.word) * (x.line - x.word) / (all.line - all.word));
    g.columns.push_back(width);
    g.width += width;
  }
  const float scale = ImGui::GetFontSize() / ImGui::GetFont()->FontSize;
  for (std::size_t r = 0; r < p.rows.size(); ++r) {
    std::size_t lines = 1;
    for (std::size_t c = 0; c < cols; ++c) {
      const auto& cell = p.rows[r][c];
      const float room = g.columns[c] - 2 * pad;
      if (widths_of(cell, font(r)).line > room) lines = std::max(lines, wrap_lines(cell.text, font(r), font(r)->FontSize * scale, room, &cell.spans).size());
    }
    g.rows.push_back(line * static_cast<float>(lines) + pad);
  }
  return g;
}

}  // namespace

std::vector<MdPiece> md_pieces(std::string_view markdown) {
  std::vector<MdPiece> out;
  for (auto& b : md::parse(markdown)) {
    MdPiece p;
    p.block = std::move(b);
    p.text = p.block.code;
    for (const auto& r : p.block.runs) add_run(p, r);
    for (const auto& row : p.block.rows) {
      auto& cells = p.rows.emplace_back(row.size());
      for (std::size_t c = 0; c < row.size(); ++c) {
        for (const auto& r : row[c]) add_run(cells[c], r);
      }
    }
    out.push_back(std::move(p));
  }
  return out;
}

std::string markdown_text(TextSelect& sel, const char* id, const std::vector<MdPiece>& pieces, float width) {
  std::string clicked;
  ImGui::PushID(id);
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, 0));  // the space between the blocks is made here
  auto* dl = ImGui::GetWindowDrawList();
  const float em = ImGui::GetFontSize();
  const float lh = std::round(em * kLeading);
  const float left = ImGui::GetCursorPosX();
  const auto col = [](ImU32 c) { return ImGui::GetColorU32(theme::col(c)); };
  const md::Block* before = nullptr;
  float before_end = 0;
  for (std::size_t i = 0; i < pieces.size(); ++i) {
    const auto& p = pieces[i];
    const auto& b = p.block;
    ImGui::PushID(static_cast<int>(i));
    const float in = static_cast<float>(b.quote) * em * 0.9f + static_cast<float>(b.depth) * em * 1.4f;
    const float w = std::max(em * 6, width - in);
    ImGui::SetCursorPos(ImVec2(left + in, ImGui::GetCursorPosY() + (before != nullptr ? std::round(gap(b, *before, em)) : 0.0f)));
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const bool quiet = b.quote > 0 || b.task == 1 || b.kind == md::Kind::Meta;
    // Words in the room that begins at `x`.
    auto draw = [&](const MdText& t, ImVec2 x, float room, ImFont* font, float leading) {
      ImGui::SetCursorScreenPos(x);
      ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + room);
      sel.set_leading(leading);
      const auto touch = sel.text("text", t.text, theme::col(quiet ? theme::kTextMuted : theme::kText), font, t.spans.empty() ? nullptr : &t.spans);
      sel.set_leading(1.0f);
      ImGui::PopTextWrapPos();
      for (const auto& l : t.links) {
        if (touch.at < l.begin || touch.at >= l.end) continue;
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("%s", l.href.c_str());
        if (touch.clicked) clicked = l.href;
      }
    };
    auto words = [&](ImVec2 x, float room, ImFont* font, float leading) { draw(p, x, room, font, leading); };
    switch (b.kind) {
      case md::Kind::Paragraph: words(at, w, nullptr, kLeading); break;
      case md::Kind::Heading: words(at, w, theme::md_heading_font(b.level + 1), 1.3f); break;  // a chat is no page: a size smaller
      case md::Kind::Item: {
        const bool numbered = b.marker != "-";
        const float mark = ImGui::CalcTextSize(b.marker.c_str()).x;
        const float room = numbered && b.task < 0 ? std::max(em * 1.3f, mark + em * 0.5f) : em * 1.3f;
        if (b.task >= 0) {
          const float s = std::round(em * 0.82f);
          task_box(dl, ImVec2(at.x + em * 0.05f, at.y + (lh - s) * 0.5f), s, b.task == 1);
        } else {
          static const char* const kBullets[3] = {"•", "◦", "▪"};
          const char* shown = numbered ? b.marker.c_str() : kBullets[b.depth % 3];
          dl->AddText(ImVec2(at.x + (numbered ? room - em * 0.5f - mark : em * 0.3f), at.y + std::floor((lh - em) * 0.5f)), col(theme::kTextMuted), shown);
        }
        words(ImVec2(at.x + room, at.y), w - room, nullptr, kLeading);
        break;
      }
      case md::Kind::Code:
      case md::Kind::Meta: {
        // A box with the language and a button to copy it, the ground drawn under the text when its height is known.
        ImDrawListSplitter layers;
        layers.Split(dl, 2);
        layers.SetCurrentChannel(dl, 1);
        const float pad = std::round(em * 0.8f);
        const float head = std::round(em * 2.0f);
        const float small = em * 0.85f;
        dl->AddText(ImGui::GetFont(), small, ImVec2(at.x + pad, at.y + (head - small) * 0.5f), col(theme::kTextFaint), b.lang.c_str());
        ImGui::SetCursorScreenPos(ImVec2(at.x + w - icon_button_width(Icon::Copy, nullptr) - pad * 0.3f, at.y + std::floor((head - ImGui::GetTextLineHeight() - 8) * 0.5f)));
        copy_button("copy", p.text);
        words(ImVec2(at.x + pad, at.y + head), w - pad * 2, theme::mono_font(), 1.35f);
        const ImVec2 end(at.x + w, ImGui::GetItemRectMax().y + pad);
        layers.SetCurrentChannel(dl, 0);
        dl->AddRectFilled(at, end, col(theme::kEditorBg), 8.0f);
        dl->AddRect(at, end, col(theme::kBorder), 8.0f);
        layers.Merge(dl);
        ImGui::SetCursorScreenPos(ImVec2(at.x, ImGui::GetItemRectMax().y));
        ImGui::Dummy(ImVec2(1, pad));
        break;
      }
      case md::Kind::Rule:
        dl->AddLine(ImVec2(at.x, at.y + em * 0.3f), ImVec2(at.x + w, at.y + em * 0.3f), col(theme::kBorder), 1.5f);
        ImGui::Dummy(ImVec2(w, std::round(em * 0.6f)));
        break;
      case md::Kind::Table: {
        ImFont* head = theme::md_font(true, false);
        if (head == nullptr) head = ImGui::GetFont();
        const float pad = std::round(em * 0.5f);
        const Grid g = grid_of(p, head, w, pad, lh);
        float y = at.y;
        for (std::size_t r = 0; r < p.rows.size(); ++r) {
          const float bottom = y + g.rows[r];
          if (r == 0) dl->AddRectFilled(at, ImVec2(at.x + g.width, bottom), col(theme::kTitleBg));
          else dl->AddLine(ImVec2(at.x, y), ImVec2(at.x + g.width, y), col(theme::kBorder));
          float x = at.x;
          for (std::size_t c = 0; c < g.columns.size(); ++c) {
            const auto& cell = p.rows[r][c];
            const float room = g.columns[c] - 2 * pad;
            const float spare = std::max(0.0f, room - widths_of(cell, r == 0 ? head : ImGui::GetFont()).line);  // none when it is wrapped
            const float shift = b.align[c] == 'r' ? spare : b.align[c] == 'c' ? spare * 0.5f : 0.0f;
            ImGui::PushID(static_cast<int>(r * g.columns.size() + c));
            sel.cell(c, ImVec2(x, y), ImVec2(x + g.columns[c], bottom));
            draw(cell, ImVec2(x + pad + shift, y + std::floor(pad * 0.5f)), room + (spare > 0 ? em : 0.0f), r == 0 ? head : nullptr, kLeading);
            ImGui::PopID();
            x += g.columns[c];
          }
          y = bottom;
        }
        dl->AddRect(at, ImVec2(at.x + g.width, y), col(theme::kBorder));
        float x = at.x;
        for (std::size_t c = 0; c + 1 < g.columns.size(); ++c) {
          x += g.columns[c];
          dl->AddLine(ImVec2(x, at.y), ImVec2(x, y), col(theme::kBorder));
        }
        ImGui::SetCursorScreenPos(ImVec2(at.x, y));
        ImGui::Dummy(ImVec2(g.width, 0));
        break;
      }
    }
    const float end = ImGui::GetCursorScreenPos().y;
    // Bars of a quote, joined to the block before when it is quoted as deep.
    for (int q = 0; q < b.quote; ++q) {
      const float x = at.x - in + static_cast<float>(q) * em * 0.9f + 2;
      dl->AddRectFilled(ImVec2(x, before != nullptr && before->quote > q ? before_end : at.y), ImVec2(x + 3, end), col(theme::kBorderStrong), 1.5f);
    }
    before = &b;
    before_end = end;
    ImGui::PopID();
  }
  ImGui::PopStyleVar();
  ImGui::PopID();
  return clicked;
}

}  // namespace kk::gui::ui
