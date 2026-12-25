// karkas pin (docs/adr/0059): standing instructions on a block for whoever works in it, the AI included.
#include <fmt/format.h>

#include <iostream>

#include "app.hpp"
#include "kk/edit/init.hpp"
#include "kk/project/pins.hpp"
#include "kk/project/schema.hpp"

namespace kk::cli {
namespace {

project::Schema schema_of(App& app) {
  auto s = project::load_schema(app.root());
  if (!s) die(s.error().str());
  return std::move(*s);
}

std::string where(const std::string& block) { return block.empty() || block == "root" ? std::string() : block; }

// The pins sit next to the code too, for agents that read files (karkas gen guide does the same).
void refresh_guides(const project::Schema& s) {
  if (auto r = edit::write_block_guides(s); !r) std::cerr << "karkas: " << r.error().str() << "\n";
}

void print_pins(const project::Schema& s, const std::string& block) {
  auto pins = project::load_pins(s, block);
  if (!pins) die(pins.error().str());
  for (const auto& p : *pins) {
    std::string flags;
    if (p.nested) flags += " nested";
    if (!p.until.empty()) flags += " until " + p.until;
    if (!p.tool.empty()) flags += " tool " + p.tool;
    std::cout << fmt::format("{}{}  by {}  {}: {}\n", project::pin_ref(block, p.n), flags, p.by, p.since, p.text);
  }
}

AutoRegister reg([](CLI::App& cli, App& app) {
  auto* cmd = cli.add_subcommand("pin", "pins: standing instructions on a block for whoever works in it, the AI included (ADR 0059)");
  cmd->require_subcommand(1);

  auto* add = cmd->add_subcommand("add", "pin an instruction to a block (root = the project)");
  static std::string block, text, until, by, ref, tool;
  static bool nested = false;
  add->add_option("block", block, "block id, or root for the project")->required();
  add->add_option("text", text, "the instruction, one line (at most 400 characters)")->required();
  add->add_flag("--nested", nested, "also for the blocks inside a group");
  add->add_option("--until", until, "unpin when this ticket closes (T-NNNN) or warn after this date (YYYY-MM-DD)");
  add->add_option("--tool", tool, "a project command the block's agents may run (e.g. tools/gen_model.sh; ADR 0068)");
  add->add_option("--by", by, "who pins it (default: me)");
  add->callback([&app] {
    auto s = schema_of(app);
    project::PinEntry p;
    p.text = text;
    p.nested = nested;
    p.until = until;
    p.tool = tool;
    if (!tool.empty()) {
      if (auto why = project::pin_tool_problem(app.root(), tool); !why.empty()) die("the tool " + why);
    }
    p.by = by;
    auto r = project::add_pin(s, where(block), p);
    if (!r) die(r.error().str());
    std::cout << "pinned " << project::pin_ref(where(block), r->n) << "\n";
    refresh_guides(s);
  });

  auto* list = cmd->add_subcommand("list", "the pins of a block, or of the project and every block");
  static std::string list_block;
  list->add_option("block", list_block, "block id, or root for the project (none: all)");
  list->callback([&app] {
    auto s = schema_of(app);
    if (!list_block.empty()) {
      print_pins(s, where(list_block));
      return;
    }
    print_pins(s, "");
    for (const auto& b : s.blocks) print_pins(s, b.id);
  });

  auto* edit = cmd->add_subcommand("edit", "change the text of a pin");
  static std::string edit_ref, edit_text;
  edit->add_option("pin", edit_ref, "<block>#P<n>, or #P<n> for the project")->required();
  edit->add_option("text", edit_text, "the new text")->required();
  edit->callback([&app] {
    auto at = project::parse_pin_ref(edit_ref);
    if (!at) die("a pin is named <block>#P<n> (or #P<n> for the project)");
    auto s = schema_of(app);
    auto r = project::edit_pin(s, at->first, at->second, edit_text);
    if (!r) die(r.error().str());
    std::cout << "changed " << project::pin_ref(at->first, at->second) << "\n";
    refresh_guides(s);
  });

  auto* rm = cmd->add_subcommand("rm", "remove a pin");
  rm->add_option("pin", ref, "<block>#P<n>, or #P<n> for the project")->required();
  rm->callback([&app] {
    auto at = project::parse_pin_ref(ref);
    if (!at) die("a pin is named <block>#P<n> (or #P<n> for the project)");
    auto s = schema_of(app);
    if (auto r = project::remove_pin(s, at->first, at->second); !r) die(r.error().str());
    std::cout << "removed " << project::pin_ref(at->first, at->second) << "\n";
    refresh_guides(s);
  });
});

}  // namespace
}  // namespace kk::cli
