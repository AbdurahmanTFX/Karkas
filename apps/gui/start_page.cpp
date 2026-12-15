#include "start_page.hpp"

#include <fmt/format.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <thread>

#include "anim.hpp"
#include "brand.hpp"
#include "i18n.hpp"
#include "icons.hpp"
#include "kk/code/drift.hpp"
#include "kk/core/paths.hpp"
#include "kk/core/platform.hpp"
#include "kk/core/schema.hpp"
#include "kk/core/text.hpp"
#include "kk/core/validate.hpp"
#include "settings_pages.hpp"
#include "theme.hpp"
#include "ui_common.hpp"
#include "widgets.hpp"

namespace fs = std::filesystem;

namespace kk::gui {

namespace {

// When the project was last used: opened in this window, else its index written by any command.
std::int64_t last_used(const fs::path& root, const GuiSettings& s) {
  if (auto it = s.opened_at.find(root.string()); it != s.opened_at.end()) return it->second;
  std::error_code ec;
  const auto t = fs::last_write_time(root / ".karkas" / "index.db", ec);
  if (ec) return 0;
  const auto ago = std::chrono::duration_cast<std::chrono::seconds>(fs::file_time_type::clock::now() - t).count();
  return core::unix_now() - static_cast<std::int64_t>(ago);
}

std::string home_short(const std::string& path) {
  const std::string home = core::home_dir().string();
  return !home.empty() && path.starts_with(home + "/") ? "~" + path.substr(home.size()) : path;
}

// Where the columns of the table stand: from the right, the path takes what is left and goes first.
struct Columns {
  float name, path, blocks, state, time;
  bool wide, has_path;
};
Columns columns(float x, float w) {
  const float fs_ = ImGui::GetFontSize();
  const float pad = std::round(fs_ * 1.1f);
  Columns c{};
  c.wide = w > fs_ * 58;
  c.has_path = w > fs_ * 42;
  c.name = x + pad + fs_ * 1.9f;
  c.time = x + w - pad - fs_ * 10.1f;
  c.state = c.time - fs_ * 11.5f;
  c.blocks = c.state - fs_ * 6;
  const float first = c.wide ? c.blocks : c.state;
  c.path = c.has_path ? c.name + (first - c.name) * 0.42f : first;
  return c;
}

}  // namespace

StartPage::StartPage(GuiSettings& settings, std::function<void()> changed, std::function<void()> wake)
    : settings_(settings), changed_(std::move(changed)), wake_(std::move(wake)) {
  load();
}

StartPage::~StartPage() {
  std::lock_guard lk(shared_->mu);
  shared_->stop = true;
}

void StartPage::load() {
  list_.clear();
  for (const auto& r : settings_.recent) {
    if (!is_project_dir(r)) continue;  // moved or deleted; it comes back with its folder
    list_.push_back({r, fs::path(r).filename().string(), home_short(r), is_notes_project_dir(r), last_used(r, settings_)});
  }
  const bool code = std::any_of(list_.begin(), list_.end(), [](const Project& p) { return !p.notes; });
  if (!code && !list_.empty()) page_ = Page::Notes;
  shared_ = std::make_shared<Shared>();
  std::vector<std::string> roots;
  for (const auto& p : list_) roots.push_back(p.root);
  std::thread([shared = shared_, roots, wake = wake_] {
    for (const auto& r : roots) {
      {
        std::lock_guard lk(shared->mu);
        if (shared->stop) return;
      }
      Facts f;
      f.done = true;
      if (auto s = core::load_schema(r)) {
        f.blocks = s->blocks.size();
        auto issues = core::check_schema(*s);
        auto drift = code::check_drift(*s);
        issues.insert(issues.end(), drift.begin(), drift.end());
        for (const auto& i : issues) ++(i.severity == 'E' ? f.errors : f.warnings);
      } else {
        f.error = s.error().str();
      }
      {
        std::lock_guard lk(shared->mu);
        if (shared->stop) return;
        shared->facts[r] = std::move(f);
      }
      if (wake) wake();
    }
  }).detach();
}

void StartPage::forget(const std::string& root) {
  std::erase(settings_.recent, root);
  settings_.opened_at.erase(root);
  std::erase_if(list_, [&](const Project& p) { return p.root == root; });
  changed_();
}

// --- the left column -------------------------------------------------------------------------------

void StartPage::nav(float w, float h) {
  const float fs_ = ImGui::GetFontSize();
  const bool icons_only = w < fs_ * 8;
  const ImVec2 o = ImGui::GetCursorScreenPos();
  auto* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(o, ImVec2(o.x + w, o.y + h), ImGui::GetColorU32(theme::col(theme::kSideBg)));
  dl->AddLine(ImVec2(o.x + w, o.y), ImVec2(o.x + w, o.y + h), ImGui::GetColorU32(theme::col(theme::kBorder)));
  const float pad = std::round(fs_ * 0.8f);
  const float row_h = std::round(fs_ * 2.5f);
  float y = o.y + fs_ * 1.2f;
  auto item = [&](Page page, Icon ic, const char* text, std::size_t count) {
    ImGui::SetCursorScreenPos(ImVec2(o.x + pad, y));
    const ImVec2 a(o.x + pad, y);
    const ImVec2 b(o.x + w - pad, y + row_h);
    ImGui::PushID(static_cast<int>(page));
    if (ImGui::InvisibleButton("nav", ImVec2(b.x - a.x, row_h))) {
      page_ = page;
      at_ = -1;
    }
    const bool on = page_ == page;
    ui::row_highlight(dl, ImGui::GetItemID(), a, b, ImGui::IsItemHovered(), on);
    const float s = anim::on(ImGui::GetID("bar"), on, 0.18f);
    if (s > 0.01f) {
      const float m = (a.y + b.y) * 0.5f;
      dl->AddRectFilled(ImVec2(o.x, m - row_h * 0.5f * s), ImVec2(o.x + 3, m + row_h * 0.5f * s), ImGui::GetColorU32(theme::col(theme::kAccentSoft)), 1.5f);
    }
    const ImU32 c = ImGui::GetColorU32(theme::col(theme::mix(theme::kTextMuted, theme::kText, std::max(s, ImGui::IsItemHovered() ? 1.0f : 0.0f))));
    const float iy = a.y + (row_h - fs_) * 0.5f;
    const float ix = icons_only ? (a.x + b.x - ImGui::CalcTextSize(icon(ic)).x) * 0.5f : a.x + fs_ * 0.8f;
    dl->AddText(ImVec2(ix, iy), ImGui::GetColorU32(theme::col(on ? theme::kAccentSoft : theme::kTextMuted)), icon(ic));
    if (icons_only) {
      if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", text);
    } else {
      dl->AddText(ImVec2(a.x + fs_ * 2.4f, iy), c, text);
      if (count > 0) {
        const std::string n = std::to_string(count);
        ui::keycap(dl, ImVec2(b.x - fs_ * 0.6f, (a.y + b.y) * 0.5f), n.c_str());
      }
    }
    ImGui::PopID();
    y += row_h + 2;
  };
  const auto notes = static_cast<std::size_t>(std::count_if(list_.begin(), list_.end(), [](const Project& p) { return p.notes; }));
  item(Page::Code, Icon::FolderOpen, tr("Projects"), list_.size() - notes);
  item(Page::Notes, Icon::Pencil, tr("Notes"), notes);
  y += fs_ * 0.7f;
  dl->AddLine(ImVec2(o.x + pad, y), ImVec2(o.x + w - pad, y), ImGui::GetColorU32(theme::col(theme::kBorder)));
  y += fs_ * 0.7f;
  item(Page::Settings, Icon::Gear, tr("Settings"), 0);
  item(Page::Guide, Icon::Book, tr("Reference"), 0);
}

// --- projects --------------------------------------------------------------------------------------

bool StartPage::card(const char* id, int icon_id, const char* title, const char* key, float w, float h) {
  const float fs_ = ImGui::GetFontSize();
  const ImVec2 a = ImGui::GetCursorScreenPos();
  const ImVec2 b(a.x + w, a.y + h);
  const bool clicked = ImGui::InvisibleButton(id, ImVec2(w, h));
  const float hot = anim::on(ImGui::GetItemID(), ImGui::IsItemHovered(), 0.14f);
  auto* dl = ImGui::GetWindowDrawList();
  ui::glow(dl, a, b, 10.0f, theme::kAccentSoft, hot * 0.35f, 8.0f);
  dl->AddRectFilled(a, b, ImGui::GetColorU32(theme::col(theme::mix(theme::kSideBg, theme::kCardBg, 0.35f + 0.65f * hot))), 10.0f);
  dl->AddRect(a, b, ImGui::GetColorU32(theme::col(theme::mix(theme::kBorderStrong, theme::kAccentSoft, hot * 0.8f))), 10.0f);
  ImFont* big = theme::icon_font_huge();
  const float is = std::round(fs_ * 2.0f);
  const float pad = std::round(fs_ * 1.3f);
  const ImU32 ic = ImGui::GetColorU32(theme::col(theme::mix(theme::kTextMuted, theme::kAccentSoft, hot)));
  const bool flat = h < fs_ * 5;  // one line: the icon, then the words
  dl->AddText(big, is, flat ? ImVec2(a.x + pad, (a.y + b.y - is) * 0.5f) : ImVec2(a.x + pad, a.y + pad), ic, icon(static_cast<Icon>(icon_id)));
  const float tx = flat ? a.x + pad + is + fs_ * 0.8f : a.x + pad;
  const float ts = std::round(fs_ * 1.12f);
  const float ty = flat ? (a.y + b.y - ts) * 0.5f : b.y - pad - ts;
  dl->AddText(theme::heading_font(), ts, ImVec2(tx, ty), ImGui::GetColorU32(theme::col(theme::kText)), title);
  if (!flat || w > fs_ * 15) ui::keycap(dl, ImVec2(b.x - pad, flat ? (a.y + b.y) * 0.5f : a.y + pad + is * 0.5f), key);
  return clicked;
}

std::optional<fs::path> StartPage::row(const Project& p, float w, bool chosen) {
  std::optional<fs::path> out;
  const float fs_ = ImGui::GetFontSize();
  const float h = std::round(fs_ * 3.1f);
  const ImVec2 a = ImGui::GetCursorScreenPos();
  const ImVec2 b(a.x + w, a.y + h);
  auto* dl = ImGui::GetWindowDrawList();
  ImGui::PushID(p.root.c_str());
  ImGui::SetNextItemAllowOverlap();
  if (ImGui::InvisibleButton("row", ImVec2(w, h))) out = fs::path(p.root);
  const bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenOverlappedByItem);
  ui::row_highlight(dl, ImGui::GetItemID(), ImVec2(a.x + 4, a.y + 3), ImVec2(b.x - 4, b.y - 3), hovered, chosen);
  bool remove = false;
  if (ImGui::BeginPopupContextItem("ctx")) {
    if (ImGui::MenuItem(with_icon(Icon::FolderOpen, tr("Open")).c_str())) out = fs::path(p.root);
    if (ImGui::MenuItem(with_icon(Icon::Folder, tr("Show project folder")).c_str())) (void)core::open_with_desktop(p.root);
    if (ImGui::MenuItem(with_icon(Icon::Copy, tr("Copy the path")).c_str())) ImGui::SetClipboardText(p.root.c_str());
    ImGui::Separator();
    if (ImGui::MenuItem(with_icon(Icon::Close, tr("Remove from this list")).c_str())) remove = true;
    ImGui::EndPopup();
  }
  const float mid = (a.y + b.y - fs_) * 0.5f;
  const float pad = std::round(fs_ * 1.1f);
  const auto [name_x, path_x, blocks_x, state_x, time_x, wide, has_path] = columns(a.x, w);
  const float first_x = wide ? blocks_x : state_x;
  dl->AddText(ImVec2(a.x + pad, mid), ImGui::GetColorU32(theme::col(theme::mix(theme::kTextMuted, theme::kAccentSoft, hovered ? 1.0f : 0.4f))),
              icon(p.notes ? Icon::Pencil : Icon::Folder));
  ImGui::PushFont(theme::ui_font());
  dl->AddText(ImVec2(name_x, mid), ImGui::GetColorU32(theme::col(theme::kText)), ui::ellipsize(p.name, path_x - name_x - fs_).c_str());
  ImGui::PopFont();
  if (has_path) {
    ImGui::PushFont(theme::mono_font());
    dl->AddText(ImVec2(path_x, (a.y + b.y - ImGui::GetFontSize()) * 0.5f), ImGui::GetColorU32(theme::col(theme::kTextMuted)),
                ui::ellipsize_path(p.shown, first_x - path_x - fs_ * 1.5f).c_str());
    ImGui::PopFont();
  } else if (hovered) {
    ImGui::SetTooltip("%s", p.root.c_str());
  }
  Facts f;
  {
    std::lock_guard lk(shared_->mu);
    if (auto it = shared_->facts.find(p.root); it != shared_->facts.end()) f = it->second;
  }
  if (f.done && f.error.empty() && wide) {
    dl->AddText(ImVec2(blocks_x, mid), ImGui::GetColorU32(theme::col(theme::kText)), std::to_string(f.blocks).c_str());
  }
  if (f.done) {
    std::string text;
    ImU32 c = theme::kGreen;
    if (!f.error.empty()) {
      text = with_icon(Icon::Error, tr("Does not load"));
      c = theme::kRed;
    } else if (f.errors > 0) {
      text = with_icon(Icon::Error, fmt::format(fmt::runtime(tr("Errors: {}")), f.errors));
      c = theme::kRed;
    } else if (f.warnings > 0) {
      text = with_icon(Icon::Warning, fmt::format(fmt::runtime(tr("Warnings: {}")), f.warnings));
      c = theme::kOrange;
    } else if (f.blocks == 0) {
      text = tr("Empty");
      c = theme::kTextMuted;
    } else {
      text = with_icon(Icon::Check, tr("In order"));
    }
    ImGui::SetCursorScreenPos(ImVec2(state_x, a.y + (h - std::round(fs_ * 1.6f)) * 0.5f));
    if (ui::chip("state", text, c, f.error.empty() ? nullptr : f.error.c_str())) out = fs::path(p.root);
  }
  dl->AddText(ImVec2(time_x, mid), ImGui::GetColorU32(theme::col(theme::kTextMuted)), ago(p.opened).c_str());
  if (hovered) {
    ImGui::SetCursorScreenPos(ImVec2(b.x - pad - fs_ * 1.2f, a.y + (h - fs_ - 8) * 0.5f));
    if (ui::icon_button("forget", Icon::Close, tr("Remove from this list"))) remove = true;
  }
  ImGui::SetCursorScreenPos(ImVec2(a.x, b.y));
  ImGui::PopID();
  if (remove) {
    forget(p.root);
    out.reset();
  }
  return out;
}

