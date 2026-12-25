#include "options.hpp"

#include <algorithm>
#include <cstdlib>

#include "kk/base/text.hpp"

namespace kk::gui {

std::optional<Options> parse_options(const std::vector<std::string>& args) {
  Options o;
  for (std::size_t i = 0; i < args.size(); ++i) {
    const std::string& a = args[i];
    auto next = [&]() -> std::string { return i + 1 < args.size() ? args[++i] : ""; };
    if (a == "--project" || a == "-C") o.project = next();
    else if (a == "--beside") o.beside.push_back(next());
    else if (a == "--scope") o.scope = next();
    else if (a == "--select") o.select = next();
    else if (a == "--all-levels") o.all_levels = true;
    else if (a == "--lang") o.lang = next();
    else if (a == "--block-scale") o.block_scale = std::strtof(next().c_str(), nullptr);
    else if (a == "--settings") o.open_settings = true;
    else if (a == "--project-settings") o.open_project_settings = true;
    else if (a == "--chat") o.open_chat = true;
    else if (a == "--prototype") o.open_proto = true;
    else if (a == "--layout") o.layout_file = next();
    else if (a == "--script") o.script_text += next() + ";";
    else if (a == "--drag") o.script_text += "drag " + base::replace_all(next(), ",", " ") + ";";
    else if (a == "--frames") o.frames = std::atoi(next().c_str());
    else if (a == "--screenshot") o.screenshot = next();
    else if (a == "--show") o.show = true;
    else if (a == "--record") o.record = next();
    else if (a == "--scale") o.forced_scale = std::clamp(std::strtof(next().c_str(), nullptr), 0.0f, 4.0f);
    else if (a == "--max-seconds") o.max_seconds = std::max(1, std::atoi(next().c_str()));
    else if (a == "--size") {  // the window's size at the start (a narrow window in a headless check)
      auto v = next();
      auto x = v.find('x');
      if (x != std::string::npos) {
        o.win_w = std::max(320, std::atoi(v.substr(0, x).c_str()));
        o.win_h = std::max(240, std::atoi(v.substr(x + 1).c_str()));
      }
    } else if (a == "--version") {
      o.version = true;
      return o;
    } else {
      return std::nullopt;
    }
  }
  return o;
}

const char* usage_text() {
  return "usage: karkas-gui [--project <dir>] [--beside <dir>]... [--scope <block>] [--select <block>] [--all-levels]\n"
         "                  [--lang en|ru] [--block-scale F] [--settings] [--project-settings] [--chat] [--script \"...\"]\n"
         "                  [--drag x1,y1,x2,y2] [--layout file.ini] [--prototype]\n"
         "                  [--frames N] [--screenshot out.png] [--size WxH] [--show] [--max-seconds S]\n"
         "                  [--record out.rgb|-] [--scale F]\n"
         "                  [--version]\n";
}

}  // namespace kk::gui
