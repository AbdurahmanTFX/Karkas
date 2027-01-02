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
    char other = 0;  // a second name: one of them is enough, or both are asked for
    bool other_is = false, any = false;
    [[nodiscard]] std::string line() const {
      if (other == 0) return std::string(is ? "#ifdef " : "#ifndef ") + name;
      const auto said = [](char n, bool yes) { return std::string(yes ? "defined(" : "!defined(") + n + ")"; };
      return "#if " + said(name, is) + (any ? " || " : " && ") + said(other, other_is);
    }
    [[nodiscard]] Asked no() const { return {name, !is, other, !other_is, !any}; }
  };
  Asked ask() {
    Asked a{static_cast<char>('A' + below(kNames)), below(2) == 0};
    if (below(4) == 0) a.other = static_cast<char>('A' + below(kNames)), a.other_is = below(2) == 0, a.any = below(2) == 0;
    return a;
  }
  void begin(const Asked& a) { add(a.line()); }

  void steps(int depth) {
    for (int i = 1 + below(2); i > 0; --i) step(depth);
  }

  void step(int depth) {
    const auto a = ask();
    switch (depth > 0 ? below(10) : 0) {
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
        return begin(a.no()), add("  }"), add("#endif");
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
      case 7:  // its end is in each branch of another #if
        begin(a), add("  if (" + call() + ") {"), add("#endif"), begin(ask());
        steps(depth - 1);
        begin(a), add("  }"), add("#endif"), add("#else");
        steps(depth - 1);
        return begin(a), add("  }"), add("#endif"), add("#endif");
      case 8: return cut(depth);
      default: return statement();
    }
  }

  // The braces close in every branch, and the #if cuts a statement in two.
  void cut(int depth) {
    const auto body = [&] { steps(depth - 1), add("  }"); };
    switch (below(6)) {
      case 0:
        add("  if (" + call() + ") {"), body();
        begin(ask()), add("  else if (" + call() + ") {"), body(), add("#endif");
        return add("  else {"), body();
      case 1: return add("  if (" + call()), begin(ask()), add("      && " + call()), add("#endif"), add("  ) {"), body();
      case 2: return add("  for (int i = 0;"), begin(ask()), add("       i < " + call() + ";"), add("#else"), add("       i > " + call() + ";"), add("#endif"), add("       ++i) {"), body();
      case 3: return add("  Values v{"), add("      1,"), begin(ask()), add("      " + call() + ","), add("#else"), add("      {2, 3},"), add("#endif"), add("  };");
      case 4: return begin(ask()), add("  if (" + call() + ")"), add("#else"), add("  while (" + call() + ")"), add("#endif"), add("  {"), body();
      default: return add("  run(" + call() + ","), begin(ask()), add("      " + call() + ","), add("#endif"), add("      " + call() + ");");
    }
  }

  void statement() {
    switch (below(12)) {
      case 0: return add("  out << " + call() + " << Hex{1};");
      case 1: return add("  Values v(" + call() + ", 2), w{3};");
      case 2: return add("  run(1, [&] {"), add("    " + call() + ";"), add("  });");
      case 3: return add("  const int n[] = {" + call() + ","), add("    2};");
      default: return add("  " + call() + ";");
    }
  }

  // One that has more than its body in braces, or its brace behind an #endif.
  void other_function() {
    const auto f = name("f"), s = name("S");
    switch (below(10)) {
      case 0: add(s + "::" + s + "(int n) : a{n} {"); break;
      case 1: add(s + "::" + s + "(int n)"), add("    : a{n}"), add("    , b(" + call() + ")"), add("    , c{1} {"); break;
      case 2: add("int " + f + "(Values v = Values{}"), add("    , int n = 2) {"); break;
      case 3: begin(ask()), add("int " + f + "(int n)"), add("#else"), add("int " + f + "(long n)"), add("#endif"), add("{"); break;
      case 4: add("int " + f + "(int n)"), begin(ask()), add("    noexcept"), add("#endif"), add("{"); break;
      case 5: add("int " + f + "(int n"), begin(ask()), add("    , long m = " + call()), add("#endif"), add(") {"); break;
      case 6: begin(ask()), add(s + "::" + s + "(int n) : a{n}"), add("#else"), add(s + "::" + s + "() : a{1}"), add("#endif"), add("{"); break;
      case 7: add(s + "::" + s + "(int n)"), add("    : a(n),"), begin(ask()), add("      b(n),"), add("#endif"), add("      c{n} {"); break;
      case 8: {  // a body in each branch
        add("int " + f + "(int n) const"), begin(ask()), add("{"), steps(1), add("}"), add("#else"), add("{");
        steps(1);
        return add("}"), add("#endif");
      }
      default:
        add("int " + f + "(int n) try {");
        steps(2);
        add("}"), add("catch (...) {");
    }
    steps(2);
    add("}");
  }

  void type() {
    const auto t = name("T");
    switch (below(6)) {
      case 0: return add("typedef enum"), add("{"), add("  X" + t), add("}"), add(t + ";");
      case 1: return add("template <class T> concept " + t + " = requires(T t) { t.a(); };");
      case 2: return add("extern int " + name("g") + "(int n) LIB_PURE;");
      case 4: {
        add("struct " + t + " {");
        for (int i = 0; i < 2; ++i) begin(ask()), add("  template <class T>"), add("#endif"), add("  int " + name("f") + "(T n) { return " + call() + "; }");
        return add("};");
      }
      case 3: return add("class " + t), begin(ask()), add("    : public Base"), add("#endif"), add("{"), function(), add("};");
      default: add("class " + t + " : public Base<int> {"), function(), other_function(), add("};");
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
        default: below(3) > 0 ? function() : below(2) == 0 ? other_function() : type();
      }
    }
  }

  std::mt19937 random_;
  int count_ = 0;
};

bool holds(const std::string& line, int setting) {
  const auto is = [&](std::size_t at) { return ((setting >> (line[at] - 'A')) & 1) == 1; };
  if (!line.starts_with("#if ")) return is(line.size() - 1) == line.starts_with("#ifdef");
  const auto first = line.find('('), second = line.rfind('(');
  const bool a = is(first + 1) != (line[4] == '!'), b = is(second + 1) != (line[second - 8] == '!');
  return line.find("||") != std::string::npos ? a || b : a && b;
}

// Without the branches of other settings; every line stays where it was.
std::string with(const std::vector<std::string>& lines, int setting) {
  std::string out;
  std::vector<bool> kept{true};
  std::vector<bool> is;
  for (const auto& l : lines) {
    const bool code = !l.starts_with('#');
    if (l.starts_with("#if")) {
      is.push_back(holds(l, setting));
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
  std::set<std::pair<std::string, int>> calls;                        // with their lines
};

void look(const std::string& code, Seen& out) {
  const auto facts = analysis::analyze_cpp(code, true);
  for (const auto& d : facts.defs) {
    if (d.kind == "function") out.functions[d.name].insert(d.calls.begin(), d.calls.end());
  }
  for (const auto& s : facts.symbols) out.symbols[{s.name, s.line}].insert(s.scope);
  for (const auto& r : facts.refs) {
    if (r.kind == "call") out.calls.insert({r.target, r.line});
  }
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
  for (const auto& c : want.calls) {
    if (!is.calls.contains(c)) out += "no call of " + c.first + " in line " + std::to_string(c.second) + "\n";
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
