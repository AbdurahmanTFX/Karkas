#pragma once
// The steps of an import (docs/adr/0009, 0060) over what they make of the code.
#include <cstddef>
#include <filesystem>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/commands.hpp"
#include "kk/edit/import.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"

namespace kk::edit {

namespace fs = std::filesystem;

struct SourceFile {
  std::string path;
  bool header = false;  // declares only: a C/C++ header, a .pyi, a .d.ts (ADR 0051)
  bool split = true;    // its language keeps the interface in headers (C/C++); otherwise the file is its api
  std::string text;
  analysis::FileFacts facts;
  std::shared_ptr<const analysis::FileBuild> build{};  // what the project's own build says of it
};

struct Module {
  std::string area, stem, name;
  std::vector<std::size_t> files;
  bool merged = false;  // folded into another module
  // Filled later.
  std::string id;
  project::BlockKind kind = project::BlockKind::Leaf;
  std::map<std::string, std::string> fns;                 // C++ name → port name (public api)
  std::vector<std::string> port_order;                     // port names in header order
  std::map<std::string, const analysis::SymbolFact*> port_of;  // port name → first declaration
  std::vector<std::string> types;                          // public type names
  std::set<std::string> own;                               // every name declared or defined here
  std::set<std::size_t> includes;                          // modules included
  std::set<std::pair<std::size_t, std::string>> calls;     // (module, port)
};

struct Node {
  std::map<std::string, Node> groups;
  std::vector<std::size_t> modules;
};

// One import: the code of a folder becomes modules, the modules groups and links, and these the cards of the plan.
// The steps run in the order of run(); each fills what the next ones read.
struct Import {
  Import(fs::path project_root, const ImportOptions& options, project::Schema with)
      : root(std::move(project_root)), opts(options), schema(std::move(with)) {}
  ImportPlan run();
  ImportPlan boxes();  // import_box.cpp

  fs::path root;
  const ImportOptions& opts;
  project::Schema schema;
  ImportPlan plan;

  std::vector<SourceFile> files;                      // code files of no block yet
  std::vector<Module> mods;
  std::vector<std::size_t> live;                      // the modules that are folded into no other
  std::map<std::size_t, std::size_t> module_of_file;
  std::size_t entry = SIZE_MAX;                       // the module the program starts in
  std::string entry_why = "main()";
  Node tree;                                          // groups with their modules
  std::set<std::string> taken;                        // block ids
  std::vector<std::pair<std::string, std::size_t>> group_cards;  // (id, index in plan.blocks)

  // import_modules.cpp
  std::vector<fs::path> code_files();
  void read_files();
  void find_modules();
  void read_api();
  void find_entry();
  // import_links.cpp
  void find_links();
  void make_groups();
  void cluster(Node& n, const std::string& where);
  // import_cards.cpp
  void give_ids(const Node& n, const std::string& prefix);
  void write_card(std::size_t m);
  void write_group_purposes();
  void finish_plan();
  void write_diff();

  [[nodiscard]] bool has(const Module& m, bool header) const;
  [[nodiscard]] bool defines_main(const Module& m) const;
  [[nodiscard]] bool schema_has_entry() const;
  std::string unique_id(const std::string& base);

 private:
  void merge(std::size_t from, std::size_t into);
  void entry_without_main();
  [[nodiscard]] std::string purpose_of(const Module& m) const;
  void add_ports(std::size_t m, project::Block& b) const;
};

project::Scalar scalar(std::string v);  // a value of a card
std::string describe_boxes(const ImportPlan& plan);
// The first words of a file as a purpose, "" when they say nothing (import_purpose.cpp).
std::string comment_purpose(const std::string& text);
// The first comment of a file in another language than C/C++, as the C++ comment comment_purpose() reads.
std::string lead_comment(const project::Language& lang, const std::string& text);
// The folder a module belongs to, without the folders that only separate headers from sources.
std::string area_of(const std::string& rel);

}  // namespace kk::edit
