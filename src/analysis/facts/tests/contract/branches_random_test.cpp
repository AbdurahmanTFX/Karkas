// Random programs full of #ifs that leave braces open. What is read of one has to be what its settings have together: the same program is read
// once for each of them, with the other branches taken out by hand.
#include <doctest/doctest.h>

#include <cstdlib>
#include <map>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "kk/analysis/cpp_facts.hpp"

using namespace kk;

namespace {

constexpr int kNames = 3;

class Program {
 public:
  explicit Program(unsigned seed) : random_(seed) { outside(3); }
  std::vector<std::string> lines;

 private:
  int below(int n) { return static_cast<int>(random_() % static_cast<unsigned>(n)); }
  void add(std::string line) { lines.push_back(std::move(line)); }
  std::string name(const char* kind) { return kind + std::to_string(++count_); }
  std::string call() { return name("c") + "()"; }

  struct Asked {
    char name;
    bool is;
    [[nodiscard]] std::string line() const { return std::string(is ? "#ifdef " : "#ifndef ") + name; }
  };
  Asked ask() { return {static_cast<char>('A' + below(kNames)), below(2) == 0}; }
  void begin(const Asked& a) { add(a.line()); }

  void steps(int depth) {
    for (int i = 1 + below(2); i > 0; --i) step(depth);
  }

  void step(int depth) {
    const auto a = ask();
    switch (depth > 0 ? below(7) : 0) {
      case 1:  // it opens in both
        begin(a), add("  if (" + call() + ") {"), add("#else"), add("  while (" + call() + ") {"), add("#endif");
        steps(depth - 1);
        return add("  }");
      case 2:  // in one, and its end is in another #if
        begin(a), add("  if (" + call() + ") {"), add("#endif");
        steps(depth - 1);
        return begin(a), add("  }"), add("#endif");
      case 3:  // it is closed by either of two
        add("  if (" + call() + ") {");
        steps(depth - 1);
        begin(a), add("  }"), add("#endif");
        steps(depth - 1);
        return begin({a.name, !a.is}), add("  }"), add("#endif");
      case 4:  // one of them goes on
        add("  if (" + call() + ") {");
        steps(depth - 1);
        begin(a), add("  } else {"), add("  " + call() + ";"), add("  }"), add("#else"), add("  }");
        return add("#endif");
      case 5:
        begin(a);
        steps(depth - 1);
        return add("#endif");
      case 6:
        add("  for (;;) {");
        steps(depth - 1);
        return add("  }");
      default: return add("  " + call() + ";");
    }
  }

  void function() {
    const auto f = name("f");
    if (below(3) == 0) begin(ask()), add("int " + f + "(int n) {"), add("#else"), add("int " + f + "(long n) {"), add("#endif");
    else add("int " + f + "(int n) {");
    steps(2);
    add("}");
  }

  void outside(int depth) {
    for (int i = 1 + below(3); i > 0; --i) {
      const auto a = ask();
      switch (depth > 0 ? below(5) : 0) {
        case 1:
          add("namespace " + name("n") + " {");
          outside(depth - 1);
          add("}");
          break;
        case 2:
          begin(a), add("namespace " + name("n") + " {"), add("#endif");
          outside(depth - 1);
          begin(a), add("}"), add("#endif");
          break;
        case 3:
          begin(a), add("namespace " + name("n") + " {"), add("#else"), add("namespace " + name("n") + " {"), add("#endif");
          outside(depth - 1);
          add("}");
          break;
        case 4:
          begin(a);
          outside(depth - 1);
          add("#endif");
          break;
        default: function();
      }
    }
  }

  std::mt19937 random_;
  int count_ = 0;
};

// Without the branches of other settings; every line stays where it was.
std::string with(const std::vector<std::string>& lines, int setting) {
  std::string out;
  std::vector<bool> kept{true};
  std::vector<bool> is;
  for (const auto& l : lines) {
    const bool code = !l.starts_with('#');
    if (l.starts_with("#if")) {
      is.push_back(((setting >> (l.back() - 'A')) & 1) == (l.starts_with("#ifdef") ? 1 : 0));
      kept.push_back(kept.back() && is.back());
    } else if (l == "#else") {
      kept.back() = kept[kept.size() - 2] && !is.back();
    } else if (l == "#endif") {
      kept.pop_back();
      is.pop_back();
    }
    out += (code && kept.back() ? l : std::string()) + "\n";
  }
  return out;
}

struct Seen {
  std::map<std::string, std::set<std::string>> functions;             // with their calls
  std::map<std::pair<std::string, int>, std::set<std::string>> symbols;  // with their scopes
};

void look(const std::string& code, Seen& out) {
  const auto facts = analysis::analyze_cpp(code, true);
  for (const auto& d : facts.defs) {
    if (d.kind == "function") out.functions[d.name].insert(d.calls.begin(), d.calls.end());
  }
  for (const auto& s : facts.symbols) out.symbols[{s.name, s.line}].insert(s.scope);
}

// What no setting has may be there all the same: #ifdef A in an #ifndef A is read as any other code.
std::string differences(const Seen& is, const Seen& want) {
  std::string out;
  for (const auto& [name, calls] : want.functions) {
    const auto f = is.functions.find(name);
    if (f == is.functions.end()) {
      out += name + " is missing\n";
      continue;
    }
    for (const auto& c : calls) {
      if (!f->second.contains(c)) out += name + " does not call " + c + "\n";
    }
  }
  for (const auto& [at, scopes] : want.symbols) {
    const auto s = is.symbols.find(at);
    if (s == is.symbols.end()) out += at.first + ":" + std::to_string(at.second) + " is missing\n";
    else if (!scopes.contains(*s->second.begin())) out += at.first + ":" + std::to_string(at.second) + " is in [" + *s->second.begin() + "], not in [" + *scopes.begin() + "]\n";
  }
  return out;
}

}  // namespace

// KK_RANDOM_PROGRAMS="60 5000" tries those from 60 to 5000.
TEST_CASE("branches: a random program gives what all its settings give together") {
  unsigned seed = 0, end = 60;
  if (const char* other = std::getenv("KK_RANDOM_PROGRAMS")) std::istringstream(other) >> seed >> end;
  for (; seed < end; ++seed) {
    const Program program(seed);
    std::string code;
    for (const auto& l : program.lines) code += l + "\n";
    Seen is, want;
    look(code, is);
    for (int setting = 0; setting < (1 << kNames); ++setting) look(with(program.lines, setting), want);
    const auto wrong = differences(is, want);
    CHECK_MESSAGE(wrong.empty(), "program " << seed << " of " << program.lines.size() << " lines\n" << wrong);
  }
}