std::optional<fs::path> StartPage::projects(float w) {
  std::optional<fs::path> out;
  const bool notes = page_ == Page::Notes;
  const float fs_ = ImGui::GetFontSize();
  const float left = ImGui::GetCursorScreenPos().x;
  auto* dl = ImGui::GetWindowDrawList();
  auto title = [&](const char* text) {
    ImGui::PushFont(theme::heading_font());
    ImGui::TextColored(theme::col(theme::kTextMuted), "%s", text);
    ImGui::PopFont();
    ImGui::Dummy(ImVec2(1, fs_ * 0.2f));
  };
  // What to start with.
  const float gap = std::round(fs_ * 1.1f);
  const bool row_of_cards = w > fs_ * 40;
  const int n = notes ? 2 : 3;
  const float cw = row_of_cards ? std::min((w - gap * static_cast<float>(n - 1)) / static_cast<float>(n), fs_ * 30) : w;
  const float ch = std::round(row_of_cards ? fs_ * 7.6f : fs_ * 3.6f);
  const ImVec2 at = ImGui::GetCursorScreenPos();
  auto place = [&](int i) {
    ImGui::SetCursorScreenPos(row_of_cards ? ImVec2(at.x + static_cast<float>(i) * (cw + gap), at.y)
                                           : ImVec2(at.x, at.y + static_cast<float>(i) * (ch + gap * 0.6f)));
  };
  auto open_picker = [&](PickerMode mode, PickerKind kind) {
    fs::path from = list_.empty() ? core::home_dir() : fs::path(list_.front().root).parent_path();
    picker_ = std::make_unique<ProjectPicker>(from, mode, kind);
    picker_open_ = true;
  };
  const bool idle = !picker_open_;
  const PickerKind kind = notes ? PickerKind::Notes : PickerKind::Code;
  const bool key_n = idle && ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_N);
  const bool key_o = idle && ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_O);
  const bool key_i = idle && !notes && ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_I);
  place(0);
  if (card("new", static_cast<int>(notes ? Icon::Pencil : Icon::FilePlus), notes ? tr("New notes") : tr("New project"), "Ctrl+N", cw, ch) || key_n) {
    open_picker(PickerMode::Create, kind);
  }
  place(1);
  if (card("open", static_cast<int>(Icon::FolderOpen), tr("Open folder"), "Ctrl+O", cw, ch) || key_o) open_picker(PickerMode::Open, kind);
  if (!notes) {
    place(2);
    if (card("adopt", static_cast<int>(Icon::Schema), tr("Blocks from existing code"), "Ctrl+I", cw, ch) || key_i) open_picker(PickerMode::Adopt, kind);
  }
  ImGui::SetCursorScreenPos(ImVec2(left, at.y + (row_of_cards ? ch : (ch + gap * 0.6f) * static_cast<float>(n)) + fs_ * 2.0f));
  // The ones opened before.
  std::vector<const Project*> shown;
  const std::string f = core::to_lower(filter_);
  for (const auto& p : list_) {
    if (f.empty() ? p.notes == notes : core::contains(core::to_lower(p.name), f) || core::contains(core::to_lower(p.shown), f)) shown.push_back(&p);
  }
  title(f.empty() ? tr("RECENT") : tr("FOUND"));
  if (shown.empty()) {
    ui::muted("%s", f.empty() ? tr("Nothing here yet") : tr("Nothing found"));
    return out;
  }
  if (idle) {
    const int last = static_cast<int>(shown.size()) - 1;
    if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) at_ = std::min(last, at_ + 1);
    if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) at_ = std::max(0, at_ - 1);
    at_ = std::min(at_, last);
    if (ImGui::IsKeyPressed(ImGuiKey_Enter) && (at_ >= 0 || !f.empty())) out = fs::path(shown[static_cast<std::size_t>(std::max(0, at_))]->root);
  }
  const float rh = std::round(fs_ * 3.1f);
  const float th = std::round(fs_ * 2.4f);
  const ImVec2 top = ImGui::GetCursorScreenPos();
  const ImVec2 a(top.x, top.y + th);
  const ImVec2 b(a.x + w, a.y + rh * static_cast<float>(shown.size()));
  dl->AddRectFilled(top, b, ImGui::GetColorU32(theme::col(theme::kSideBg)), 10.0f);
  dl->AddRectFilled(top, ImVec2(b.x, a.y), ImGui::GetColorU32(theme::col(theme::kCardBg)), 10.0f, ImDrawFlags_RoundCornersTop);
  dl->AddLine(a, ImVec2(b.x, a.y), ImGui::GetColorU32(theme::col(theme::kBorder)));
  const Columns c = columns(a.x, w);
  auto column = [&](float x, const char* text) {
    dl->AddText(ImVec2(x, top.y + (th - fs_) * 0.5f), ImGui::GetColorU32(theme::col(theme::kTextMuted)), text);
  };
  column(a.x + fs_ * 1.1f, tr("Name"));
  if (c.has_path) column(c.path, tr("Folder"));
  if (c.wide) column(c.blocks, notes ? tr("Notes") : tr("Blocks"));
  column(c.state, tr("State"));
  column(c.time, tr("Opened"));
  dl->AddRect(top, b, ImGui::GetColorU32(theme::col(theme::kBorderStrong)), 10.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, 0));
  for (std::size_t i = 0; i < shown.size(); ++i) {
    if (i > 0) {
      const float y = a.y + rh * static_cast<float>(i);
      dl->AddLine(ImVec2(a.x, y), ImVec2(b.x, y), ImGui::GetColorU32(theme::col(theme::kBorder)));
    }
    ImGui::SetCursorScreenPos(ImVec2(a.x, a.y + rh * static_cast<float>(i)));
    const std::size_t before = list_.size();
    if (auto r = row(*shown[i], w, static_cast<int>(i) == at_)) out = r;
    if (list_.size() != before) break;  // removed: the rows move up on the next frame
  }
  ImGui::PopStyleVar();
  ImGui::SetCursorScreenPos(ImVec2(a.x, b.y));
  ImGui::Dummy(ImVec2(w, fs_ * 1.5f));
  return out;
}

