#include "kk/gui/design.hpp"

#include <fmt/format.h>

#include <filesystem>
#include <string>
#include <system_error>
#include <utility>

#include "kk/agents/prototype.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/gui/state.hpp"

namespace kk::gui {

Design::Design(State& s) : s_(s) { load(); }

bool Design::here() const { return s_.designing() && sketch.scope == s_.req.scope; }

void Design::load() {
  auto s = agents::load_sketch(s_.root);
  sketch = s ? *s : agents::Sketch{};
  if (!s) msg = s.error().message;
  placed.clear();
  positioned.clear();
  std::error_code ec;
  mtime_ = std::filesystem::last_write_time(agents::sketch_path(s_.root), ec);
}

void Design::reload() {
  std::error_code ec;
  auto t = std::filesystem::last_write_time(agents::sketch_path(s_.root), ec);
  if (!ec && t != mtime_) load();
}

void Design::save() {
  std::error_code ec;
  if (const auto t = std::filesystem::last_write_time(agents::sketch_path(s_.root), ec); !ec && t != mtime_) {
    // The command that builds from it has written the file since: that it was given, and the names the architect took, are its words.
    if (const auto now = agents::load_sketch(s_.root)) {
      sketch.sent = now->sent;
      sketch.sent_at = now->sent_at;
      sketch.map = now->map;
    }
  }
  if (auto r = agents::save_sketch(s_.root, sketch); !r) msg = r.error().message;
  mtime_ = std::filesystem::last_write_time(agents::sketch_path(s_.root), ec);
}

void Design::remember() { undo_.push(sketch); }

void Design::add_block_here() {
  if (!s_.designing()) {
    s_.dialog.open = "add_block";
    s_.dialog.target = s_.req.scope;
    return;
  }
  if (!here()) s_.enter(sketch.scope);  // the sketch is drawn on another level: it is added there
  s_.ask.sketch_block = true;
}

void Design::undo() {
  auto before = undo_.undo();
  if (!before) return;
  sketch = std::move(*before);
  placed.clear();  // the blocks go back to their places too
  save();
}

void Design::set(bool on) {
  s_.design = on;
  if (!on) return;
  load();
  // A new sketch is drawn on the level shown; an existing one opens its own level.
  if (sketch.empty()) {
    sketch.scope = s_.req.scope;
    sketch.sent.clear();
    sketch.map.clear();
  } else if (sketch.scope != s_.req.scope) {
    s_.enter(sketch.scope);
    msg = fmt::format(fmt::runtime(tr("The sketch is on {}")), sketch.scope.empty() ? std::string("/") : sketch.scope);
  }
  s_.ask.editor_tab = kSchemaTab;
}

}  // namespace kk::gui
