#include "schema_edits.hpp"

#include <fmt/format.h>
#include <imgui.h>
#include <imgui_node_editor.h>

#include <expected>
#include <utility>

#include "kk/agents/prototype.hpp"
#include "kk/base/error.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/edit.hpp"
#include "kk/gui/design.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/gui/sketch_layer.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/theme_colors.hpp"
#include "kk/project/schema.hpp"
#include "schema_editor.hpp"

namespace ed = ax::NodeEditor;

namespace kk::gui {

namespace {

// A point of the schema: "block:port:side".
struct Point {
  std::string block, port, side;

  // A port or function something can come from; a block's own points and "+N" are none.
  [[nodiscard]] bool provides() const { return !port.empty() && port != "+" && (side == "out" || side == "fn"); }
};

Point point(const std::string& name) {
  auto parts = base::split(name, ':', false);
  if (parts.size() != 3) return {};
  return {std::move(parts[0]), std::move(parts[1]), std::move(parts[2])};
}

void refuse(const char* why) {
  {
    const OverSchema over;
    ImGui::SetTooltip("%s", why);
  }
  ed::RejectNewItem(theme::col(theme::kRed), 2.0f);
}

bool accept() { return ed::AcceptNewItem(theme::col(theme::kGreen), 3.0f); }

}  // namespace

// From an out port or fn to a consumer.
void SchemaEdits::draw_link(const Frame& f) {
  if (f.locked || !ed::BeginCreate(theme::col(theme::kLift), 2.0f)) return;
  ed::PinId a;
  ed::PinId b;
  if (ed::QueryNewLink(&a, &b) && a && b) {
    const auto& sketch = layer_.drawn.pin_of;
    if (design_.here() || sketch.contains(a.Get()) || sketch.contains(b.Get())) {
      layer_.new_link(a.Get(), b.Get(), f.pins.names);  // a dependency of the prototype (design mode: every drag)
    } else if (s_.notes) {
      link_notes(f, f.pins.name(a.Get()), f.pins.name(b.Get()));
    } else {
      link_blocks(f.pins.name(a.Get()), f.pins.name(b.Get()));
    }
  }
  ed::EndCreate();
}

// Notes (ADR 0038): from a note's point to another note or topic — a [[link]] in the first note's text. From an "in" point
// backwards: the other note links to this one.
void SchemaEdits::link_notes(const Frame& f, const std::string& from, const std::string& to) {
  Point a = point(from);
  Point b = point(to);
  if (a.side == "in" && b.side == "out") std::swap(a, b);
  const auto* note = f.snap.block(a.block);
  if (a.block.empty() || b.block.empty() || a.block == b.block || note == nullptr || note->kind == "group") {
    refuse(tr("From a note to another note or a topic"));
  } else if (accept()) {
    s_.worker.link_notes(a.block, b.block);
  }
}

// Provider: an out port or a fn. Consumer: an in port; a block's "out" point (it calls the fn); a block's "in" point (it gets a
// new in port for the data).
void SchemaEdits::link_blocks(const std::string& from, const std::string& to) {
  Point a = point(from);
  Point b = point(to);
  if (!a.provides()) std::swap(a, b);
  const bool call = a.provides() && a.side == "fn" && b.port.empty() && b.side == "out";
  const bool data = a.provides() && a.side == "out" && b.port != "+" && b.side == "in";
  if ((!call && !data) || a.block == b.block) {
    const bool block_to_block = !a.block.empty() && !b.block.empty() && a.port.empty() && b.port.empty();
    refuse(block_to_block ? tr("Drop it on a function") : tr("These two points cannot be linked"));
  } else if (accept()) {
    s_.worker.propose([a, b, port = data ? b.port : std::string()](const project::Schema& s) { return edit::op_connect(s, a.block, a.port, b.block, port); });
    s_.dialog.preview = true;
  }
}

void SchemaEdits::take_deleted(const Frame& f, const Lines& lines) {
  if (!ed::BeginDelete()) return;
  const bool design = s_.designing();
  // What of the schema is not deleted now; in design mode the human is told why.
  auto keep = [&](bool of_schema) {
    ed::RejectDeletedItem();
    if (!f.locked && of_schema) design_.msg = tr("Design mode changes only the sketch: leave it to edit the schema");
  };
  ed::LinkId lid;
  while (ed::QueryDeletedLink(&lid)) {  // Delete, Alt+click on a line: every link it shows, after the KSL preview
    const auto* line = lines.find(lid.Get());
    if (f.locked || design || (line != nullptr && !Lines::removable(*line))) {
      keep(line != nullptr && Lines::removable(*line));
    } else if (ed::AcceptDeletedItem(false) && line != nullptr) {
      unlink(Lines::links_of(*line));
    }
  }
  ed::NodeId nid;
  while (ed::QueryDeletedNode(&nid)) {
    auto sketched = layer_.drawn.nodes.find(nid.Get());
    auto drawn = f.pins.blocks.find(nid.Get());
    if (!f.locked && sketched != layer_.drawn.nodes.end()) {
      if (ed::AcceptDeletedItem(true)) layer_.remove(sketched->second);
    } else if (f.locked || design) {
      keep(drawn != f.pins.blocks.end());
    } else if (ed::AcceptDeletedItem(false) && drawn != f.pins.blocks.end()) {
      remove_block(drawn->second);
    }
  }
  ed::EndDelete();
}

void SchemaEdits::remove_block(const std::string& id) {
  s_.worker.propose([id](const project::Schema& s) { return edit::op_remove_block(s, id); });
  s_.dialog.preview = true;
}

void SchemaEdits::unlink(std::vector<LinkDesc> links) {
  if (links.empty()) return;
  if (s_.notes) {  // a line between notes is [[links]] in a text: they become plain text (ADR 0038)
    for (const auto& l : links) {
      if (l.kind == "ref") s_.worker.unlink_notes(l.src_block, l.dst_block);
    }
    return;
  }
  s_.worker.propose([links = std::move(links)](const project::Schema& s) -> Result<edit::EditOp> {
    edit::EditOp all;
    for (const auto& l : links) {
      auto op = edit::op_disconnect(s, l.kind, l.src_block, l.src_port, l.dst_block, l.dst_port);
      if (!op) return std::unexpected(op.error());
      all.diff.insert(all.diff.end(), op->diff.begin(), op->diff.end());
      all.title = op->title;
    }
    if (links.size() > 1) {
      all.title = fmt::format("remove {} {} links {} -> {}", links.size(), links.front().kind, links.front().src_block, links.front().dst_block);
    }
    return all;
  });
  s_.dialog.preview = true;
}

}  // namespace kk::gui