// --- the window ------------------------------------------------------------------------------------

std::optional<fs::path> StartPage::draw() {
  std::optional<fs::path> out;
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(vp->WorkPos);
  ImGui::SetNextWindowSize(vp->WorkSize);
  ImGui::SetNextWindowViewport(vp->ID);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
  ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::col(theme::kEditorBg));
  ImGui::Begin("###start", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings |
                   ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoScrollWithMouse);
  ImGui::PopStyleColor();
  ImGui::PopStyleVar(2);
  const float fs_ = ImGui::GetFontSize();
  const ImVec2 o = ImGui::GetWindowPos();
  const ImVec2 size = ImGui::GetWindowSize();
  auto* dl = ImGui::GetWindowDrawList();
  const float head = std::round(fs_ * 4.6f);
  const bool narrow = size.x < fs_ * 66;
  const float nav_w = std::round(narrow ? fs_ * 4.2f : fs_ * 17);
  // The grid of the schema behind everything.
  ui::dot_grid(dl, ImVec2(o.x + nav_w, o.y + head), ImVec2(o.x + size.x, o.y + size.y), ImVec2(fs_, fs_), std::round(fs_ * 1.7f), 0.7f);
  // Head: the name and the search.
  dl->AddRectFilled(o, ImVec2(o.x + size.x, o.y + head), ImGui::GetColorU32(theme::col(theme::kHeaderBg)));
  dl->AddLine(ImVec2(o.x, o.y + head), ImVec2(o.x + size.x, o.y + head), ImGui::GetColorU32(theme::col(theme::kBorder)));
  const float logo = std::round(fs_ * 2.7f);
  const ImVec2 lc(o.x + (narrow ? nav_w * 0.5f : fs_ * 2.4f), o.y + head * 0.5f);
  draw_logo(dl, lc, logo);
  const float name = std::round(fs_ * 1.45f);
  dl->AddText(theme::display_font(), name, ImVec2(lc.x + logo * 0.5f + fs_ * 0.8f, lc.y - name * 0.5f), ImGui::GetColorU32(theme::col(theme::kText)), "Karkas");
  const float right = std::round(fs_ * 2.0f);
  const float sw = std::min(fs_ * 40, size.x - nav_w - fs_ * (narrow ? 12.0f : 4.0f) - right);
  ImGui::SetCursorScreenPos(ImVec2(o.x + size.x - right - sw, o.y + (head - std::round(fs_ * 2.6f)) * 0.5f));
  if (!picker_open_ && ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_K)) focus_filter_ = true;
  if (ui::search_box("##find", &filter_, tr("Find a project"), "Ctrl+K", sw, std::exchange(focus_filter_, false))) {
    at_ = filter_.empty() ? -1 : 0;
    if (page_ != Page::Code && page_ != Page::Notes) page_ = Page::Code;
  }
  // Left: the pages.
  ImGui::SetCursorScreenPos(ImVec2(o.x, o.y + head + 1));
  nav(nav_w, size.y - head - 1);
  // The page: a column in the middle of what is left.
  ImGui::SetCursorScreenPos(ImVec2(o.x + nav_w + 1, o.y + head + 1));
  ImGui::PushID(static_cast<int>(page_));  // each page has its own scroll
  ImGui::BeginChild("page", ImVec2(size.x - nav_w - 1, size.y - head - 1), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoNav);
  const float seen = anim::ease_out(anim::since_change(ImGui::GetID("page_in"), static_cast<ImGuiID>(page_) + 1, 0.2f));
  ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * seen);
  const float room = ImGui::GetWindowWidth();
  const float w = std::floor(std::min(room - fs_ * (narrow ? 2.4f : 5.0f), fs_ * 92));
  const float x = std::floor((room - w) * 0.5f);
  ImGui::SetCursorPos(ImVec2(x, fs_ * 2.2f + (1.0f - seen) * 8.0f));
  ImGui::BeginGroup();
  const char* titles[] = {tr("Projects"), tr("Notes"), tr("Settings"), tr("Reference")};
  const float ts = std::round(fs_ * 2.0f);
  ImGui::GetWindowDrawList()->AddText(theme::display_font(), ts, ImGui::GetCursorScreenPos(), ImGui::GetColorU32(theme::col(theme::kText)), titles[static_cast<int>(page_)]);
  ImGui::Dummy(ImVec2(1, ts + fs_ * 1.2f));
  switch (page_) {
    case Page::Code:
    case Page::Notes: out = projects(w); break;
    case Page::Settings: {
      const float pw = std::min(w, fs_ * 52);
      bool c = appearance_page(settings_, pw);
      c |= schema_page(settings_, pw);
      if (c) changed_();
      break;
    }
    case Page::Guide: guide_page(std::min(w, fs_ * 56)); break;
  }
  ImGui::EndGroup();
  ImGui::Dummy(ImVec2(1, fs_ * 2));
  ImGui::PopStyleVar();
  ImGui::EndChild();
  ImGui::PopID();
  // The version, quietly in the corner.
  if (!narrow) {
    const std::string v = std::string("Karkas ") + KARKAS_VERSION;
    dl->AddText(ImVec2(o.x + fs_ * 1.6f, o.y + size.y - fs_ * 2.0f), ImGui::GetColorU32(theme::col(theme::kTextFaint)), v.c_str());
  }
  ImGui::End();
  if (picker_) {
    if (auto chosen = picker_->draw(&picker_open_)) out = *chosen;
    if (!picker_open_) picker_.reset();
  }
  return out;
}

}  // namespace kk::gui
