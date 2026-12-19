#pragma once
// The code of a project as the drift rules ask for it.
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "kk/code/lexical.hpp"
#include "kk/core/model.hpp"
#include "kk/core/schema.hpp"
#include "kk/index/analyzer.hpp"

namespace kk::code {

// What the rules ask of a project's code, looked up once for all of them: which file an include or an import means, what
// each block shows and calls, and whose api/ it may read by the links of the cards.
class CodeMap {
 public:
  CodeMap(const core::Schema& schema, const index::IndexFacts& facts);

  const core::Schema& schema;
  const index::IndexFacts& facts;
  std::set<std::string> known;  // the paths of the code files
  std::vector<core::LinkInfo> links;
  std::map<std::string, std::set<std::string>> allowed;                        // block -> the blocks whose api/ it may read
  std::map<std::string, std::vector<const index::SymbolFact*>> exported;       // the symbols its api files show
  std::map<std::string, std::set<std::string>> own_names;                      // every name its files declare or define

  // A file an include or an import may mean, and whose it is.
  struct Target {
    std::string block, role, path;
  };
  [[nodiscard]] std::vector<Target> included(const index::CodeFile& from, const std::string& inc, bool system) const;
  // Imports of other languages (ADR 0051): the file they name, by the rules of the language. A file of a
  // language without headers in an imported block is that block's api.
  [[nodiscard]] std::vector<Target> imported(const index::CodeFile& from, const std::string& target) const;
  // The blocks that export a function of this name, by block id.
  [[nodiscard]] const std::vector<std::string>& owners_of(const std::string& function) const;
  // The scope before a call fits the block: clock::now() is no call of now() of a block that has no `clock` (T-0007).
  [[nodiscard]] bool may_mean(const index::RefFact& call, const std::string& block) const;
  // The data of `maker` reaches `b` through another block (core::handed_data).
  bool makes_data_for(const core::Block& b, const std::string& maker);
  [[nodiscard]] bool has_api(const std::string& block) const { return exported.contains(block); }
  [[nodiscard]] bool declares_type(const std::string& block, const std::string& name) const;
  // The block is written in a language without declared types.
  [[nodiscard]] bool untyped(const std::string& block) const;

 private:
  [[nodiscard]] const index::CodeFile* file(const std::string& path) const;
  [[nodiscard]] Target target_of(const std::string& path, const std::string& root_block, const std::string& root_role) const;
  void read_roots();
  void read_symbols();

  std::map<std::string, const index::CodeFile*> by_path_;
  // "<block dir>/<api>" and "<block dir>/<impl>" of the blocks that hold files there.
  std::vector<std::pair<std::string, std::string>> api_roots_, impl_roots_;
  std::unordered_map<std::string, std::vector<const index::CodeFile*>> external_by_name_;  // files of imported blocks by file name
  std::unordered_map<std::string, std::vector<std::string>> fn_owners_;
  std::map<std::string, std::set<std::string>> scopes_;  // the classes and namespaces of a block's api
  std::map<std::string, std::set<std::string>> makers_;  // the blocks whose data another block passes to this one
  PathIndex path_index_;
};

}  // namespace kk::code
