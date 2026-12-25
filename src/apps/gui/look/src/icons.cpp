#include "kk/gui/icons.hpp"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <vector>

namespace kk::gui {

namespace {

struct V {
  float x, y;
};
V operator-(V a, V b) { return {a.x - b.x, a.y - b.y}; }
V operator+(V a, V b) { return {a.x + b.x, a.y + b.y}; }
V operator*(V a, float s) { return {a.x * s, a.y * s}; }
float dot(V a, V b) { return a.x * b.x + a.y * b.y; }
float len(V a) { return std::sqrt(dot(a, a)); }

// --- signed distance primitives (em units, y down; negative inside) ---------------------
float circle(V p, V c, float r) { return len(p - c) - r; }
float ring(V p, V c, float r, float t) { return std::fabs(len(p - c) - r) - t; }
float box(V p, V a, V b, float r = 0) {
  V c = (a + b) * 0.5f;
  V h = (b - a) * 0.5f;
  V q{std::fabs(p.x - c.x) - h.x + r, std::fabs(p.y - c.y) - h.y + r};
  V m{std::max(q.x, 0.0f), std::max(q.y, 0.0f)};
  return len(m) + std::min(std::max(q.x, q.y), 0.0f) - r;
}
float seg(V p, V a, V b, float t) {
  V pa = p - a, ba = b - a;
  float h = std::clamp(dot(pa, ba) / dot(ba, ba), 0.0f, 1.0f);
  return len(pa - ba * h) - t;
}
float poly(V p, const std::vector<V>& v) {
  float d = dot(p - v[0], p - v[0]);
  float s = 1.0f;
  for (std::size_t i = 0, j = v.size() - 1; i < v.size(); j = i, ++i) {
    V e = v[j] - v[i], w = p - v[i];
    V b = w - e * std::clamp(dot(w, e) / dot(e, e), 0.0f, 1.0f);
    d = std::min(d, dot(b, b));
    bool c1 = p.y >= v[i].y, c2 = p.y < v[j].y, c3 = e.x * w.y > e.y * w.x;
    if ((c1 && c2 && c3) || (!c1 && !c2 && !c3)) s = -s;
  }
  return s * std::sqrt(d);
}
float U(float a, float b) { return std::min(a, b); }
float S(float a, float b) { return std::max(a, -b); }  // a minus b
float I(float a, float b) { return std::max(a, b); }

using Sdf = std::function<float(V)>;

// Outline icons on a grid of 24 (after the usual line icon sets), one stroke for all of them (ADR 0071).
constexpr float T = 0.046f;  // stroke half-width

using Pts = std::vector<V>;
V g24(V v) { return {v.x / 24.0f, v.y / 24.0f}; }
// An open line through the points; `closed`: back to the first one.
float line(V p, const Pts& v, bool closed = false, float t = T) {
  float d = 1e9f;
  for (std::size_t i = 0; i + 1 < v.size(); ++i) d = U(d, seg(p, g24(v[i]), g24(v[i + 1]), t));
  if (closed && v.size() > 2) d = U(d, seg(p, g24(v.back()), g24(v.front()), t));
  return d;
}
float shape(V p, const Pts& v) { return line(p, v, true); }
float edge(float solid, float t = T) { return std::fabs(solid) - t; }  // the outline of a solid shape
float rect(V p, float x0, float y0, float x1, float y1, float r = 2.0f) {
  return edge(box(p, g24({x0, y0}), g24({x1, y1}), r / 24.0f));
}
float round(V p, float x, float y, float r) { return ring(p, g24({x, y}), r / 24.0f, T); }
float spot(V p, float x, float y, float r = 1.35f) { return circle(p, g24({x, y}), r / 24.0f); }
// The part of a shape right of, above or below a coordinate.
float below(V p, float y) { return y / 24.0f - p.y; }
float above(V p, float y) { return p.y - y / 24.0f; }
float right_of(V p, float x) { return x / 24.0f - p.x; }

float sheet(V p) {  // a page with a folded corner
  return U(shape(p, {{14, 2.2f}, {5.4f, 2.2f}, {4.2f, 3.4f}, {4.2f, 20.6f}, {5.4f, 21.8f}, {18.6f, 21.8f}, {19.8f, 20.6f}, {19.8f, 8}}),
           line(p, {{14, 2.2f}, {14, 8}, {19.8f, 8}}));
}
// A part of an ellipse, `from` and `to` in turns, clockwise from the right.
float oval(V p, float x, float y, float rx, float ry, float from = 0, float to = 1) {
  Pts v;
  for (int i = 0; i <= 24; ++i) {
    const float a = (from + (to - from) * static_cast<float>(i) / 24.0f) * 6.28318531f;
    v.push_back({x + rx * std::cos(a), y + ry * std::sin(a)});
  }
  return line(p, v);
}
float padlock(V p) { return U(rect(p, 3.5f, 11, 20.5f, 21.8f), spot(p, 12, 16.4f, 1.5f)); }

const std::array<Sdf, static_cast<std::size_t>(Icon::Count)>& shapes() {
  static const std::array<Sdf, static_cast<std::size_t>(Icon::Count)> s = {
      // Folder
      [](V p) {
        return shape(p, {{3.2f, 20}, {2, 18.8f}, {2, 4.8f}, {3.2f, 3.6f}, {8.4f, 3.6f}, {11, 6.4f}, {20.8f, 6.4f}, {22, 7.6f}, {22, 18.8f}, {20.8f, 20}});
      },
      // FolderOpen
      [](V p) {
        return U(line(p, {{3.4f, 20}, {2, 18.8f}, {2, 4.8f}, {3.2f, 3.6f}, {8.4f, 3.6f}, {11, 6.4f}, {18.4f, 6.4f}, {19.6f, 7.6f}, {19.6f, 10.4f}}),
                 shape(p, {{6.6f, 10.4f}, {22.4f, 10.4f}, {19.2f, 20}, {3.4f, 20}}));
      },
      // File
      [](V p) { return U(sheet(p), U(line(p, {{8.4f, 12.8f}, {15.6f, 12.8f}}), line(p, {{8.4f, 16.8f}, {13.4f, 16.8f}}))); },
      // Cube (a leaf block)
      [](V p) {
        return U(shape(p, {{12, 2}, {21, 7}, {21, 17}, {12, 22}, {3, 17}, {3, 7}}), U(line(p, {{3, 7}, {12, 12}, {21, 7}}), line(p, {{12, 12}, {12, 22}})));
      },
      // Play (entry)
      [](V p) { return shape(p, {{6, 3.4f}, {20, 12}, {6, 20.6f}}); },
      // Library (shared)
      [](V p) { return U(U(line(p, {{4, 4}, {4, 20}}), line(p, {{8.6f, 8}, {8.6f, 20}})), U(line(p, {{13.2f, 6}, {13.2f, 20}}), line(p, {{17, 6}, {20.6f, 20}}))); },
      // Gear
      [](V p) {
        V c{0.5f, 0.5f};
        float d = circle(p, c, 0.285f);
        for (int i = 0; i < 8; ++i) {
          float a = static_cast<float>(i) * 3.14159265f / 4.0f + 0.3927f;
          V dir{std::cos(a), std::sin(a)};
          d = U(d, seg(p, c + dir * 0.26f, c + dir * 0.36f, 0.068f));
        }
        return U(edge(d), ring(p, c, 0.125f, T));
      },
      // Search
      [](V p) { return U(round(p, 10.6f, 10.6f, 7.2f), line(p, {{15.9f, 15.9f}, {21, 21}})); },
      // Layers (all levels)
      [](V p) {
        return U(shape(p, {{12, 2.6f}, {21.6f, 7.5f}, {12, 12.4f}, {2.4f, 7.5f}}),
                 U(line(p, {{2.4f, 12}, {12, 16.9f}, {21.6f, 12}}), line(p, {{2.4f, 16.5f}, {12, 21.4f}, {21.6f, 16.5f}})));
      },
      // Link
      [](V p) {
        auto chain = [&](V a, V b) { return std::fabs(seg(p, g24(a), g24(b), 0.0f) - 0.145f) - T; };
        return U(chain({5.8f, 14.6f}, {9.8f, 10.6f}), chain({14.2f, 13.4f}, {18.2f, 9.4f}));
      },
      // Undo
      [](V p) {
        return U(U(line(p, {{9, 14}, {4, 9}, {9, 4}}), line(p, {{4, 9}, {14.5f, 9}})),
                 U(I(round(p, 14.5f, 14.5f, 5.5f), right_of(p, 14.5f)), line(p, {{14.5f, 20}, {11, 20}})));
      },
      // Plus
      [](V p) { return U(line(p, {{12, 5}, {12, 19}}), line(p, {{5, 12}, {19, 12}})); },
      // Close
      [](V p) { return U(line(p, {{6, 6}, {18, 18}}), line(p, {{18, 6}, {6, 18}})); },
      // Check
      [](V p) { return line(p, {{4, 12.6f}, {9.4f, 18}, {20, 6.6f}}, false, 0.055f); },
      // Warning
      [](V p) {
        return U(shape(p, {{12, 3.2f}, {22, 20.6f}, {2, 20.6f}}), U(line(p, {{12, 9.4f}, {12, 13.6f}}), spot(p, 12, 17.2f)));
      },
      // Error
      [](V p) { return U(round(p, 12, 12, 9.6f), U(line(p, {{15, 9}, {9, 15}}), line(p, {{9, 9}, {15, 15}}))); },
      // Info
      [](V p) { return U(round(p, 12, 12, 9.6f), U(line(p, {{12, 11.6f}, {12, 16.4f}}), spot(p, 12, 7.8f))); },
      // Ticket
      [](V p) {
        float t = box(p, g24({2, 5.4f}), g24({22, 18.6f}), 0.07f);
        t = S(t, U(circle(p, g24({1.6f, 12}), 0.10f), circle(p, g24({22.4f, 12}), 0.10f)));
        return U(edge(t), U(U(line(p, {{14.6f, 8.2f}, {14.6f, 8.8f}}), line(p, {{14.6f, 11.7f}, {14.6f, 12.3f}})), line(p, {{14.6f, 15.2f}, {14.6f, 15.8f}})));
      },
      // Agent
      [](V p) {
        float head = U(rect(p, 4, 8.4f, 20, 20.4f, 2.6f), line(p, {{12, 8.4f}, {12, 4.2f}, {8.6f, 4.2f}}));
        float ears = U(line(p, {{1.8f, 13.6f}, {1.8f, 15.6f}}), line(p, {{22.2f, 13.6f}, {22.2f, 15.6f}}));
        return U(U(head, ears), U(line(p, {{9, 13}, {9, 15.4f}}), line(p, {{15, 13}, {15, 15.4f}})));
      },
      // Hammer
      [](V p) { return U(line(p, {{3.6f, 20.4f}, {13.2f, 10.8f}}, false, 0.06f), shape(p, {{9.6f, 7}, {14, 3}, {21, 10}, {17, 14.4f}})); },
      // Coins
      [](V p) { return U(round(p, 8.4f, 8.4f, 6), S(round(p, 15.4f, 15.4f, 6), circle(p, g24({8.4f, 8.4f}), 8.4f / 24.0f))); },
      // Changes (a branch)
      [](V p) {
        return U(U(round(p, 6, 18, 3), round(p, 18, 6, 3)), U(line(p, {{6, 3}, {6, 15}}), I(I(round(p, 9, 9, 9), right_of(p, 9)), below(p, 9))));
      },
      // Eye
      [](V p) {
        float lens = I(circle(p, g24({12, 19.6f}), 12.5f / 24.0f), circle(p, g24({12, 4.4f}), 12.5f / 24.0f));
        return U(edge(lens), round(p, 12, 12, 2.8f));
      },
      // Fit (corners)
      [](V p) {
        float d = 1e9f;
        for (V c : {V{3.4f, 3.4f}, V{20.6f, 3.4f}, V{3.4f, 20.6f}, V{20.6f, 20.6f}}) {
          float sx = c.x < 12 ? 5.4f : -5.4f, sy = c.y < 12 ? 5.4f : -5.4f;
          d = U(d, line(p, {{c.x + sx, c.y}, c, {c.x, c.y + sy}}));
        }
        return d;
      },
      // Home
      [](V p) {
        return U(shape(p, {{3, 10}, {12, 2.8f}, {21, 10}, {21, 19.8f}, {19.8f, 21}, {4.2f, 21}, {3, 19.8f}}), line(p, {{9, 21}, {9, 13}, {15, 13}, {15, 21}}));
      },
      // ArrowUp
      [](V p) { return U(line(p, {{12, 19.4f}, {12, 5}}), line(p, {{5, 12}, {12, 5}, {19, 12}})); },
      // Schema (a block leading to another)
      [](V p) {
        return U(U(rect(p, 2.8f, 2.8f, 10.8f, 10.8f), rect(p, 13.2f, 13.2f, 21.2f, 21.2f)), line(p, {{6.8f, 10.8f}, {6.8f, 16.2f}, {7.8f, 17.2f}, {13.2f, 17.2f}}));
      },
      // Code
      [](V p) {
        return U(U(line(p, {{16.6f, 17.6f}, {22.2f, 12}, {16.6f, 6.4f}}), line(p, {{7.4f, 6.4f}, {1.8f, 12}, {7.4f, 17.6f}})), line(p, {{13.8f, 4.4f}, {10.2f, 19.6f}}));
      },
      // Sliders (inspector)
      [](V p) {
        auto knob = [&](float y, float x) {
          return U(round(p, x, y, 2.2f), U(line(p, {{2.6f, y}, {x - 2.2f, y}}), line(p, {{x + 2.2f, y}, {21.4f, y}})));
        };
        return U(U(knob(5.4f, 15.5f), knob(12, 8.5f)), knob(18.6f, 14));
      },
      // Files (explorer)
      [](V p) {
        float front = box(p, g24({3, 7}), g24({15, 21.8f}), 2.0f / 24.0f);
        return U(S(rect(p, 8.4f, 2.2f, 20.8f, 17), front - 0.06f), edge(front));
      },
      // Wave (drift)
      [](V p) { return line(p, {{1.8f, 12}, {6, 12}, {9, 4}, {15, 20}, {18, 12}, {22.2f, 12}}); },
      // Dot
      [](V p) { return circle(p, {0.5f, 0.5f}, 0.21f); },
      // Pin (highlight kept, an instruction pinned)
      [](V p) {
        return U(shape(p, {{5, 16.6f}, {19, 16.6f}, {18.4f, 14.4f}, {15.4f, 12.2f}, {15, 6.2f}, {16.8f, 4.2f}, {16.8f, 2.4f}, {7.2f, 2.4f}, {7.2f, 4.2f}, {9, 6.2f}, {8.6f, 12.2f}, {5.6f, 14.4f}}),
                 line(p, {{12, 16.6f}, {12, 22}}));
      },
      // Card (KSL card)
      [](V p) {
        return U(rect(p, 2.6f, 3.8f, 21.4f, 20.2f), U(line(p, {{6.8f, 9}, {17.2f, 9}}), U(line(p, {{6.8f, 12.6f}, {14.4f, 12.6f}}), line(p, {{6.8f, 16.2f}, {11.2f, 16.2f}}))));
      },
      // Stop (a square)
      [](V p) { return rect(p, 5, 5, 19, 19); },
      // Trash
      [](V p) {
        float can = U(line(p, {{3, 6}, {21, 6}}), line(p, {{5, 6}, {6, 20.6f}, {7.2f, 21.8f}, {16.8f, 21.8f}, {18, 20.6f}, {19, 6}}));
        return U(U(can, line(p, {{8.4f, 6}, {8.4f, 2.8f}, {15.6f, 2.8f}, {15.6f, 6}})), U(line(p, {{10, 11}, {10, 17}}), line(p, {{14, 11}, {14, 17}})));
      },
      // Send (paper plane)
      [](V p) { return U(shape(p, {{3, 3.4f}, {21.6f, 12}, {3, 20.6f}, {6.2f, 12}}), line(p, {{6.2f, 12}, {14, 12}})); },
      // Chat (speech bubble with lines)
      [](V p) {
        float b = U(box(p, g24({2.6f, 3}), g24({21.4f, 17.4f}), 2.2f / 24.0f), poly(p, {g24({3.2f, 14}), g24({10, 16}), g24({3.2f, 21.8f})}));
        return U(edge(b), U(line(p, {{7.4f, 8.4f}, {16.6f, 8.4f}}), line(p, {{7.4f, 12.2f}, {13, 12.2f}})));
      },
      // Copy (two sheets)
      [](V p) {
        float front = box(p, g24({8.4f, 8.4f}), g24({21.6f, 21.6f}), 2.0f / 24.0f);
        return U(S(rect(p, 2.4f, 2.4f, 15.6f, 15.6f), front - 0.06f), edge(front));
      },
      // Windows (a window with panes)
      [](V p) { return U(rect(p, 2.4f, 3.6f, 21.6f, 20.4f), U(line(p, {{2.4f, 8.8f}, {21.6f, 8.8f}}), line(p, {{10, 8.8f}, {10, 20.4f}}))); },
      // Pencil
      [](V p) { return U(shape(p, {{17, 2.6f}, {21.4f, 7}, {7.6f, 20.8f}, {2.4f, 21.6f}, {3.2f, 16.4f}}), line(p, {{14.2f, 5.4f}, {18.6f, 9.8f}})); },
      // Bolt (Auto)
      [](V p) { return shape(p, {{13.2f, 2}, {3.8f, 13.8f}, {11.4f, 13.8f}, {10.8f, 22}, {20.2f, 10.2f}, {12.6f, 10.2f}}); },
      // ChevronRight
      [](V p) { return line(p, {{9, 5.4f}, {15.6f, 12}, {9, 18.6f}}); },
      // ChevronDown
      [](V p) { return line(p, {{5.4f, 9}, {12, 15.6f}, {18.6f, 9}}); },
      // Ghost (a dashed block: preview of a change)
      [](V p) {
        float gaps = U(U(box(p, {0.30f, 0.0f}, {0.40f, 1.0f}), box(p, {0.60f, 0.0f}, {0.70f, 1.0f})), box(p, {0.0f, 0.45f}, {1.0f, 0.55f}));
        return S(rect(p, 2.4f, 4.4f, 21.6f, 19.6f, 2.4f), gaps);
      },
      // Float (a window over another one: a floating tile)
      [](V p) {
        float front = box(p, g24({8.4f, 10}), g24({22, 21.6f}), 2.0f / 24.0f);
        return U(S(rect(p, 2, 2.6f, 15.6f, 14.4f), front - 0.06f), U(edge(front), line(p, {{8.4f, 14}, {22, 14}})));
      },
      // PopOut (an arrow leaving a box: a window of its own on the desktop)
      [](V p) {
        return U(line(p, {{18, 13}, {18, 19.6f}, {16.6f, 21}, {4.4f, 21}, {3, 19.6f}, {3, 7.4f}, {4.4f, 6}, {11, 6}}),
                 U(line(p, {{15, 3}, {21, 3}, {21, 9}}), line(p, {{10.4f, 13.6f}, {21, 3}})));
      },
      // Dock (a window with a pane at its right edge: a tile in the layout)
      [](V p) { return U(rect(p, 2.8f, 3.6f, 21.2f, 20.4f), U(line(p, {{14.6f, 3.6f}, {14.6f, 20.4f}}), line(p, {{17.4f, 8}, {18.4f, 8}}))); },
      // Sketch (a pencil and the line it draws: the prototype)
      [](V p) {
        return U(shape(p, {{8.2f, 12.2f}, {17.4f, 3}, {21, 6.6f}, {11.8f, 15.8f}, {7.2f, 16.8f}}), line(p, {{2.4f, 20.8f}, {7, 20.8f}, {10.4f, 19.2f}, {14, 21.2f}, {21.4f, 20.8f}}));
      },
      // Corner (two blocks joined by a line with right angles)
      [](V p) {
        return U(U(rect(p, 1.6f, 3, 8.6f, 9.6f), rect(p, 15.4f, 14.4f, 22.4f, 21)), line(p, {{8.6f, 6.2f}, {12, 6.2f}, {12, 17.8f}, {15.4f, 17.8f}}));
      },
      // Focus (arrows to two corners: the schema over the whole window)
      [](V p) {
        return U(U(line(p, {{14.6f, 3}, {21, 3}, {21, 9.4f}}), line(p, {{21, 3}, {14, 10}})), U(line(p, {{9.4f, 21}, {3, 21}, {3, 14.6f}}), line(p, {{3, 21}, {10, 14}})));
      },
      // Lock (a padlock, its shackle closed)
      [](V p) { return U(padlock(p), U(I(round(p, 12, 7.2f, 4.8f), above(p, 7.2f)), U(line(p, {{7.2f, 7.2f}, {7.2f, 11}}), line(p, {{16.8f, 7.2f}, {16.8f, 11}})))); },
      // Unlock (the shackle raised, open on the right)
      [](V p) { return U(padlock(p), U(I(round(p, 12, 6.8f, 4.8f), above(p, 6.8f)), line(p, {{7.2f, 6.8f}, {7.2f, 11}}))); },
      // Terminal
      [](V p) { return U(rect(p, 2.4f, 3.6f, 21.6f, 20.4f), U(line(p, {{6.6f, 8.6f}, {10, 12}, {6.6f, 15.4f}}), line(p, {{12.4f, 15.6f}, {17, 15.6f}}))); },
      // Refresh
      [](V p) {
        float upper = I(round(p, 12, 12, 8.8f), above(p, 9.4f));
        float lower = I(round(p, 12, 12, 8.8f), below(p, 14.6f));
        return U(U(upper, lower), U(line(p, {{21, 3.2f}, {21, 9.2f}, {15, 9.2f}}), line(p, {{3, 20.8f}, {3, 14.8f}, {9, 14.8f}})));
      },
      // PanelLeft
      [](V p) { return U(rect(p, 2.8f, 3.6f, 21.2f, 20.4f), line(p, {{9.2f, 3.6f}, {9.2f, 20.4f}})); },
      // PanelBottom
      [](V p) { return U(rect(p, 2.8f, 3.6f, 21.2f, 20.4f), line(p, {{2.8f, 14.6f}, {21.2f, 14.6f}})); },
      // PanelRight
      [](V p) { return U(rect(p, 2.8f, 3.6f, 21.2f, 20.4f), line(p, {{14.8f, 3.6f}, {14.8f, 20.4f}})); },
      // User
      [](V p) { return U(round(p, 12, 7.4f, 4.2f), U(I(round(p, 12, 21.6f, 7.8f), above(p, 20.4f)), line(p, {{4.4f, 20.4f}, {4.4f, 20.8f}}))); },
      // Minus
      [](V p) { return line(p, {{5, 12}, {19, 12}}); },
      // Flask (tests)
      [](V p) {
        return U(line(p, {{8.4f, 2.8f}, {15.6f, 2.8f}}),
                 U(line(p, {{9.8f, 2.8f}, {9.8f, 9.4f}, {4, 19.4f}, {5.4f, 21.4f}, {18.6f, 21.4f}, {20, 19.4f}, {14.2f, 9.4f}, {14.2f, 2.8f}}), line(p, {{7.2f, 15}, {16.8f, 15}})));
      },
      // Chip
      [](V p) {
        float d = U(rect(p, 5.2f, 5.2f, 18.8f, 18.8f), rect(p, 9.4f, 9.4f, 14.6f, 14.6f, 1));
        for (float x : {9.2f, 14.8f}) {
          d = U(d, U(U(line(p, {{x, 1.8f}, {x, 5}}), line(p, {{x, 19}, {x, 22.2f}})), U(line(p, {{1.8f, x}, {5, x}}), line(p, {{19, x}, {22.2f, x}}))));
        }
        return d;
      },
      // FilePlus
      [](V p) { return U(sheet(p), U(line(p, {{12, 11}, {12, 17.4f}}), line(p, {{8.8f, 14.2f}, {15.2f, 14.2f}}))); },
      // CheckCircle (filled)
      [](V p) { return S(circle(p, {0.5f, 0.5f}, 0.43f), line(p, {{7.4f, 12.4f}, {10.8f, 15.8f}, {16.8f, 8.8f}}, false, 0.055f)); },
      // Clock
      [](V p) { return U(round(p, 12, 12, 9.6f), line(p, {{12, 6.6f}, {12, 12}, {15.8f, 14.2f}})); },
      // Keyboard
      [](V p) {
        float d = U(rect(p, 1.8f, 5, 22.2f, 19), line(p, {{8, 15}, {16, 15}}));
        for (float x : {6.2f, 10.1f, 13.9f, 17.8f}) d = U(d, spot(p, x, 9.6f, 1.1f));
        return d;
      },
      // Book
      [](V p) { return U(rect(p, 4.2f, 2.4f, 19.8f, 21.6f), line(p, {{4.2f, 17.2f}, {19.8f, 17.2f}})); },
      // Arrange (blocks in even rows)
      [](V p) {
        return U(U(rect(p, 2.8f, 2.8f, 10, 10), rect(p, 14, 2.8f, 21.2f, 10)), U(rect(p, 2.8f, 14, 10, 21.2f), rect(p, 14, 14, 21.2f, 21.2f)));
      },
      // Moon (the dark theme)
      [](V p) { return edge(S(circle(p, g24({11.4f, 12.6f}), 9.2f / 24.0f), circle(p, g24({16.4f, 7.6f}), 7.6f / 24.0f))); },
      // Sun (the light theme)
      [](V p) {
        float d = round(p, 12, 12, 4.4f);
        for (int i = 0; i < 8; ++i) {
          const float a = static_cast<float>(i) * 0.78539816f, x = std::cos(a), y = std::sin(a);
          d = U(d, line(p, {{12 + x * 8.2f, 12 + y * 8.2f}, {12 + x * 10.4f, 12 + y * 10.4f}}));
        }
        return d;
      },
      // Import (into a tray)
      [](V p) { return U(U(line(p, {{12, 3}, {12, 14.6f}}), line(p, {{7, 9.8f}, {12, 14.8f}, {17, 9.8f}})), line(p, {{3, 14}, {3, 20.6f}, {21, 20.6f}, {21, 14}})); },
      // ArrowLeft
      [](V p) { return U(line(p, {{19.4f, 12}, {5, 12}}), line(p, {{12, 5}, {5, 12}, {12, 19}})); },
      // Sparkle (AI): a star of four rays and a small one beside it
      [](V p) {
        return U(shape(p, {{9.6f, 4.4f}, {11.7f, 10.3f}, {17.6f, 12.4f}, {11.7f, 14.5f}, {9.6f, 20.4f}, {7.5f, 14.5f}, {1.6f, 12.4f}, {7.5f, 10.3f}}),
                 U(line(p, {{19, 2.6f}, {19, 7.8f}}), line(p, {{16.4f, 5.2f}, {21.6f, 5.2f}})));
      },
      // Key
      [](V p) { return U(round(p, 7.4f, 16.6f, 4.8f), U(line(p, {{10.9f, 13.1f}, {20.8f, 3.2f}}), line(p, {{15.4f, 8.6f}, {19, 12.2f}}))); },
      // Shield
      [](V p) { return shape(p, {{12, 2.4f}, {20.2f, 5.4f}, {20.2f, 11.6f}, {18, 17}, {12, 21.6f}, {6, 17}, {3.8f, 11.6f}, {3.8f, 5.4f}}); },
      // Database (a drum)
      [](V p) {
        return U(U(oval(p, 12, 5.6f, 8.6f, 3.2f), U(line(p, {{3.4f, 5.6f}, {3.4f, 18.4f}}), line(p, {{20.6f, 5.6f}, {20.6f, 18.4f}}))),
                 U(oval(p, 12, 12, 8.6f, 3.2f, 0, 0.5f), oval(p, 12, 18.4f, 8.6f, 3.2f, 0, 0.5f)));
      },
      // Flag
      [](V p) { return U(line(p, {{5, 21.8f}, {5, 2.8f}}), line(p, {{5, 3.8f}, {19.8f, 3.8f}, {16.2f, 8.9f}, {19.8f, 14}, {5, 14}})); },
      // Gauge (how much, how fast)
      [](V p) { return U(oval(p, 12, 14.6f, 9.6f, 9.6f, 0.44f, 1.06f), U(line(p, {{12, 14.6f}, {16.6f, 9.2f}}), spot(p, 12, 14.6f, 1.8f))); },
      // Gamepad
      [](V p) {
        return U(rect(p, 1.8f, 6, 22.2f, 18.6f, 5), U(U(line(p, {{5.8f, 12.3f}, {10.6f, 12.3f}}), line(p, {{8.2f, 9.9f}, {8.2f, 14.7f}})), U(spot(p, 15, 13.8f), spot(p, 18.2f, 10.8f))));
      },
      // Globe
      [](V p) { return U(round(p, 12, 12, 9.6f), U(line(p, {{2.4f, 12}, {21.6f, 12}}), oval(p, 12, 12, 4.2f, 9.6f))); },
      // Near (almost the same)
      [](V p) {
        const auto wave = [&](float y) { return line(p, {{3.4f, y + 1.6f}, {5.6f, y - 0.8f}, {8.6f, y - 1.2f}, {15.4f, y + 1.2f}, {18.4f, y + 0.8f}, {20.6f, y - 1.6f}}, false, 0.055f); };
        return U(wave(8.6f), wave(15.4f));
      },
      // Bookmark (saved)
      [](V p) { return line(p, {{6, 3}, {18, 3}, {18, 21.4f}, {12, 16.4f}, {6, 21.4f}}, true); },
      // Archive (a box with a lid)
      [](V p) { return U(rect(p, 2.6f, 3.6f, 21.4f, 8.6f, 1.2f), U(line(p, {{4.6f, 8.6f}, {4.6f, 20.4f}, {19.4f, 20.4f}, {19.4f, 8.6f}}), line(p, {{9.8f, 12.8f}, {14.2f, 12.8f}}))); },
  };
  return s;
}

struct GlyphSet {
  int size = 0;
  std::array<int, static_cast<std::size_t>(Icon::Count)> rects{};
};
std::vector<GlyphSet> g_sets;

}  // namespace

const char* icon(Icon i) {
  static std::array<std::string, static_cast<std::size_t>(Icon::Count)> text = [] {
    std::array<std::string, static_cast<std::size_t>(Icon::Count)> t;
    for (std::size_t k = 0; k < t.size(); ++k) {
      unsigned cp = 0xE000u + static_cast<unsigned>(k);
      t[k] = {static_cast<char>(0xE0 | (cp >> 12)), static_cast<char>(0x80 | ((cp >> 6) & 0x3F)), static_cast<char>(0x80 | (cp & 0x3F))};
    }
    return t;
  }();
  return text[static_cast<std::size_t>(i)].c_str();
}

std::string with_icon(Icon i, const std::string& text) { return std::string(icon(i)) + "  " + text; }

void add_icon_glyphs(ImFont* font, float size_px) {
  GlyphSet set;
  set.size = std::max(8, static_cast<int>(std::lround(size_px * 0.92f)));
  float off_y = std::round((size_px - static_cast<float>(set.size)) * 0.5f + size_px * 0.06f);
  for (std::size_t k = 0; k < set.rects.size(); ++k) {
    set.rects[k] = ImGui::GetIO().Fonts->AddCustomRectFontGlyph(font, static_cast<ImWchar>(0xE000 + k), set.size, set.size,
                                                               static_cast<float>(set.size) + 1.0f, ImVec2(0.0f, off_y));
  }
  g_sets.push_back(set);
}

void rasterize_icon_glyphs() {
  auto* atlas = ImGui::GetIO().Fonts;
  unsigned char* pixels = nullptr;
  int w = 0;
  int h = 0;
  atlas->GetTexDataAsRGBA32(&pixels, &w, &h);
  if (pixels == nullptr) return;
  for (const auto& set : g_sets) {
  const float n = static_cast<float>(set.size);
  for (std::size_t k = 0; k < set.rects.size(); ++k) {
    const auto* r = atlas->GetCustomRectByIndex(set.rects[k]);
    const auto& sdf = shapes()[k];
    for (int y = 0; y < r->Height; ++y) {
      for (int x = 0; x < r->Width; ++x) {
        // Distance at the pixel center, in pixels; 1-pixel wide anti-aliased edge.
        V p{(static_cast<float>(x) + 0.5f) / n, (static_cast<float>(y) + 0.5f) / n};
        float d = sdf(p) * n;
        float a = std::clamp(0.5f - d, 0.0f, 1.0f);
        unsigned char* px = pixels + (static_cast<std::size_t>(r->Y + y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(r->X + x)) * 4;
        px[0] = px[1] = px[2] = 255;
        px[3] = static_cast<unsigned char>(std::lround(a * 255.0f));
      }
    }
  }
  }
}

}  // namespace kk::gui
