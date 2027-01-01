#include "kk/gui/settings.hpp"

#include "kk/base/json_text.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/text.hpp"
#include "kk/project/model.hpp"
#include "kk/project/notes.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <nlohmann/json.hpp>

namespace kk::gui {

using json = nlohmann::json;

std::filesystem::path settings_path() {
  std::filesystem::path base;
#ifdef _WIN32
  base = kk::base::config_home();  // %APPDATA% (docs/adr/0046)
#else
  if (const char* x = std::getenv("XDG_CONFIG_HOME"); x != nullptr && *x != '\0') {
    base = x;
  } else if (const char* h = std::getenv("HOME"); h != nullptr) {
    base = std::filesystem::path(h) / ".config";
  }
#endif
  return base / "karkas" / "gui.json";
}

std::filesystem::path layout_path() { return settings_path().parent_path() / "gui_layout.ini"; }

std::string clean_layout_ini(std::string_view text) {
  std::string out;
  out.reserve(text.size());
  std::size_t pos = 0;
  while (pos < text.size()) {
    auto end = text.find('\n', pos);
    auto line = text.substr(pos, end == std::string_view::npos ? std::string_view::npos : end - pos + 1);
    pos = end == std::string_view::npos ? text.size() : end + 1;
    // A value after '=' that is nan or inf (any case, any sign) is not a size.
    bool bad = false;
    for (std::size_t eq = line.find('='); eq != std::string_view::npos && !bad; eq = line.find('=', eq + 1)) {
      std::string v;
      for (std::size_t i = eq + 1; i < line.size() && v.size() < 5; ++i) {
        char c = line[i];
        if (c == '-' || c == '+') continue;
        if (!std::isalpha(static_cast<unsigned char>(c))) break;
        v += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
      }
      bad = v.starts_with("nan") || v.starts_with("inf");
    }
    if (!bad) out.append(line);
  }
  return out;
}

GuiSettings load_settings() {
  GuiSettings s;
  s.lang = lang_from_env();
  auto text = base::read_file(settings_path());
  if (!text) return s;
  try {
    auto j = json::parse(*text);
    if (j.contains("language")) s.lang = lang_from_code(j.value("language", "en"));
    s.block_scale = std::clamp(j.value("block_scale", 1.0f), kMinBlockScale, kMaxBlockScale);
    s.ui_scale = std::clamp(j.value("ui_scale", 1.0f), 0.8f, 1.6f);
    s.links_by_block = j.value("link_colors", std::string("block")) != "kind";
    s.blocks_by_block = j.value("block_colors", std::string("block")) != "status";
    s.tickets_list_w = j.value("tickets_list_w", 0.0f);
    s.changes_list_h = j.value("changes_list_h", 0.0f);
    s.show_side = j.value("show_side", true);
    s.show_inspector = j.value("show_inspector", true);
    s.inspector_tab = std::clamp(j.value("inspector_tab", 1), 0, 3);
    s.show_bottom = j.value("show_bottom", true);
    s.chat_steps = j.value("chat_steps", true);
    s.note_view = std::clamp(j.value("note_view", 0), 0, 2);
    s.show_activity = j.value("show_activity", true);
    s.show_status = j.value("show_status", true);
    s.square_lines = j.value("square_lines", false);
    s.schema_locked = j.value("schema_locked", false);
    s.animations = j.value("animations", true);
    s.palette = j.value("palette", std::string());
    s.light = j.value("light", false);
    if (j.contains("keys") && j["keys"].is_object()) {
      for (const auto& [id, keys] : j["keys"].items()) {
        if (keys.is_string()) s.keys[id] = keys.get<std::string>();
      }
    }
    if (j.contains("opened_at") && j["opened_at"].is_object()) {
      for (const auto& [root, at] : j["opened_at"].items()) {
        if (at.is_number_integer()) s.opened_at[root] = at.get<std::int64_t>();
      }
    }
    // 0.08 was the floor of a size read while the layout was being rebuilt: not a user's size.
    auto frac = [&](const char* key, float def, float lo, float hi) {
      float v = j.value(key, def);
      return v <= 0.0801f ? def : std::clamp(v, lo, hi);
    };
    s.side_frac = frac("side_frac", 0.19f, 0.12f, 0.6f);
    s.inspector_frac = frac("inspector_frac", 0.26f, 0.12f, 0.6f);
    s.bottom_frac = frac("bottom_frac", 0.28f, 0.10f, 0.8f);
    if (j.contains("library_saved") && j["library_saved"].is_array()) {
      for (const auto& id : j["library_saved"]) {
        if (id.is_string()) s.library_saved.push_back(id.get<std::string>());
      }
    }
    if (j.contains("hidden_tabs") && j["hidden_tabs"].is_array()) {
      for (const auto& t : j["hidden_tabs"]) {
        if (t.is_string()) s.hidden_tabs.push_back(t.get<std::string>());
      }
    }
    auto words = [&](const char* key, std::vector<std::string>& out) {
      if (!j.contains(key) || !j[key].is_array()) return;
      for (const auto& t : j[key]) {
        if (t.is_string()) out.push_back(t.get<std::string>());
      }
    };
    words("os_windows", s.os_windows);
    words("floating", s.floating);
    s.layout = j.value("layout", 0);
    s.last_code = j.value("last_code", std::string());
    s.last_notes = j.value("last_notes", std::string());
    words("open_projects", s.open_projects);
    s.open_project = j.value("open_project", std::string());
    if (j.contains("recent") && j["recent"].is_array()) {
      for (const auto& r : j["recent"]) {
        if (r.is_string()) s.recent.push_back(r.get<std::string>());
      }
    }
  } catch (const json::exception&) {
  }
  return s;
}

void add_recent(GuiSettings& s, const std::filesystem::path& root) {
  auto r = root.string();
  std::erase(s.recent, r);
  s.recent.insert(s.recent.begin(), r);
  if (s.recent.size() > 16) s.recent.resize(16);
  s.opened_at[r] = base::unix_now();
  std::erase_if(s.opened_at, [&](const auto& e) { return std::find(s.recent.begin(), s.recent.end(), e.first) == s.recent.end(); });
  (is_notes_project_dir(root) ? s.last_notes : s.last_code) = r;
}

bool is_project_dir(const std::filesystem::path& root) {
  std::error_code ec;
  return std::filesystem::is_regular_file(root / "project.ksl", ec);
}

bool is_notes_project_dir(const std::filesystem::path& root) {
  auto text = base::read_file(root / "project.ksl");
  if (!text) return false;
  auto p = project::parse_project_text(*text, "project.ksl");
  return p && project::is_notes_project(*p);
}

bool save_settings(const GuiSettings& s) {
  json j = {{"language", lang_code(s.lang)},
            {"block_scale", s.block_scale},
            {"ui_scale", s.ui_scale},
            {"link_colors", s.links_by_block ? "block" : "kind"},
            {"block_colors", s.blocks_by_block ? "block" : "status"},
            {"recent", s.recent},
            {"open_projects", s.open_projects},
            {"open_project", s.open_project},
            {"last_code", s.last_code},
            {"last_notes", s.last_notes},
            {"tickets_list_w", s.tickets_list_w},
            {"changes_list_h", s.changes_list_h},
            {"show_side", s.show_side},
            {"show_inspector", s.show_inspector},
            {"inspector_tab", s.inspector_tab},
            {"show_bottom", s.show_bottom},
            {"hidden_tabs", s.hidden_tabs},
            {"library_saved", s.library_saved},
            {"chat_steps", s.chat_steps},
            {"note_view", s.note_view},
            {"show_activity", s.show_activity},
            {"show_status", s.show_status},
            {"square_lines", s.square_lines},
            {"schema_locked", s.schema_locked},
            {"animations", s.animations},
            {"palette", s.palette},
            {"light", s.light},
            {"keys", s.keys},
            {"opened_at", s.opened_at},
            {"side_frac", s.side_frac},
            {"inspector_frac", s.inspector_frac},
            {"bottom_frac", s.bottom_frac},
            {"os_windows", s.os_windows},
            {"floating", s.floating},
            {"layout", s.layout}};
  return base::write_file(settings_path(), base::dump_json(j, 2) + "\n").has_value();
}

}  // namespace kk::gui
