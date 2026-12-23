#pragma once
// The prototype (docs/adr/0035): blocks and dependencies the human sketches on the schema in
// karkas-gui, kept in .karkas/prototype.json. The architect develops the schema from the idea and
// this sketch; the program checks — without a model — that the sketch's blocks and dependencies
// are kept (or each deviation is explained), and the architect's better variants of critical
// places become changes C-NNNN the human approves or rejects.
#include <cstdint>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/project/schema.hpp"

namespace kk::agents {

// A function or a port the human gives a block of the sketch, as the lines of a card say it.
struct SketchPort {
  std::string dir;   // fn | in | out
  std::string name;  // identifier
  std::string type;  // optional: "(dt: float) -> void" of a fn, the type of data of in / out
};

struct SketchBlock {
  std::string name;     // identifier; the block id is <scope>.<name> (or <name> at the top level)
  std::string purpose;  // optional, the human's words
  std::string kind;     // "" (the architect decides) | group | leaf | entry | shared
  float x = 0, y = 0;   // place on the canvas
  std::vector<SketchPort> ports = {};  // the functions and ports the human wants (the architect may add more)
};

// "fn update(dt: float) -> void", "in frames Frame[]", "out level": a port as a line of a card.
std::string port_line(const SketchPort& p);

// A port of `dir` from what the human typed after it: "update(dt: float) -> void" of a fn,
// "frames Frame[]" (or "frames: Frame[]") of in / out. The name is the word it starts with.
SketchPort sketch_port(std::string dir, std::string_view text);

// A dependency the human drew: `from` uses / sends to / calls `to` (block ids: blocks of the
// sketch or blocks that exist).
struct SketchLink {
  std::string from, to;
  std::string note;          // optional: what goes along it
  std::string from_port = {};  // optional: the port it leaves, "out level" ("" = the block)
  std::string to_port = {};    // optional: the port or function it reaches, "fn update", "in frames"
};

struct Sketch {
  std::string scope;  // the level it is drawn on: "" = the top level, else a group id
  std::string idea;   // the request in the human's words
  std::vector<SketchBlock> blocks;
  std::vector<SketchLink> links;
  std::map<std::string, std::string> map;  // sketch block id → the block that realizes it (renamed by the architect)
  std::string sent;   // "" a draft; "design" | "expand" | "task": given to the agents
  std::int64_t sent_at = 0;

  [[nodiscard]] std::string id_of(const SketchBlock& b) const { return scope.empty() ? b.name : scope + "." + b.name; }
  [[nodiscard]] const SketchBlock* find(std::string_view id) const;
  [[nodiscard]] bool empty() const { return blocks.empty() && links.empty(); }
};

std::filesystem::path sketch_path(const std::filesystem::path& root);  // .karkas/prototype.json
Result<Sketch> load_sketch(const std::filesystem::path& root);      // an empty sketch when there is none
VoidResult save_sketch(const std::filesystem::path& root, const Sketch& s);
VoidResult clear_sketch(const std::filesystem::path& root);

// What is wrong with the sketch itself: names (identifiers, unique, not an existing block of
// its level unless `allow_existing`), kinds, link ends (a block of the sketch or one that
// exists), self links, repeated links. "" when it can be given to the agents.
std::string sketch_problems(const Sketch& s, const std::set<std::string>& existing_blocks);

// The sketch as an agent reads it.
std::string sketch_text(const Sketch& s);

// The task for the orchestrator when the level already has blocks: add what the sketch shows.
std::string sketch_task(const Sketch& s);

// What the check needs of a schema (project::Schema or the index snapshot of karkas-gui).
struct SchemaShape {
  std::set<std::string> blocks;
  std::set<std::string> groups;            // every group
  std::set<std::string> childless_groups;  // groups not expanded yet: links through them come later
  std::vector<std::pair<std::string, std::string>> links;  // block → block, any kind
  std::map<std::string, std::set<std::string>> ports;      // block → "fn update", "in frames", "out level"
};
SchemaShape shape_of(const project::Schema& s);

struct SketchCheck {
  std::map<std::string, std::string> found;  // sketch block id → the block that realizes it ("" = missing)
  std::vector<int> links;                    // per sketch link: 1 kept, 0 missing, -1 pending (an end not expanded yet)
  std::vector<std::string> gaps;             // "block a is not in the schema", "dependency a -> b is not kept", "fn a.f is not kept"
  std::size_t ports_total = 0;               // functions and ports of the sketch's blocks that are in the schema
  std::size_t ports_kept = 0;                // ... that their block (or a block inside it) has
  [[nodiscard]] std::size_t kept_blocks() const;
  [[nodiscard]] std::size_t kept_links() const;
};
// A sketch block is kept by the block of the same id or the one `map` names; a dependency
// a -> b by a link (either direction) between a block of a's subtree and one of b's; a function or port of a block by
// the same port (direction and name) on that block or a block inside it.
SketchCheck check_sketch(const Sketch& s, const SchemaShape& shape);

// The gaps that `deviations` does not explain: a block's gap is explained when the text names
// the block, a dependency's when it names both ends, a function's when it names the function.
std::vector<std::string> unexplained_gaps(const Sketch& s, const SketchCheck& c, std::string_view deviations);

// "a -> b" lines (also "a: b", "a = b"), one per line or separated by ';' or ','.
std::map<std::string, std::string> parse_sketch_map(std::string_view text);

// How a sketch goes to the agents — the same choice in karkas-gui and over MCP: the top level of
// an empty project → `design --sketch`; an empty group → `expand <group> --sketch`; a level that
// has blocks → `task --sketch`, a task for the orchestrator (limited to the group); a sketch sent before →
// a task with only what the schema lacks of it. The command reads the sketch and marks it as given (docs/adr/0099).
struct PrototypeSend {
  std::vector<std::string> args;  // karkas arguments ("design", "--sketch" / "expand", g, "--sketch" / "task", "--sketch")
  std::string sent;               // "design" | "expand" | "task"
  std::string text;               // the task: its text, and the blocks it is limited to ("dsp, app"; "" = the whole project)
  std::string blocks;
  std::string error;              // why it cannot go now ("" when it can)
};
// idea_known: the project has an idea already (project.ksl).
PrototypeSend plan_prototype_send(const Sketch& s, const SchemaShape& shape, bool idea_known);

// What the schema keeps of the sketch, as text for an agent or the user.
std::string sketch_report(const Sketch& s, const SchemaShape& shape);

// A sketch an agent writes (kk_prototype action=set): {level, idea, blocks: [{name, purpose, kind,
// ports: [{dir, name, type}]}], dependencies: [{from, to, note}]}; a bare name of a block of the sketch in a dependency is its
// id on the level. Places are not set (lay_out_sketch).
Result<Sketch> sketch_from_json(std::string_view text);

// Places on the canvas for blocks that have none (a sketch written by an agent): columns by the
// longest chain of dependencies leading to a block, rows in the order of the blocks.
void lay_out_sketch(Sketch& s);

}  // namespace kk::agents
