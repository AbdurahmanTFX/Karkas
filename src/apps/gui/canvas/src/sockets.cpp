#include "sockets.hpp"

#include <initializer_list>
#include <vector>

#include "kk/gui/theme.hpp"
#include "kk/gui/theme_colors.hpp"

namespace kk::gui {

ImVec2 side_dir(char side) {
  switch (side) {
    case 'L': return ImVec2(-1, 0);
    case 'T': return ImVec2(0, -1);
    case 'B': return ImVec2(0, 1);
    default: return ImVec2(1, 0);
  }
}

void draw_socket(ImDrawList* dl, ImVec2 c, char side, const SocketLook& look) {
  const float r = look.radius;
  ImVec4 faded = look.color;
  if (look.dim) faded.w *= 0.35f;
  const ImU32 col = ImGui::GetColorU32(faded);
  const ImU32 halo = ImGui::GetColorU32(theme::col(theme::kEditorBg, look.dim ? 0.4f : 1.0f));
  auto polygon = [&](std::initializer_list<ImVec2> outer) {
    dl->AddConvexPolyFilled(outer.begin(), static_cast<int>(outer.size()), halo);
    std::vector<ImVec2> in = outer;
    for (auto& p : in) p = ImVec2(c.x + (p.x - c.x) * 0.75f, c.y + (p.y - c.y) * 0.75f);
    if (look.used) {
      dl->AddConvexPolyFilled(in.data(), static_cast<int>(in.size()), col);
    } else {
      dl->AddPolyline(in.data(), static_cast<int>(in.size()), col, ImDrawFlags_Closed, 1.6f);
    }
  };
  switch (look.shape) {
    case SocketShape::Arrow: {  // into the block for an "in" point, out of it for an "out" point
      ImVec2 d = side_dir(side);
      if (look.input) d = ImVec2(-d.x, -d.y);
      const ImVec2 n(-d.y, d.x);
      const float th = r * 1.6f;
      polygon({ImVec2(c.x + d.x * th, c.y + d.y * th), ImVec2(c.x - d.x * th * 0.7f + n.x * th, c.y - d.y * th * 0.7f + n.y * th),
               ImVec2(c.x - d.x * th * 0.7f - n.x * th, c.y - d.y * th * 0.7f - n.y * th)});
      break;
    }
    case SocketShape::Use: {
      const float d = r * 1.5f;
      dl->AddQuadFilled(ImVec2(c.x, c.y - d), ImVec2(c.x + d, c.y), ImVec2(c.x, c.y + d), ImVec2(c.x - d, c.y), halo);
      dl->AddQuad(ImVec2(c.x, c.y - d * 0.75f), ImVec2(c.x + d * 0.75f, c.y), ImVec2(c.x, c.y + d * 0.75f), ImVec2(c.x - d * 0.75f, c.y), col, 1.6f);
      break;
    }
    case SocketShape::Diamond: {
      const float d = r * 1.5f;
      polygon({ImVec2(c.x, c.y - d), ImVec2(c.x + d, c.y), ImVec2(c.x, c.y + d), ImVec2(c.x - d, c.y)});
      break;
    }
    case SocketShape::Square: {
      const float d = r * 1.2f;
      polygon({ImVec2(c.x - d, c.y - d), ImVec2(c.x + d, c.y - d), ImVec2(c.x + d, c.y + d), ImVec2(c.x - d, c.y + d)});
      break;
    }
    case SocketShape::State:
      dl->AddCircleFilled(c, r + 2.5f, halo);
      dl->AddCircle(c, r + 1.2f, col, 0, 1.4f);
      if (look.used) dl->AddCircleFilled(c, r * 0.55f, col);
      break;
    case SocketShape::Circle:
      dl->AddCircleFilled(c, r + 1.5f, halo);
      if (look.used) {
        dl->AddCircleFilled(c, r, col);
      } else {
        dl->AddCircle(c, r, col, 0, 1.6f);
      }
      break;
  }
}

}  // namespace kk::gui
