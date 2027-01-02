#pragma once
// Hook for code analysis (implemented by kk_code with tree-sitter). The index
// calls it only for new or changed files and caches the facts by content hash.
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "kk/project/schema.hpp"
#include "kk/project/state.hpp"

namespace kk::analysis {

struct FileBuild;  // commands.hpp

struct SymbolFact {
  std::string name;   // "push", "IRing", "IRing::push"
  std::string kind;   // class | struct | enum | alias | function | method | var
  int line = 0;
  bool exported = false;  // declared in api/
  int params = -1;        // functions/methods: number of parameters
  std::string scope;      // enclosing class or namespace
  bool pure_virtual = false;
  std::string signature;  // functions/methods: return type + name + params (for mocks)
  std::string access;     // inside a class: public | protected | private; "" outside classes
};

struct RefFact {
  int line = 0;
  std::string kind;    // include | call
  std::string target;  // include path as written, or callee name
  bool system = false; // <...> include
  std::string scope{}; // call: what stands before the name, "std::chrono::system_clock" of system_clock::now()
  // call outside C++: what it is made on, "os.path" of os.path.join(), "this" of self.draw(), "?" of what has no name: rows[0].at()
  std::string on{};
};

// A definition with its extent (docs/adr/0095): what the parts of a block are made of.
struct DefFact {
  std::string name;   // "push", "Ring::push" ("Ring.push" outside C++ and Rust), "operator<"; namespaces are left out
  std::string kind;   // function | declaration (a prototype) | type | data | macro
  int from = 0;       // its lines, 1-based; the comment above it is not counted
  int to = 0;
  std::string hash;   // of its code without comments, layout and its own name; of a type: without its methods and inner types
  std::vector<std::string> calls;  // "f", "scope::f", "x.f" on something named x, ".f" on anything else, "this.f"
  std::vector<std::string> uses;   // the other names in it: types, constants, macros; its own locals are left out
  std::vector<std::string> also;   // names that mean it too: the values of a plain enum, the tag of a typedef
  std::vector<std::string> flows;  // what it shares without a call: "env:HOME", "file:conf/app.toml"
  // What it assigns to that is not its own: count += 1, state->x = 0, table[i] = 1, seen.add(x) (docs/adr/0124). What is written through a
  // pointer handed on is not seen.
  std::vector<std::string> writes;
  bool hidden = false;  // C and C++: static, or in a namespace without a name: no other file means it, unless it includes this one
};

struct FileFacts {
  std::vector<SymbolFact> symbols;
  std::vector<RefFact> refs;
  std::vector<DefFact> defs;  // by first line
  std::string rest;           // hash of the code outside every definition, imports left out ("" = there is none)
};

struct CodeFile {
  std::string path;   // relative to the project root, '/' separators
  std::string block;  // owning block id ("" = outside any block)
  std::string role;   // api | impl | test | mock | other
  std::string hash;   // xxh3 of the content
  int lines = 0;
  bool skeleton = false;  // contains the "karkas:skeleton" marker (generated stub)
  bool foreign = false;   // of a closed box (docs/adr/0124): nobody reads it, `hash` is its size and time, it has no facts
  std::shared_ptr<const FileBuild> build{};  // what the project's own build says of it (docs/adr/0133); none: it says nothing
};

struct ResolvedRef {
  std::string from_block, from_file;
  int line = 0;
  std::string to_block, to_role, kind;
  std::string to_file{};  // of an include and an import
};

struct IndexFacts {
  std::vector<CodeFile> files;
  std::map<std::string, FileFacts> facts;       // by file path
  std::map<std::string, std::string> api_hash;  // block → hash of its api/ files
  const project::ProjectState* state = nullptr;
};

struct CheckOutput {
  std::vector<project::Issue> issues;  // D01–D13
  std::vector<ResolvedRef> refs;
};

class ICodeAnalyzer {
 public:
  virtual ~ICodeAnalyzer() = default;
  virtual FileFacts analyze(const CodeFile& file, std::string_view content) = 0;
  virtual CheckOutput check(const project::Schema& schema, const IndexFacts& facts) = 0;
  // Changes when analyze() or check() give other results: cached facts and the issues of the index
  // (which `karkas check` and kk_check now read, ADR 0029) are then made again.
  [[nodiscard]] virtual std::string version() const { return "1"; }
};

}  // namespace kk::analysis
