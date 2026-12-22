#pragma once
// The words of the formulas (docs/adr/0095): words.ksl of a project and the predicates that come with Karkas. A type or a
// condition may be a kind of another one (is=) or, for types, a part of it (of=); two conditions may exclude each other (not=).
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/project/claim.hpp"
#include "kk/project/ksl.hpp"
#include "kk/project/model.hpp"
#include "kk/project/rely.hpp"

namespace kk::project {

inline constexpr std::string_view kWordsFile = "words.ksl";

// What an argument of a predicate means for the strength of a claim. In: the block handles any X, a wider X is stronger.
// Out: what it makes is an X, a narrower X is stronger. Inv: only the same word answers.
enum class ArgRole { In, Out, Inv };
std::string_view to_string(ArgRole r);

struct Word {
  std::string name;
  bool condition = false;             // cond: a situation; else type: a thing
  std::vector<std::string> is;        // it is a kind of these
  std::vector<std::string> of;        // it is a part of these (types only)
  std::vector<std::string> excludes;  // it cannot hold together with these (conditions only)
  std::string desc;
  Trivia trivia;
  int line = 0;
};

struct Predicate {
  std::string name;
  std::vector<ArgRole> roles;
  std::vector<std::string> is;
  std::string desc;
  Trivia trivia;
  int line = 0;
  [[nodiscard]] std::string signature() const;  // "displays(in, inv)"
};

struct Area {
  std::string name;
  std::string desc;
  Trivia trivia;
  int line = 0;
};

// "rule C1 on=add,change parses(cli_option, command_line) => displays(cli_option, long_help) "why"": a task that asks for the
// first is expected to come with the others.
struct Rule {
  std::string id;
  std::vector<std::string> on;  // add | change | repair; empty = all
  Claim when;
  std::vector<Claim> expect;
  std::string desc;
  Trivia trivia;
  int line = 0;
};

// words.ksl as it is written.
struct Dictionary {
  std::string project;
  std::vector<Word> words;
  std::vector<Predicate> predicates;
  std::vector<Area> areas;
  std::vector<Rule> rules;
  Trivia header;
  std::vector<std::string> tail;
  std::string file;
  [[nodiscard]] bool empty() const { return words.empty() && predicates.empty() && areas.empty() && rules.empty(); }
};
Result<Dictionary> parse_words(std::string_view text, std::string_view file);
std::string write_words(const Dictionary& d);

struct WordConflict {
  std::string name;
  std::string have, got;  // both meanings: "type is=data", "type is=block"
};
// Adds the words `into` lacks. A word it has with another meaning (the kind, the parents) stays as it is and is returned: a
// human decides. A description said otherwise is no conflict.
std::vector<WordConflict> merge_words(Dictionary& into, const std::vector<Word>& more);

// How the predicate of a claim stands to the one that is asked for.
enum class Kinship { None, Same, Sub, Super, Sibling };

// The dictionary with the standard predicates, ready for questions.
class Words {
 public:
  Words();
  explicit Words(Dictionary d);

  [[nodiscard]] const Dictionary& own() const { return own_; }
  [[nodiscard]] const Word* find(std::string_view name) const;
  // The project's own predicate, else the standard one.
  [[nodiscard]] const Predicate* predicate(std::string_view name) const;
  [[nodiscard]] std::vector<const Predicate*> predicates() const;  // by name
  [[nodiscard]] bool has_area(std::string_view name) const;

  // a is b or a kind of it.
  [[nodiscard]] bool sub(std::string_view a, std::string_view b) const;
  // a is a part of b, or of something that is a kind or a part of b.
  [[nodiscard]] bool within(std::string_view a, std::string_view b) const;
  [[nodiscard]] std::vector<std::string> parts_of(std::string_view b) const;  // the direct ones, by name
  // Two conditions that cannot hold together: said of them or of what they are kinds of, either way round.
  [[nodiscard]] bool excludes(std::string_view a, std::string_view b) const;
  // Of p to q: p is q, a kind of it, more general than it, or both are kinds of a third one.
  [[nodiscard]] Kinship kinship(std::string_view p, std::string_view q) const;
  // The word or predicate of the dictionary that looks most like `name` ("" = none is close).
  [[nodiscard]] std::string nearest(std::string_view name) const;

 private:
  struct Reach {
    std::vector<std::string> kinds;    // what it is a kind of, itself included; sorted
    std::vector<std::string> wholes;   // what it is a part of; sorted
  };
  void index();

  Dictionary own_;
  std::map<std::string, Reach, std::less<>> reach_;
  std::map<std::string, std::vector<std::string>, std::less<>> parts_;
  std::map<std::string, std::vector<std::string>, std::less<>> pred_kinds_;
};

// A problem of the dictionary or of the formula of one card, codes G01 to G23 (docs/adr/0095).
struct FormulaIssue {
  std::string code;
  char severity = 'E';
  std::string message;
  int line = 0;
  int col = 0;
};
std::vector<FormulaIssue> check_words(const Words& w);
std::vector<FormulaIssue> check_formula(const Words& w, const Block& b);

}  // namespace kk::project
