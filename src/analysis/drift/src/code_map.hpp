#pragma once
// The code of a project as the drift rules ask for it.
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/lexical.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"

namespace kk::analysis {

// What the rules ask of a project's code, looked up once for all of them: which file an include or an import means, what
// each block shows and calls, and whose api/ it may read by the links of the cards.
class CodeMap {
 public:
  CodeMap(const project::Schema& schema, const IndexFacts& facts);

  const project::Schema& schema;
  const IndexFacts& facts;
  std::set<std::string> known;  // the paths of the code files
  std::vector<project::LinkInfo> links;
  std::map<std::string, std::set<std::string>> allowed;                        // block -> the blocks whose api/ it may read
  std::map<std::string, std::vector<const SymbolFact*>> exported;       // the symbols its api files show
  std::map<std::string, std::set<std::string>> own_names;                      // every name its files declare or define

  // A file an include or an import may mean, and whose it is.
  struct Target {
    std::string block, role, path;
  };
  [[nodiscard]] std::vector<Target> included(const CodeFile& from, const std::string& inc, bool system) const;
  // Imports of other languages (ADR 0051): the file they name, by the rules of the language. A file of a
  // language without headers in an imported block is that block's api.
  [[nodiscard]] std::vector<Target> imported(const CodeFile& from, const std::string& target) const;
  // The blocks that export a function of this name, by block id.
  [[nodiscard]] const std::vector<std::string>& owners_of(const std::string& function) const;
  // The scope before the call fits the block: clock::now() is no call of now() of a block that has no `clock` (T-0007).
  [[nodiscard]] bool may_mean(const RefFact& call, const std::string& block) const;
  // The call in a file of `from` is likely one into the block. Without a link a method needs its class or its file: rows.at() means no
  // at() of a block `from` never reads and whose class it never names. this.check() is a member of its own, and in C++ o.run() is
  // no call of a free function (ADR 0096); elsewhere x.run() is one only where x can be the block: layout.project(), not Math.floor() or
  // os.path.join() (bugs.txt 36).
  [[nodiscard]] bool likely_means(const RefFact& call, const CodeFile& from, const std::string& block);
  // The data of `maker` reaches `b` through another block (project::handed_data).
  bool makes_data_for(const project::Block& b, const std::string& maker);
  [[nodiscard]] bool has_api(const std::string& block) const { return exported.contains(block); }
  [[nodiscard]] bool declares_type(const std::string& block, const std::string& name) const;
  // The block is written in a language without declared types.
  [[nodiscard]] bool untyped(const std::string& block) const;

 private:
  // One of the two languages can call the other as its own: JavaScript no function of Python.
  [[nodiscard]] bool can_call(const CodeFile& from, const std::string& block) const;
  // `on` of on.f() can be the block itself: its name, the name of its file, its global in a page.
  [[nodiscard]] bool is_block(const std::string& on, const CodeFile& from, const std::string& block) const;
  // The name belongs to the function the call stands in: a parameter, a function defined there.
  [[nodiscard]] bool is_local(const RefFact& call, const CodeFile& from) const;
  [[nodiscard]] const CodeFile* file(const std::string& path) const;
  [[nodiscard]] Target target_of(const std::string& path, const std::string& root_block, const std::string& root_role) const;
  void read_roots();
  void read_symbols();
  // Every name the code of a block uses, its tests left out. Of the calls: f() is `bare`, this.f() is `own`, x.f() is of `others`.
  struct Names {
    std::set<std::string> all, bare, own, others;
    std::set<std::string> blocks;  // whose files it includes or imports
  };
  const Names& names_in(const std::string& block);

  std::map<std::string, const CodeFile*> by_path_;
  // "<block dir>/<api>" and "<block dir>/<impl>" of the blocks that hold files there.
  std::vector<std::pair<std::string, std::string>> api_roots_, impl_roots_;
  std::unordered_map<std::string, std::vector<Target>> below_roots_;  // the files below these roots, by the path an include gives
  std::unordered_map<std::string, std::vector<const CodeFile*>> external_by_name_;  // files of imported blocks by file name
  std::unordered_map<std::string, std::vector<std::string>> fn_owners_;
  std::map<std::string, std::set<std::string>> scopes_;  // the classes and namespaces of a block's api
  std::map<std::string, std::set<std::string>> shown_in_;  // the files that show something of a block
  std::map<std::string, std::set<std::string>> makers_;  // the blocks whose data another block passes to this one
  std::map<std::string, Names> named_;
  PathIndex path_index_;
};

}  // namespace kk::analysis
