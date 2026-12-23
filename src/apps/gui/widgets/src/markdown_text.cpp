#include "kk/gui/markdown_text.hpp"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/base/markdown.hpp"
#include "kk/gui/icons.hpp"
#include "kk/gui/markdown_view.hpp"
#include "kk/gui/selectable.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/widgets.hpp"
#include "markdown_parts.hpp"

namespace kk::gui::ui {

namespace md = base::md;

namespace {

constexpr float kLeading = 1.45f;

void add_run(MdPiece& p, const md::Run& r) {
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

}  // namespace

std::vector<MdPiece> md_pieces(std::string_view markdown) {
  std::vector<MdPiece> out;
  for (auto& b : md::parse(markdown)) {
    MdPiece p;
    p.block = std::move(b);
    p.text = p.block.code;
    for (const auto& r : p.block.runs) add_run(p, r);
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
    // The words of the block in the room that begins at `x`.
    auto words = [&](ImVec2 x, float room, ImFont* font, float leading) {
      ImGui::SetCursorScreenPos(x);
      ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + room);
      sel.set_leading(leading);
      const auto touch = sel.text("text", p.text, theme::col(quiet ? theme::kTextMuted : theme::kText), font, p.spans.empty() ? nullptr : &p.spans);
      sel.set_leading(1.0f);
      ImGui::PopTextWrapPos();
      for (const auto& l : p.links) {
        if (touch.at < l.begin || touch.at >= l.end) continue;
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("%s", l.href.c_str());
        if (touch.clicked) clicked = l.href;
      }
    };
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
      case md::Kind::Table:
        if (const auto hit = markdown_view("table", std::span(&b, 1), {}, std::numeric_limits<std::size_t>::max(), w)) clicked = hit->href;
        break;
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
