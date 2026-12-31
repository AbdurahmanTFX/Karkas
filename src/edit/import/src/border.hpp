#pragma once
// What crosses the border between some files and the rest of the code (docs/adr/0124), read from its facts.
#include <deque>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "brought.hpp"
#include "kk/analysis/analyzer.hpp"
#include "kk/edit/cut.hpp"

namespace kk::edit {

// Which definition a name in a file means. Told by the includes and imports; where nobody can tell, nothing is said.
class Names {
 public:
  // `text`: the content of a file; the variables of a module of Python and JavaScript are read from it, what its imports call things, and
  // what an object of C++ was declared as. It is kept by reference.
  Names(const analysis::IndexFacts& facts, const std::vector<analysis::ResolvedRef>& refs, const std::map<std::string, std::string>& text);

  struct Place {
    std::string file;
    const analysis::DefFact* def = nullptr;
    explicit operator bool() const { return def != nullptr; }
  };
  // "f", "scope::f", "x.f", ".f" and "this.f" as in DefFact::calls: a function, a type that is made, a macro.
  [[nodiscard]] Place called(const std::string& file, const std::string& call) const;
  // A name that is no call: a function given away, a variable of a file.
  [[nodiscard]] Place function(const std::string& file, const std::string& name) const;
  [[nodiscard]] Place variable(const std::string& file, const std::string& name) const;
  // Every definition of this name, declarations only where there is nothing else.
  [[nodiscard]] std::vector<Place> all(const std::string& name) const;
  [[nodiscard]] const std::set<std::string>& included(const std::string& file) const;
  // The modules a file has a name for: "price" -> "shop/price.py". What one of them has under a name.
  [[nodiscard]] std::map<std::string, std::string> modules(const std::string& file) const;
  [[nodiscard]] Place exported(const std::string& module, const std::string& name) const { return exported(module, name, 0); }

  // The definitions of a file and, as one without a name, the code outside of them.
  [[nodiscard]] std::vector<analysis::DefFact> bodies(const std::string& file) const;
  [[nodiscard]] const analysis::IndexFacts& facts() const { return facts_; }

 private:
  [[nodiscard]] Place pick(const std::string& file, const std::string& name, const std::vector<Place>& of) const;
  [[nodiscard]] Place exported(const std::string& module, const std::string& name, int deep) const;
  [[nodiscard]] Place imported(const std::string& file, const std::string& name) const;  // by the name an import gave it
  [[nodiscard]] bool declared(const std::string& file, const std::string& object, const std::string& type) const;
  [[nodiscard]] const std::set<std::string>& objects(const std::string& file, const std::string& method) const;  // C++: what it is called on
  [[nodiscard]] const std::map<std::string, int>& reached(const std::string& file) const;  // file -> includes on the way

  const analysis::IndexFacts& facts_;
  const std::map<std::string, std::string>& text_;
  std::map<std::string, Brought> brought_;
  std::map<std::string, std::set<std::string>> includes_;
  std::deque<analysis::DefFact> variables_;  // of modules
  std::map<std::string, std::vector<Place>, std::less<>> by_name_;  // by the last part of the name
  mutable std::map<std::string, std::map<std::string, int>> reached_;
  mutable std::map<std::string, bool> declared_;
  mutable std::map<std::string, std::set<std::string>> objects_;
};

std::string last_part(std::string_view name);  // "push" of "Ring::push" and "x.push"
// The function as a card writes it: "push(int) -> bool"; a type by its name alone.
project::Port port_of(const analysis::IndexFacts& facts, const Names::Place& at);

// `text`: the content of a file, for what only its words say (const).
Border border_of(const Names& names, const std::set<std::string>& piece, const std::map<std::string, std::string>& text);

}  // namespace kk::edit
