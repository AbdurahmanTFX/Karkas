#include "markdown_view.hpp"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <string_view>
#include <vector>

#include "icons.hpp"
#include "theme.hpp"

namespace kk::gui {

namespace md = core::md;

namespace {

const ImU32& kDim = theme::kTextMuted;
const ImU32& kHeading = theme::kText;
const ImU32& kLinkNote = theme::kAccentSoft;
const ImU32& kLinkOut = theme::kAccentSoft;
const ImU32& kLinkNowhere = theme::kTextMuted;
const ImU32& kCodeFg = theme::kOrange;
const ImU32& kBlockBg = theme::kEditorBg;
const ImU32& kBorder = theme::kBorder;
const ImU32& kHeaderBg = theme::kTitleBg;
const ImU32& kQuoteBar = theme::kBorderStrong;

ImU32 code_bg() { return theme::with_alpha(theme::kLift, 0.063f); }

int utf8_len(char c) {
  auto u = static_cast<unsigned char>(c);
  return u < 0x80 ? 1 : (u >> 5) == 6 ? 2 : (u >> 4) == 14 ? 3 : (u >> 3) == 30 ? 4 : 1;
}

struct Hit {
  ImVec2 a, b;
  const md::Run* run;
};

struct View {
  ImDrawList* dl = nullptr;
  float scale = 1.0f;  // the current font's size over its size in the atlas
  float clip_top = 0, clip_bottom = 0;
  const void* hot = nullptr;  // the link under the mouse in the last frame
  const MdLinkKind* kind = nullptr;
  const MdImageFn* image = nullptr;
  ImU32 text = 0;
  std::vector<Hit> hits;
  struct Span {
    float top, bottom;
    int line;
  };
  std::vector<Span> spans;

