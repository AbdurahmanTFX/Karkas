#pragma once
// The code of a file as the search through its #ifs goes along it: its braces and semicolons, the #ifs whose branches leave braces open, and
// where each of their branches begins.
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "conditions.hpp"
#include "cpp_tokens.hpp"

namespace kk::analysis {

// A piece of a branch: braces, or an #if that leaves some open.
struct Step {
  int depth = 0, low = 0;
  std::size_t group = npos;
};

struct Branch {
  Condition when;                          // of its own line
  Settings taken;                          // with what the branches before it say
  Settings fails;                          // what the next one begins with: neither it nor one before it
  Settings there;                          // with what the #ifs around it say; those exclude it: as if it stood alone
  std::size_t line = 0, from = 0, to = 0;  // where its directive begins, its code
  int depth = 0, low = 0;                  // the braces it leaves open; below 0: it closes those of others
  std::vector<std::size_t> inner;          // the #ifs in it
  std::vector<Step> steps;                 // what the depth is made of
  bool empty = false, closes_only = false;  // it has no code, nothing but "}"
  bool place = false;                      // what it leaves open is a namespace or extern "C"
  bool only_place = false;                 // and it has nothing else
  bool macro_place = false;                // #ifdef LIB_SPACE, namespace LIB_SPACE {: nobody knows its name
  bool unfinished = false;                 // it ends in a statement that is no if or for, and has no "{" yet
  bool heads = false;                      // and that is the head of a function or of a type
  bool waits = false;                      // and it ends in ":" or ","
  std::string head;                        // the name of what its first open brace belongs to: of a function, of a class
  std::size_t entry = 0;                   // its first event
};

struct Group {
  std::vector<Branch> branches;
  std::size_t end = 0;             // behind the #endif
  std::size_t around = npos, in = 0;  // the #if it stands in and the branch of that
  bool open = false;               // a branch does not close what it opens, or closes what it did not open, or the "{" of its head stands behind
  bool one_of = false;             // #if, #elif and no #else, and each opens the same: one of them is always there
  bool border = false;             // it only begins or ends a namespace or extern "C"
  bool language = false;           // #ifdef __cplusplus / extern "C" { / #endif, or its end: the code is the same without it
  bool uneven = false;             // it closes all it opens with some settings only: in a definition it is a choice as an open one
  bool holds_open = false;         // it closes all it opens, and one in it does not, or it says in which namespace its code is
  std::size_t at = 0, after = 0;   // its first event and the one behind it
  [[nodiscard]] std::size_t begin() const { return branches.front().line; }
};

// What stands between two of ";", "{" and "}".
struct Statement {
  std::size_t from = npos;  // npos: nothing yet
  std::size_t place = npos;  // where its namespace or extern begins: a macro may stand before that
  std::int16_t indent = 0;  // of the line it begins in
  std::uint8_t words = 0;   // before a "(", the most there are
  bool named : 1 = false;   // it says namespace
  bool linked : 1 = false;  // extern "C"
  bool type : 1 = false;    // class, struct, union, enum, and no "(" behind that
  bool step : 1 = false;    // if, for, return ...
  bool lambda : 1 = false;
  bool call : 1 = false;    // it has a "("
  bool value : 1 = false;   // it has a "="
  bool old_head : 1 = false;  // two words behind the ")": int f(a) int a;
  bool joined : 1 = false;  // it may have begun in the #if before it, or before that, or before the "{" of an a{1}
  bool needs : 1 = false;   // requires (T t) {: what asks for it comes behind the "}"
  bool sum : 1 = false;     // a sign no head of a function has: out << name(p) << Hex{

  [[nodiscard]] bool function() const { return call && !type && !value && !step && !lambda && !sum && words > 1; }
  [[nodiscard]] bool holder() const { return type && !value; }
};

struct Event {
  enum class Kind : std::uint8_t {
    Open,    // "{"
    Close,   // "}"
    Stop,    // ";"
    If,      // one of its branches is taken
    Said,    // the statement a branch ends in
    Jump,    // to what follows the #if
    Enter,   // a branch of an #if that closes what it opens: all of them are gone through, where it is no choice
    Leave,
  };
  // What follows a "}".
  enum class Then : std::uint8_t {
    Other,
    End,    // ";"
    Sign,   // none that begins a definition: a{1}, b{2} {
    Catch,
    Word,   // in the same line
    Below,  // a word in a line below
  };
  Kind kind;
  Then then = Then::Other;
  bool leads = false;        // the first thing in its line
  bool in_call = false;      // ";": in the brackets of a macro, DEFINE_TABLE(int, int key; int value;, 16)
  std::int16_t indent = 0;   // of its line
  std::uint32_t group = 0, branch = 0;
  std::size_t from = 0, to = 0;
  Statement said{};
};

struct BranchCode {
  explicit BranchCode(std::string_view code);
  std::string_view code;
  Conditions names;
  std::vector<Group> groups;   // by their #if
  std::vector<Event> events;   // none: no #if leaves a brace open
  std::vector<std::size_t> last_use;  // of each name: the last event that asks for it

 private:
  struct Line {
    std::size_t from, group, branch;
    bool end;
  };
  void read();
  void begin(Group& g, Condition when, const Token& t);
  void end(Group& g, const Token& t, const Settings& around);
  void look_at(Group& g) const;
  void weigh(Branch& b, Group& g, const Settings& around) const;
  [[nodiscard]] Event::Then behind(const Token& close, std::size_t line) const;
  Step weight(const Branch& b, Truth& truth, bool even) const;
  [[nodiscard]] bool opens_with(const Branch& b, const Truth& here) const;
  void look_at_open(Branch& b) const;
  void other_branches(const Branch& b, std::vector<std::pair<std::size_t, std::size_t>>& out) const;
  [[nodiscard]] bool says(const Branch& b) const;
  [[nodiscard]] std::string braces(const Branch& b) const;
  void languages();
  void macro_places();
  void write_events();
  std::vector<Line> lines_;  // #if, #else, #endif
  mutable std::size_t left_ = 1000000;  // so many steps may still be gone to weigh the branches
};

}  // namespace kk::analysis
