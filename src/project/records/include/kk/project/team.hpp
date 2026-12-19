#pragma once
// Team mode (docs/adr/0065): an organizer hands subtrees of blocks to members. team.ksl names the members
// and the assignments; the boundary of a subtree (the blocks and ports other blocks rely on) is computed
// from the schema, frozen, and hashed; a member gets a workspace with the subtree and, read-only, the cards
// and api of the neighbours. Unassigned blocks, shared and entry blocks belong to the organizer.
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/project/schema.hpp"

namespace kk::project {

struct TeamMember {
  std::string name;
  std::string role = "owner";  // owner | observer
};

struct Assignment {
  std::string block;
  std::string member;
  std::string since;  // YYYY-MM-DD
};

struct Team {
  std::string project;
  std::string organizer = "me";
  std::vector<TeamMember> members;
  std::vector<Assignment> assignments;

  [[nodiscard]] const TeamMember* member(std::string_view name) const;
  // The assignment whose subtree holds `block` (nullptr: the organizer's).
  [[nodiscard]] const Assignment* assignment_of(std::string_view block) const;
};

std::filesystem::path team_file(const std::filesystem::path& root);  // <root>/team.ksl
Result<Team> parse_team(std::string_view text, std::string_view file);
std::string write_team(const Team& t);
// nullopt: the project has no team.ksl (one person works alone).
Result<std::optional<Team>> load_team(const std::filesystem::path& root);
VoidResult save_team(const std::filesystem::path& root, const Team& t);

// E13: an assignment of a block the schema does not have, of the project root, of a shared or entry block,
// to a member team.ksl does not name or who only observes, or inside another assignment.
std::vector<Issue> check_team(const Team& team, const Schema& schema);
// Adds an assignment (fails with the E13 text when it breaks one of those rules).
VoidResult assign_block(Team& team, const Schema& schema, std::string_view block, std::string_view member);

// --- the boundary of a subtree ---------------------------------------------------------------------

struct Boundary {
  std::string root;                   // the subtree's root block
  std::vector<std::string> own;       // the root and every block under it
  std::vector<std::string> exported;  // own blocks with a port on a link that crosses the boundary
  std::vector<std::string> foreign;   // blocks outside on those links, and the shared blocks own blocks use
  std::vector<std::string> context;   // groups above own and foreign blocks (their cards show the tree)
  std::string hash;                   // of the exported blocks' ports, inv lines and api files
};
// Links with one end inside: the inside end is exported, the outside end foreign (both directions: a port
// on either side of a crossing link is a promise to the other side).
Boundary boundary_of(const Schema& schema, std::string_view root_block);
// The hash of those exported blocks: their port and inv lines and api files. A workspace keeps the list (its
// consumers outside are not there to find it again).
std::string boundary_hash(const Schema& schema, const std::vector<std::string>& exported);

// The files of a member's workspace, relative to the project root with '/' separators.
struct Projection {
  std::vector<std::string> write;   // the folders of the subtree (everything in them, except frozen)
  std::vector<std::string> frozen;  // api/ and tests/contract/ of the exported blocks
  std::vector<std::string> read;    // files given read-only: cards and api of foreign blocks, context cards,
                                    // project.ksl, karkas.toml, the build files
};
// Read-only files are listed as they exist on disk now.
Projection projection_of(const Schema& schema, const Boundary& b);
std::string projection_json(const Boundary& b, const Projection& p);

// Whether a path (relative, '/') is one the member may change: inside a write folder and not frozen.
bool may_write(const Projection& p, std::string_view path);

// --- the workspace manifest (.karkas/workspace.ksl in a member's workspace) -----------------------------

struct Workspace {
  std::string project;
  std::string member;
  std::vector<std::string> own;      // assigned subtree roots
  std::vector<std::string> foreign;  // read-only neighbours
  std::string base;                  // the organizer's commit the workspace was made from
  std::vector<std::pair<std::string, std::string>> boundary;  // subtree root → boundary hash when given
  std::vector<std::pair<std::string, std::vector<std::string>>> exported;  // subtree root → its exported blocks

  // Whether a block is one of the member's (inside an own subtree).
  [[nodiscard]] bool owns(std::string_view block) const;
};
std::filesystem::path workspace_file(const std::filesystem::path& root);
Result<Workspace> parse_workspace(std::string_view text, std::string_view file);
std::string write_workspace(const Workspace& w);
// nullopt: not a workspace (a full project).
Result<std::optional<Workspace>> load_workspace(const std::filesystem::path& root);

// In a workspace only the member's blocks are theirs to fix: the issues of the other blocks there (cards and
// api without the rest of the project) are dropped; a full project keeps them all.
std::vector<Issue> workspace_issues(const std::filesystem::path& root, const Schema& schema, std::vector<Issue> issues);

// Nested delegation (docs/adr/0069): in a member's workspace the member is the organizer of their own blocks
// and may give parts of them on; "" when `block` may be assigned here, else why not.
std::string nested_assign_problem(const std::filesystem::path& root, std::string_view block);

}  // namespace kk::project