  [[nodiscard]] float size(const ImFont* f) const { return f->FontSize * scale; }
  [[nodiscard]] float width(ImFont* f, const char* b, const char* e) const { return f->CalcTextSizeA(size(f), FLT_MAX, 0.0f, b, e).x; }
  [[nodiscard]] bool visible(float y0, float y1) const { return y1 >= clip_top && y0 <= clip_bottom; }
};

struct Look {
  ImFont* font = nullptr;
  ImU32 color = 0;
  bool strike = false;
  bool code = false;
  bool link = false;
};

Look look_of(const View& v, const md::Run& r, ImFont* base, ImU32 base_color, bool heading) {
  Look l;
  l.strike = r.strike;
  l.code = r.code;
  l.link = !r.href.empty();
  if (r.code) {
    l.font = theme::mono_font();
  } else if (r.image) {
    l.font = theme::ui_font();
  } else if (heading) {
    l.font = base;
  } else {
    l.font = r.bold || r.italic ? theme::md_font(r.bold, r.italic) : base;
  }
  l.color = r.code ? kCodeFg : base_color;
  if (l.link) {
    int k = r.image ? (v.image != nullptr && *v.image ? kMdNowhere : kMdOut) : (v.kind != nullptr && *v.kind) ? (*v.kind)(r.href, r.wiki) : kMdOut;
    l.color = k == kMdNote ? kLinkNote : k == kMdOut ? kLinkOut : kLinkNowhere;
  }
  if (r.strike && !l.link) l.color = kDim;
  return l;
}

// One piece of a run on a line: [b, e) at x, `deco` wide up to the end of its word, `full` with the
// spaces after it.
void put(View& v, const Look& lk, const md::Run& r, const char* b, const char* e, float x, float y, float lh, float deco, float full) {
  float fs = v.size(lk.font);
  float ty = y + (lh - fs) * 0.5f;
  if (lk.link) v.hits.push_back({ImVec2(x, y), ImVec2(x + full, y + lh), &r});
  if (!v.visible(y, y + lh)) return;
  if (lk.code) v.dl->AddRectFilled(ImVec2(x - 2, ty - 1), ImVec2(x + deco + 2, ty + fs + 1), code_bg(), 3.0f);
  v.dl->AddText(lk.font, fs, ImVec2(x, ty), lk.color, b, e);
  if (lk.strike) v.dl->AddLine(ImVec2(x, ty + fs * 0.55f), ImVec2(x + deco, ty + fs * 0.55f), lk.color);
  if (lk.link && v.hot == &r) v.dl->AddLine(ImVec2(x, ty + fs + 1), ImVec2(x + full, ty + fs + 1), lk.color);
}

struct Flow {
  float bottom = 0;  // below the last line
  float right = 0;   // the right end of the longest line
  float word = 0;    // the longest word, when each stands in its line whole
  int lines = 1;
};

// Lays the runs out from x0 within `w`, the first line at y (drawn when `draw`).
Flow flow(View& v, const std::vector<md::Run>& runs, ImFont* base, ImU32 color, float x0, float w, float y, bool heading,
          bool draw) {
  float lh = v.size(base) * 1.4f;
  Flow out;
  out.right = x0;
  float x = x0;
  bool line_empty = true;
  bool after_image = false;  // the last thing laid out was an image on lines of its own
  float word = 0;            // the word that ends at x
  auto new_line = [&] {
    x = x0;
    y += lh;
    line_empty = true;
    word = 0;
    ++out.lines;
  };
  for (const auto& r : runs) {
    if (r.text == "\n") {
      if (!after_image) new_line();  // the break after an image is the image's own
      after_image = false;
      continue;
    }
    // An image that can be drawn takes lines of its own: as wide as asked ("|300") or as its file, never
    // wider than the text (docs/adr/0041).
    bool broken = false;  // an image whose file is missing or unreadable: its text with a warning sign
    if (r.image && v.image != nullptr && *v.image) {
      MdImage im = (*v.image)(r);
      broken = im.state == MdImage::State::Missing || im.state == MdImage::State::Failed;
      if (im.state == MdImage::State::Ready || im.state == MdImage::State::Loading) {
        if (!line_empty) new_line();
        bool ready = im.state == MdImage::State::Ready && im.w > 0 && im.h > 0;
        float want = r.width > 0 ? static_cast<float>(r.width) * v.scale : ready ? im.w * v.scale : std::min(w, 320.0f * v.scale);
        float dw = std::max(8.0f, std::min(want, w));
        float dh = ready ? dw * im.h / im.w : std::min(dw * 0.5f, 160.0f * v.scale);
        float top = y + lh * 0.15f;
        if (draw) {
          if (v.visible(top, top + dh)) {
            if (ready) {
              v.dl->AddImageRounded(im.tex, ImVec2(x0, top), ImVec2(x0 + dw, top + dh), ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, 3.0f);
            } else {
              v.dl->AddRectFilled(ImVec2(x0, top), ImVec2(x0 + dw, top + dh), code_bg(), 3.0f);
              v.dl->AddText(theme::ui_font(), v.size(theme::ui_font()), ImVec2(x0 + 8, top + 6), kDim, "…");
            }
          }
          v.hits.push_back({ImVec2(x0, top), ImVec2(x0 + dw, top + dh), &r});
        }
        out.right = std::max(out.right, x0 + dw);
        y = top + dh + lh * 0.15f;
        x = x0;
        line_empty = true;
        after_image = true;
        word = 0;
        ++out.lines;
        continue;
      }
    }
    after_image = false;
    Look lk = look_of(v, r, base, color, heading);
    std::string shown = r.image ? std::string(icon(broken ? Icon::Warning : Icon::File)) + " " + (r.text.empty() ? r.href : r.text) : r.text;
    const char* s = shown.data();
    const char* end = s + shown.size();
    while (s < end) {
      const char* we = s;  // the word, then the spaces after it
      while (we < end && *we != ' ' && *we != '\t') ++we;
      const char* se = we;
      while (se < end && (*se == ' ' || *se == '\t')) ++se;
      if (line_empty && s == we) {  // spaces at the start of a line go
        s = se;
        continue;
      }
      float ww = v.width(lk.font, s, we);
      if (!line_empty && x + ww > x0 + w) {
        new_line();
        continue;
      }
      if (line_empty && ww > w) {  // a word wider than the line: as much of it as fits
        const char* cut = s;
        float cw = 0;
        while (cut < we) {
          const char* next = std::min(we, cut + utf8_len(*cut));
          float tw = v.width(lk.font, s, next);
          if (tw > w && cut > s) break;
          cut = next;
          cw = tw;
        }
        if (draw) put(v, lk, r, s, cut, x, y, lh, cw, cw);
        out.right = std::max(out.right, x + cw);
        s = cut;
        new_line();
        continue;
      }
      word += ww;  // it may have begun in another look
      out.word = std::max(out.word, word);
      if (se != we) word = 0;
      float pw = v.width(lk.font, s, se);
      if (draw) put(v, lk, r, s, se, x, y, lh, ww, pw);
      out.right = std::max(out.right, x + ww);
      x += pw;
      line_empty = false;
      s = se;
    }
  }
  out.bottom = after_image && line_empty ? y : y + lh;
  return out;
}

// Code and front matter: monospaced lines on a box, long lines wrapped at the box's edge.
float code_box(View& v, const md::Block& b, float x0, float w, float y, ImU32 color) {
  ImFont* f = theme::mono_font();
  float fs = v.size(f);
  float lh = fs * 1.35f;
  float pad = fs * 0.6f;
  float inner = std::max(w - 2 * pad, fs * 4);
  std::vector<std::pair<const char*, const char*>> rows;
  const char* s = b.code.data();
  const char* end = s + b.code.size();
  while (true) {
    const char* le = std::find(s, end, '\n');
    if (s == le) rows.emplace_back(s, s);
    for (const char* p = s; p < le;) {  // the line, cut where it does not fit
      const char* q = p;
      while (q < le) {
        const char* next = std::min(le, q + utf8_len(*q));
        if (v.width(f, p, next) > inner && q > p) break;
        q = next;
      }
      rows.emplace_back(p, q);
      p = q;
    }
    if (le == end) break;
    s = le + 1;
  }
  float h = static_cast<float>(rows.size()) * lh + 2 * pad;
  if (v.visible(y, y + h)) {
    v.dl->AddRectFilled(ImVec2(x0, y), ImVec2(x0 + w, y + h), kBlockBg, 4.0f);
    v.dl->AddRect(ImVec2(x0, y), ImVec2(x0 + w, y + h), kBorder, 4.0f);
    if (!b.lang.empty()) {
      float lw = v.width(f, b.lang.data(), b.lang.data() + b.lang.size());
      v.dl->AddText(f, fs * 0.85f, ImVec2(x0 + w - lw - pad, y + pad * 0.4f), kDim, b.lang.c_str());
    }
  }
  float ty = y + pad;
  for (const auto& [rb, re] : rows) {
    if (v.visible(ty, ty + lh)) v.dl->AddText(f, fs, ImVec2(x0 + pad, ty + (lh - fs) * 0.5f), color, rb, re);
    ty += lh;
  }
  return y + h;
}

// How wide words are: on one line, and the longest of them.
struct Widths {
  float line = 0, word = 0;
};
// The widths of a table's columns in the room `w`: each on one line, else its longest word and a share of the rest, else all shrunk to the
// room there is, none under `least`.
std::vector<float> column_widths(const std::vector<Widths>& columns, float w, float least) {
  Widths all;
  for (const auto& c : columns) all = {.line = all.line + c.line, .word = all.word + c.word};
  std::vector<float> out;
  for (const auto& c : columns) {
    float width = c.line;
    if (all.word > w) width = std::max(least, std::floor(c.word * w / all.word));
    else if (all.line > w) width = c.word + std::floor((w - all.word) * (c.line - c.word) / (all.line - all.word));
    out.push_back(width);
  }
  return out;
}

float table(View& v, const md::Block& b, float x0, float w, float y) {
  std::size_t cols = b.align.size();
  if (cols == 0 || b.rows.empty()) return y;
  ImFont* body = theme::ui_font();
  ImFont* head = theme::md_font(true, false);
  float em = v.size(body);
  float pad = em * 0.5f;
  std::vector<Widths> most(cols);  // of the cells of a column, with the space around the words
  for (std::size_t c = 0; c < cols; ++c) {
    for (std::size_t r = 0; r < b.rows.size(); ++r) {
      if (c >= b.rows[r].size()) continue;
      const auto f = flow(v, b.rows[r][c], r == 0 ? head : body, v.text, 0, 1e9f, 0, false, false);
      most[c] = {.line = std::max(most[c].line, f.right), .word = std::max(most[c].word, f.word)};
    }
    // A pixel more: rounding must not wrap the widest cell.
    most[c] = {.line = std::ceil(most[c].line) + 1 + 2 * pad, .word = std::ceil(most[c].word) + 1 + 2 * pad};
  }
  const auto cw = column_widths(most, w, em * 3);
  float tw = 0;
  for (float c : cw) tw += c;
  float top = y;
  for (std::size_t r = 0; r < b.rows.size(); ++r) {
    ImFont* f = r == 0 ? head : body;
    float row_h = 0;
    for (std::size_t c = 0; c < cols; ++c) {
      auto fl = flow(v, b.rows[r][c], f, v.text, 0, cw[c] - 2 * pad, 0, false, false);
      row_h = std::max(row_h, fl.bottom);
    }
    row_h += pad;
    if (r == 0 && v.visible(y, y + row_h)) v.dl->AddRectFilled(ImVec2(x0, y), ImVec2(x0 + tw, y + row_h), kHeaderBg);
    float x = x0;
    for (std::size_t c = 0; c < cols; ++c) {
      float inner = cw[c] - 2 * pad;
      float shift = 0;
      if (b.align[c] != 0 && b.align[c] != 'l') {
        const float spare = inner - flow(v, b.rows[r][c], f, v.text, 0, 1e9f, 0, false, false).right;  // below zero when it needs several lines
        shift = b.align[c] == 'r' ? spare : spare * 0.5f;
      }
      flow(v, b.rows[r][c], f, r == 0 ? kHeading : v.text, x + pad + std::max(0.0f, shift), inner, y + pad * 0.5f, false, true);
      x += cw[c];
    }
    y += row_h;
    if (r + 1 < b.rows.size() && v.visible(y - 1, y + 1)) v.dl->AddLine(ImVec2(x0, y), ImVec2(x0 + tw, y), kBorder);
  }
  if (v.visible(top, y)) {
    v.dl->AddRect(ImVec2(x0, top), ImVec2(x0 + tw, y), kBorder);
    float x = x0;
    for (std::size_t c = 0; c + 1 < cols; ++c) {
      x += cw[c];
      v.dl->AddLine(ImVec2(x, top), ImVec2(x, y), kBorder);
    }
  }
  return y;
}

// The box of a task item, checked or not.
void task_box(View& v, float x, float y, float s, bool done) {
  ImVec2 a(x, y);
  ImVec2 b(x + s, y + s);
  if (done) {
    v.dl->AddRectFilled(a, b, theme::kAccent, 3.0f);
    ImVec2 pts[3] = {ImVec2(x + s * 0.22f, y + s * 0.52f), ImVec2(x + s * 0.42f, y + s * 0.72f), ImVec2(x + s * 0.78f, y + s * 0.3f)};
    v.dl->AddPolyline(pts, 3, IM_COL32_WHITE, ImDrawFlags_None, std::max(1.5f, s * 0.12f));
  } else {
    v.dl->AddRect(a, b, kDim, 3.0f, ImDrawFlags_None, 1.2f);
  }
}

}  // namespace

std::optional<MdClick> markdown_view(const char* id, const std::vector<md::Block>& doc, const MdLinkKind& kind, std::size_t max_blocks,
                                     float max_width, const MdImageFn& image) {
  ImGui::PushID(id);
  ImGuiStorage* store = ImGui::GetStateStorage();
  const ImGuiID hot_key = ImGui::GetID("##hot");
  View v;
  v.dl = ImGui::GetWindowDrawList();
  v.scale = ImGui::GetFontSize() / ImGui::GetFont()->FontSize;
  v.clip_top = ImGui::GetCurrentWindow()->ClipRect.Min.y;
  v.clip_bottom = ImGui::GetCurrentWindow()->ClipRect.Max.y;
  v.hot = store->GetVoidPtr(hot_key);
  v.kind = &kind;
  v.image = &image;
  v.text = ImGui::GetColorU32(ImGuiCol_Text);
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  float avail = ImGui::GetContentRegionAvail().x;
  if (max_width > 0) avail = std::min(avail, max_width);
  const float w = std::max(40.0f, avail);
  ImFont* body = theme::ui_font();
  const float em = v.size(body);
  const float quote_step = em * 0.9f;
  float y = origin.y;
  const md::Block* prev = nullptr;
  float prev_bottom = y;
  std::size_t shown = 0;
  for (const auto& b : doc) {
    if (shown++ >= max_blocks) {
      v.dl->AddText(body, em, ImVec2(origin.x, y + em * 0.3f), kDim, "…");
      y += em * 1.6f;
      break;
    }
    float gap = 0;
    if (prev != nullptr) {
      gap = b.kind == md::Kind::Heading ? (b.level <= 2 ? em * 0.9f : em * 0.7f)
            : (b.kind == md::Kind::Item && prev->kind == md::Kind::Item) ? em * 0.12f
                                                                          : em * 0.55f;
    }
    float top = y + gap;
    float x0 = origin.x + static_cast<float>(b.quote) * quote_step + static_cast<float>(b.depth) * em * 1.4f;
    float bw = std::max(em * 4, origin.x + w - x0);
    ImU32 text = b.quote > 0 ? theme::kTextMuted : v.text;
    float bottom = top;
    switch (b.kind) {
      case md::Kind::Paragraph: bottom = flow(v, b.runs, body, text, x0, bw, top, false, true).bottom; break;
      case md::Kind::Heading: {
        ImFont* hf = theme::md_heading_font(b.level);
        bottom = flow(v, b.runs, hf, kHeading, x0, bw, top, true, true).bottom;
        if (b.level <= 2) {
          bottom += em * 0.2f;
          if (v.visible(bottom - 1, bottom + 1)) v.dl->AddLine(ImVec2(x0, bottom), ImVec2(x0 + bw, bottom), kBorder);
          bottom += em * 0.15f;
        }
        break;
      }
      case md::Kind::Item: {
        float lh = em * 1.4f;
        bool ordered = b.marker != "-";
        float mw = em * 1.3f;
        if (ordered) mw = std::max(mw, v.width(body, b.marker.data(), b.marker.data() + b.marker.size()) + em * 0.45f);
        if (b.task >= 0) mw = em * 1.45f;
        if (v.visible(top, top + lh)) {
          if (b.task >= 0) {
            float s = em * 0.82f;
            task_box(v, x0 + em * 0.05f, top + (lh - s) * 0.5f, s, b.task == 1);
          } else if (ordered) {
            float mwid = v.width(body, b.marker.data(), b.marker.data() + b.marker.size());
            v.dl->AddText(body, em, ImVec2(x0 + mw - em * 0.35f - mwid, top + (lh - em) * 0.5f), kDim, b.marker.c_str());
          } else {
            static const char* const kBullets[3] = {"•", "◦", "▪"};
            v.dl->AddText(body, em, ImVec2(x0 + em * 0.3f, top + (lh - em) * 0.5f), kDim, kBullets[b.depth % 3]);
          }
        }
        bottom = flow(v, b.runs, body, b.task == 1 ? kDim : text, x0 + mw, bw - mw, top, false, true).bottom;
        break;
      }
      case md::Kind::Code: bottom = code_box(v, b, x0, bw, top, theme::kText); break;
      case md::Kind::Meta: bottom = code_box(v, b, x0, bw, top, kDim); break;
      case md::Kind::Rule:
        if (v.visible(top, top + em)) v.dl->AddLine(ImVec2(x0, top + em * 0.5f), ImVec2(x0 + bw, top + em * 0.5f), kBorder, 1.5f);
        bottom = top + em;
        break;
      case md::Kind::Table: bottom = table(v, b, x0, bw, top); break;
    }
    // Quote bars, joined to the block before when it is quoted as deep.
    for (int q = 0; q < b.quote; ++q) {
      float bar_top = prev != nullptr && prev->quote > q ? prev_bottom : top;
      float bx = origin.x + static_cast<float>(q) * quote_step + 2;
      if (v.visible(bar_top, bottom)) v.dl->AddRectFilled(ImVec2(bx, bar_top), ImVec2(bx + 3, bottom), kQuoteBar, 1.5f);
    }
    v.spans.push_back({top, bottom, b.line});
    prev = &b;
    prev_bottom = bottom;
    y = bottom;
  }
  const float h = std::max(1.0f, y - origin.y);
  ImGui::SetCursorScreenPos(origin);
  ImGui::InvisibleButton("##md", ImVec2(w, h));
  const bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
  const ImVec2 mouse = ImGui::GetMousePos();
  const md::Run* hot = nullptr;
  if (hovered) {
    for (const auto& hit : v.hits) {
      if (mouse.x >= hit.a.x && mouse.x < hit.b.x && mouse.y >= hit.a.y && mouse.y < hit.b.y) hot = hit.run;
    }
  }
  store->SetVoidPtr(hot_key, const_cast<md::Run*>(hot));
  auto line_at = [&](float my) {
    int line = 0;
    for (const auto& s : v.spans) {
      if (my >= s.top) line = s.line;
    }
    return line;
  };
  std::optional<MdClick> out;
  if (hot != nullptr) {
    ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    MdImage im;
    if (hot->image && image) im = image(*hot);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
      if (!hot->image || im.state == MdImage::State::None) {
        ImGui::SetTooltip("%s", hot->href.c_str());
      } else {
        std::string tip = im.file.empty() ? hot->href : im.file;
        if (im.state == MdImage::State::Ready) tip += "  " + std::to_string(static_cast<int>(im.w)) + "×" + std::to_string(static_cast<int>(im.h));
        if (!im.error.empty()) tip += "\n" + im.error;
        ImGui::SetTooltip("%s", tip.c_str());
      }
    }
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
      out = MdClick{.href = hot->href, .wiki = hot->wiki, .image = hot->image, .dbl = false, .line = line_at(mouse.y), .file = im.file};
    }
  } else if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
    out = MdClick{.href = {}, .wiki = false, .image = false, .dbl = true, .line = line_at(mouse.y), .file = {}};
  }
  ImGui::PopID();
  return out;
}

}  // namespace kk::gui
