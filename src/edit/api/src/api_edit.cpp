#include "kk/edit/api_edit.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cctype>
#include <initializer_list>
#include <iterator>
#include <map>
#include <optional>
#include <regex>
#include <set>
#include <string_view>
#include <tuple>
#include <utility>

#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/cmake.hpp"
#include "kk/analysis/code_analyzer.hpp"
#include "kk/analysis/code_files.hpp"
#include "kk/analysis/lexical.hpp"
#include "kk/analysis/signature.hpp"
#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/tickets.hpp"

namespace kk::edit {

namespace fs = std::filesystem;

namespace {

// Raw lines (base::split trims; indentation matters here).
std::vector<std::string> raw_lines(const std::string& text) {
  std::vector<std::string> out;
  std::size_t start = 0;
  while (start <= text.size()) {
    auto end = text.find('\n', start);
    if (end == std::string::npos) end = text.size();
    out.push_back(text.substr(start, end - start));
    start = end + 1;
  }
  if (!out.empty() && out.back().empty()) out.pop_back();
  return out;
}

std::string join_lines(const std::vector<std::string>& lines) { return base::join(lines, "\n") + "\n"; }

std::vector<fs::path> api_headers(const project::Schema& schema, const std::string& id) {
  std::vector<fs::path> out;
  std::error_code ec;
  auto dir = schema.block_dir(id) / schema.project.dirs.api;
  if (!fs::is_directory(dir, ec)) return out;
  for (const auto& e : fs::directory_iterator(dir, ec)) {
    auto ext = e.path().extension().string();
    if (e.is_regular_file(ec) && (ext == ".hpp" || ext == ".h" || ext == ".hh")) out.push_back(e.path());
  }
  std::sort(out.begin(), out.end());
  return out;
}

const std::regex& constexpr_re() {
  static const std::regex re(R"(^(\s*)((?:(?:inline|static)\s+)*constexpr)\s)");
  return re;
}

int count_constexpr(const std::string& text) {
  int n = 0;
  for (const auto& l : raw_lines(text)) n += std::regex_search(l, constexpr_re()) ? 1 : 0;
  return n;
}

// The header that takes the constants of a block: the one with the most constexpr lines, else the
// one named after the block, else the only one.
std::optional<fs::path> constants_header(const project::Schema& schema, const std::string& id) {
  auto headers = api_headers(schema, id);
  if (headers.empty()) return std::nullopt;
  std::optional<fs::path> best;
  int most = 0;
  for (const auto& h : headers) {
    auto text = base::read_file(h);
    if (!text) continue;
    int n = count_constexpr(*text);
    if (n > most) {
      most = n;
      best = h;
    }
  }
  if (best) return best;
  for (const auto& h : headers) {
    if (h.stem().string() == project::last_segment(id)) return h;
  }
  return headers.front();
}

bool declares(const std::string& text, const std::string& name) {
  std::regex re("(^|[^A-Za-z0-9_])" + name + R"(\s*(=|\{|;))");
  return std::regex_search(text, re);
}

// A tidy place for the declarations of a std:: type.
std::string std_header(const std::string& token) {
  static const std::map<std::string, std::string> m = {
      {"std::vector", "vector"},   {"std::optional", "optional"}, {"std::string", "string"},   {"std::string_view", "string_view"},
      {"std::span", "span"},       {"std::map", "map"},           {"std::array", "array"},     {"std::pair", "utility"},
      {"std::size_t", "cstddef"},  {"std::int8_t", "cstdint"},    {"std::int16_t", "cstdint"}, {"std::int32_t", "cstdint"},
      {"std::int64_t", "cstdint"}, {"std::uint8_t", "cstdint"},   {"std::uint16_t", "cstdint"}, {"std::uint32_t", "cstdint"},
      {"std::uint64_t", "cstdint"}};
  auto it = m.find(token);
  return it == m.end() ? std::string() : it->second;
}

bool builtin(const std::string& t) {
  static const std::set<std::string> b = {"void", "bool", "char", "int", "unsigned", "long", "short", "float", "double",
                                          "signed", "const", "size_t", "auto"};
  return b.contains(t);
}

std::vector<std::string> identifiers(const std::string& s) {
  static const std::regex re(R"([A-Za-z_][A-Za-z0-9_]*(?:::[A-Za-z_][A-Za-z0-9_]*)*)");
  std::vector<std::string> out;
  for (auto it = std::sregex_iterator(s.begin(), s.end(), re); it != std::sregex_iterator(); ++it) out.push_back(it->str());
  return out;
}

bool declared_type(const std::string& text, const std::string& name) {
  std::regex re("(struct|class|enum\\s+class|enum|using)\\s+" + name + "\\b");
  return std::regex_search(text, re);
}

void add_includes(std::vector<std::string>& lines, const std::set<std::string>& needed) {
  for (const auto& h : needed) {
    std::string inc = "#include <" + h + ">";
    if (std::any_of(lines.begin(), lines.end(), [&](const std::string& l) { return base::trim(l) == inc; })) continue;
    std::size_t at = lines.size();
    for (std::size_t i = 0; i < lines.size(); ++i) {
      if (lines[i].starts_with("#include <")) at = i + 1;
    }
    if (at == lines.size()) {
      at = 0;
      for (std::size_t i = 0; i < lines.size(); ++i) {
        if (lines[i].starts_with("#pragma once")) {
          at = i + 1;
          break;
        }
      }
    }
    lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(at), inc);
  }
}

// A header without its comments, strings, lines of the preprocessor and what stands in an #if 0. Every place stays where it was.
struct HeaderCode {
  enum class Mark { None, If, Else, End };
  std::string code;
  std::vector<Mark> marks;  // what the preprocessor says in each line
  std::vector<int> depths;  // of each line: in how many #ifs it stands; the include guard is none
};

HeaderCode header_code(const std::string& text) {
  HeaderCode out;
  const auto* cpp = project::language_by_id("cpp");
  out.code = cpp == nullptr ? text : analysis::mask_code(*cpp, text, true);
  auto& code = out.code;
  static const std::regex asks(R"(^ifndef\s+(\w+)|^if\s*!\s*defined\s*\(?\s*(\w+)\s*\)?\s*$)"), defines(R"(^define\s+(\w+))");
  std::vector<bool> open;  // the #ifs around the line: does it count
  std::size_t dead = 0;    // how many of them there are at the #if 0 the line stands in
  std::string guard;       // what the line before asks for: "#ifndef RING_H"
  bool more = false;       // the line before ends with a backslash
  for (std::size_t from = 0; from <= code.size();) {
    const auto to = std::min(code.find('\n', from), code.size());
    const auto line = base::trim(std::string_view(code).substr(from, to - from));
    auto mark = HeaderCode::Mark::None;
    const bool said = more || line.starts_with('#');
    if (!more && said) {
      const std::string word(base::trim(line.substr(1)));
      std::smatch m;
      const bool defined = std::regex_search(word, m, defines) && m[1] == guard;
      if (defined && !open.empty()) open.back() = false;
      guard.clear();
      if (word.starts_with("if")) {
        mark = HeaderCode::Mark::If;
        open.push_back(true);
        if (std::regex_search(word, m, asks)) guard = m[1].matched ? m[1] : m[2];
        if (dead == 0 && base::trim(std::string_view(word).substr(2)) == "0") dead = open.size();
      } else if (word.starts_with("el")) {
        mark = HeaderCode::Mark::Else;
        if (dead == open.size()) dead = 0;
      } else if (word.starts_with("endif")) {
        mark = HeaderCode::Mark::End;
        if (dead == open.size()) dead = 0;
        if (!open.empty()) open.pop_back();
      }
    } else if (!line.empty()) {
      guard.clear();
    }
    more = said && line.ends_with('\\');
    if (said || dead != 0) std::fill(code.begin() + static_cast<std::ptrdiff_t>(from), code.begin() + static_cast<std::ptrdiff_t>(to), ' ');
    out.marks.push_back(mark);
    out.depths.push_back(static_cast<int>(std::ranges::count(open, true)));
    from = to + 1;
  }
  return out;
}

struct PureFunction {
  std::size_t from = 0;    // in the line that gives the indentation
  std::size_t end = 0;     // behind its ";"
  std::size_t scope = 0;   // the "{" of its class
  bool nested = false;     // that class stands in another one
  bool sometimes = false;  // it stands in an #if the class does not stand in
};

struct HeaderPlaces {
  enum class In { Body, Class, Space };  // a body: of a function, of a variable, the middle of a list of parameters
  struct Line {
    In in = In::Space;
    std::size_t scope = std::string::npos;  // the last "{" around it
    int depth = 0;                          // in how many #ifs that one stands
    bool operator==(const Line&) const = default;
  };
  std::vector<PureFunction> pure;
  std::vector<Line> lines;  // where each line begins
};

bool word_part(char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; }

std::size_t find_word(std::string_view s, std::string_view w) {
  for (auto at = s.find(w); at != std::string_view::npos; at = s.find(w, at + 1)) {
    if ((at == 0 || !word_part(s[at - 1])) && (at + w.size() == s.size() || !word_part(s[at + w.size()]))) return at;
  }
  return std::string_view::npos;
}

// What stands before a "{" begins a class: "struct alignas(8) Ring : Base", and no function: "template <class T> T get(T n)", "struct Ring make()".
bool begins_class(std::string_view said) {
  const auto has = [](std::string_view s, std::initializer_list<std::string_view> words) { return std::ranges::any_of(words, [&](auto w) { return find_word(s, w) != std::string_view::npos; }); };
  if (!has(said, {"class", "struct", "union"}) || has(said, {"enum"})) return false;
  const auto close = said.rfind(')');
  if (close == std::string_view::npos) return true;
  const auto behind = base::trim(said.substr(close + 1));
  if (behind.empty() || behind.starts_with(':') || behind.starts_with('-') || behind.starts_with('&')) return false;
  const auto first = behind.substr(0, static_cast<std::size_t>(std::ranges::find_if_not(behind, word_part) - behind.begin()));
  return !has(first, {"const", "noexcept", "override", "final", "volatile", "requires", "mutable", "try"});
}

// extern "C" {, RING_NS_BEGIN {
bool begins_space(std::string_view said) {
  said = base::trim(said);
  if (find_word(said, "extern") == 0) return said.find_first_of("()=") == std::string_view::npos && !begins_class(said);
  return said.size() > 2 && std::ranges::all_of(said, [](char c) { return c == '_' || std::isupper(static_cast<unsigned char>(c)) != 0 || std::isdigit(static_cast<unsigned char>(c)) != 0; });
}

// The pure virtual functions of a header, and where its lines stand. "= 0;" alone says nothing: a field, a constant and a counter begin with 0 too.
HeaderPlaces places_of(const HeaderCode& header) {
  using In = HeaderPlaces::In;
  struct Scope {
    std::size_t at = 0, statement = 0;  // its "{", and where the statement before it begins
    In in = In::Body;
    int depth = 0;
  };
  struct State {
    std::vector<Scope> scopes;
    std::size_t from = 0;  // of the statement
    int inside = 0;        // of parentheses: a default argument may have braces
  };
  const std::string_view code = header.code;
  HeaderPlaces out;
  State now;
  std::vector<State> at_if;  // at each #if: every branch begins with it
  std::size_t line = 0;
  for (std::size_t i = 0; i <= code.size(); ++i) {
    if (i == 0 || code[i - 1] == '\n') {
      line += i == 0 ? 0 : 1;
      const auto mark = header.marks[line];
      if (mark == HeaderCode::Mark::If) at_if.push_back(now);
      if (mark == HeaderCode::Mark::Else && !at_if.empty()) now = at_if.back();
      if (mark == HeaderCode::Mark::End && !at_if.empty()) at_if.pop_back();
      for (auto& s : now.scopes) s.depth = std::min(s.depth, header.depths[line]);  // #ifdef __cplusplus / extern "C" { / #endif: what follows stands in no #if
      HeaderPlaces::Line here;
      if (now.inside > 0) here.in = In::Body;
      for (const auto& s : now.scopes) here = {std::min(here.in, s.in), s.at, s.depth};
      out.lines.push_back(here);
    }
    if (i == code.size()) break;
    const char c = code[i];
    if (c == '(') ++now.inside;
    if (c == ')') now.inside = std::max(now.inside - 1, 0);
    if (now.inside > 0 || (c != ';' && c != '{' && c != '}')) continue;
    auto& scopes = now.scopes;
    const auto said = code.substr(now.from, i - now.from);
    if (c == '{') {
      const bool space = find_word(said, "namespace") != std::string_view::npos || begins_space(said);
      scopes.push_back({i, now.from, space ? In::Space : begins_class(said) ? In::Class : In::Body, header.depths[line]});
    } else if (c == '}' && !scopes.empty()) {
      const auto begun = scopes.back().statement;
      scopes.pop_back();
      const auto next = code.find_first_not_of(" \t\r\n", i + 1);
      if (next != std::string_view::npos && (code[next] == '>' || code[next] == ',' || code[next] == ')')) {  // array<int, size_t{4}>
        now.from = begun;
        continue;
      }
    } else if (c == ';' && !scopes.empty()) {
      auto head = base::trim(said);
      const bool zero = head.ends_with('0');
      if (zero) head = base::trim(head.substr(0, head.size() - 1));
      auto at = find_word(said, "virtual");  // it stands in a class, also where a macro begins that: DECLARE_INTERFACE(IRing) {
      if (at == std::string_view::npos && scopes.back().in == In::Class && find_word(said, "override") != std::string_view::npos) at = said.find('(');
      if (zero && head.ends_with('=') && head.find(')') != std::string_view::npos && at != std::string_view::npos) {
        const bool nested = std::any_of(scopes.begin(), std::prev(scopes.end()), [](const Scope& s) { return s.in != In::Space; });
        out.pure.push_back({now.from + at, i + 1, scopes.back().at, nested, header.depths[line] > scopes.back().depth});
      }
    }
    now.from = i + 1;
  }
  return out;
}

// Nothing but comments, and the last of them ends here.
bool only_comments(std::string_view code, std::string_view text) {
  if (!base::trim(code).empty()) return false;
  for (std::size_t i = 0; i < text.size(); ++i) {
    if (text.substr(i).starts_with("//")) return true;
    if (!text.substr(i).starts_with("/*")) continue;
    const auto end = text.find("*/", i + 2);
    if (end == std::string_view::npos) return false;
    i = end + 1;
  }
  return true;
}

}  // namespace

bool is_const_line(std::string_view text) { return text.starts_with("const "); }

std::string cxx_type(std::string_view ksl) {
  std::string s(base::trim(ksl));
  static const std::vector<std::pair<std::regex, std::string>> rules = {
      {std::regex(R"((^|[^:A-Za-z0-9_])(vector|optional|span|map|array)<)"), "$1std::$2<"},
      {std::regex(R"((^|[^:A-Za-z0-9_])(string|string_view|size_t)(?![A-Za-z0-9_]))"), "$1std::$2"},
  };
  for (const auto& [re, replacement] : rules) s = std::regex_replace(s, re, replacement);
  return s;
}

Result<std::vector<ConstLine>> change_constants(const std::vector<project::DiffLine>& diff) {
  std::vector<ConstLine> out;
  static const std::regex re(R"(^const\s+([A-Za-z_][A-Za-z0-9_]*)\s+(\S+)\s+(.+?)\s*(?://\s*(.*))?$)");
  std::string current;
  for (const auto& d : diff) {
    if (d.text.starts_with("@block ")) {
      current = std::string(base::trim(std::string_view(d.text).substr(7)));
      continue;
    }
    if (!is_const_line(d.text)) continue;
    if (d.op != '+') {
      return kk::fail("diff", fmt::format("line {}: a change only adds constants ('+ const ...'); a constant is changed or "
                                          "removed by the worker of its block",
                                          d.line));
    }
    if (current.empty()) return kk::fail("diff", fmt::format("line {}: select the block of the constant first ('~ @block <id>')", d.line));
    std::smatch m;
    if (!std::regex_match(d.text, m, re)) {
      return kk::fail("diff", fmt::format("line {}: write a constant as '+ const <name> <C++ type> <value> // note', "
                                          "e.g. '+ const kPaceStep float 0.05f // per 10 points'",
                                          d.line));
    }
    out.push_back({current, m[1], m[2], std::string(base::trim(m[3].str())), m[4].matched ? std::string(base::trim(m[4].str())) : "",
                   d.line});
  }
  return out;
}

std::string check_constants(const project::Schema& schema, const std::vector<ConstLine>& consts) {
  for (const auto& c : consts) {
    const auto* b = schema.find(c.block);
    if (b == nullptr) return fmt::format("const {}: no block {}", c.name, c.block);
    if (!b->has_code() || b->external()) return fmt::format("const {}: {} has no {}/ of its own to hold it", c.name, c.block, schema.project.dirs.api);
    if (!constants_header(schema, c.block)) return fmt::format("const {}: {} has no {}/ header yet", c.name, c.block, schema.project.dirs.api);
  }
  return {};
}

Result<std::vector<std::string>> write_constants(const project::Schema& schema, const std::vector<ConstLine>& consts) {
  std::vector<std::string> out;
  for (const auto& c : consts) {
    auto header = constants_header(schema, c.block);
    if (!header) return kk::fail("const", fmt::format("{} has no {}/ header for {}", c.block, schema.project.dirs.api, c.name));
    auto text = base::read_file(*header);
    if (!text) return std::unexpected(text.error());
    if (declares(*text, c.name)) continue;
    auto lines = raw_lines(*text);
    // After the last constexpr statement, in its indentation and prefix ("inline constexpr").
    std::size_t at = lines.size();
    std::string indent;
    std::string prefix = "inline constexpr";
    bool found = false;
    for (std::size_t i = 0; i < lines.size(); ++i) {
      std::smatch m;
      if (!std::regex_search(lines[i], m, constexpr_re())) continue;
      indent = m[1];
      prefix = std::regex_replace(m[2].str(), std::regex(R"(\s+)"), " ");
      std::size_t end = i;
      while (end < lines.size() && lines[end].find(';') == std::string::npos) ++end;
      at = std::min(end + 1, lines.size());
      found = true;
    }
    if (!found) {
      for (std::size_t i = lines.size(); i-- > 0;) {
        if (std::regex_search(lines[i], std::regex(R"(^\s*\}\s*//\s*namespace)"))) {
          at = i;
          break;
        }
      }
    }
    std::string line = fmt::format("{}{} {} {} = {};{}", indent, prefix, c.type, c.name, c.value, c.note.empty() ? "" : "  // " + c.note);
    lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(at), line);
    if (auto w = base::write_file(*header, join_lines(lines)); !w) return std::unexpected(w.error());
    out.push_back(fmt::format("{}: {} {} = {} written to {}/{}", c.block, c.type, c.name, c.value, schema.project.dirs.api, header->filename().string()));
  }
  return out;
}

std::vector<std::string> write_declarations(const project::Schema& schema, const std::vector<project::DiffLine>& diff) {
  std::vector<std::string> out;
  std::string current;
  bool fresh = false;
  for (const auto& d : diff) {
    if (d.text.starts_with("@block ")) {
      current = std::string(base::trim(std::string_view(d.text).substr(7)));
      fresh = d.op == '+';  // a new block gets its api/ from the architect
      continue;
    }
    if (d.op != '+' || !d.text.starts_with("fn ") || current.empty() || fresh) continue;
    const auto* b = schema.find(current);
    if (b == nullptr || b->kind != project::BlockKind::Leaf || b->external()) continue;
    auto headers = api_headers(schema, current);
    std::optional<fs::path> header;
    for (const auto& h : headers) {
      if (h.stem().string() == project::last_segment(current)) header = h;
    }
    if (!header && headers.size() == 1) header = headers.front();
    if (!header) continue;
    auto parsed = project::parse_block_text("@block " + current + "\n" + d.text + "\n", "diff");
    if (!parsed) continue;
    const project::Port* fn = nullptr;
    for (const auto& p : parsed->ports) {
      if (p.dir == project::PortDir::Fn) fn = &p;
    }
    if (fn == nullptr) continue;
    auto text = base::read_file(*header);
    if (!text) continue;
    if (std::regex_search(*text, std::regex("(^|[^A-Za-z0-9_])" + fn->name + R"(\s*\()"))) continue;  // declared already
    std::string ret = fn->ret.empty() ? "void" : cxx_type(fn->ret);
    std::vector<std::string> params;
    for (const auto& p : fn->params) params.push_back(cxx_type(p));
    // Every type must be one this header can take as it is.
    std::set<std::string> includes;
    bool known = true;
    auto check = [&](const std::string& t, bool param) {
      auto ids = identifiers(t);
      if (param && ids.size() >= 2 && !builtin(ids.back()) && !ids.back().starts_with("std::")) ids.pop_back();  // its name
      for (const auto& id : ids) {
        if (builtin(id)) continue;
        if (id.starts_with("std::")) {
          auto h = std_header(id);
          if (h.empty()) known = false;
          else includes.insert(h);
          continue;
        }
        if (!declared_type(*text, id)) known = false;
      }
    };
    check(ret, false);
    for (const auto& p : params) check(p, true);
    if (!known || ret.find('[') != std::string::npos ||
        std::any_of(params.begin(), params.end(), [](const std::string& p) { return p.find('[') != std::string::npos; })) {
      continue;
    }
    std::vector<std::string> lines;
    std::string decl;
    const auto args = base::join(params, ", ");
    const auto header_text = header_code(*text);
    const auto places = places_of(header_text);
    if (const auto& pure = places.pure; !pure.empty()) {
      int destructors = 0;
      for (const auto& l : raw_lines(*text)) destructors += l.find("virtual ~") != std::string::npos ? 1 : 0;
      const auto last = std::ranges::find_last(pure, false, &PureFunction::sometimes).begin();
      // Of several interfaces, in a class or compiled only sometimes: where it goes is not the program's guess.
      const bool unclear = destructors > 1 || last == pure.end() || last->nested || std::ranges::any_of(pure, [&](const PureFunction& p) { return p.scope != last->scope; });
      if (unclear) continue;
      decl = fmt::format("virtual {} {}({}) = 0;", ret, fn->name, args);
      const auto line = text->rfind('\n', last->from) + 1;
      const auto line_end = std::min(text->find('\n', last->end), text->size());
      const auto behind = [&](const std::string& s) { return std::string_view(s).substr(last->end, line_end - last->end); };
      if (only_comments(behind(header_text.code), behind(*text))) {
        text->insert(line_end, "\n" + text->substr(line, text->find_first_not_of(" \t", line) - line) + decl);
      } else {
        text->insert(last->end, " " + decl);  // struct IRing { virtual int size() = 0; };
      }
      lines = raw_lines(*text);
    } else {
      static const std::regex free_fn(
          R"(^(\s*)(?!return\b|using\b|typedef\b|friend\b|static_assert\b|delete\b)[A-Za-z_][A-Za-z0-9_:<>,\*& ]*[\s\*&]([A-Za-z_][A-Za-z0-9_]*)\s*\([^;{}]*\)\s*(const\s*)?;\s*(//.*)?$)");
      lines = raw_lines(*text);
      // Outside of every class and every #if, if the header has such a place, and as far to the left as it has one.
      std::optional<std::size_t> last;
      std::tuple<int, int, std::size_t> best;
      const auto code = raw_lines(header_text.code);
      for (std::size_t i = 0; i < code.size() && i < lines.size(); ++i) {
        std::smatch m;
        if (places.lines[i].in == HeaderPlaces::In::Body || !std::regex_match(code[i], m, free_fn)) continue;
        const std::tuple place(places.lines[i].in == HeaderPlaces::In::Space ? 0 : 1, header_text.depths[i], static_cast<std::size_t>(m[1].length()));
        if (last && place > best) continue;
        best = place;
        last = i;
      }
      if (!last) continue;
      const auto indent = lines[*last].substr(0, std::get<2>(best));
      const auto here = places.lines[*last];
      if (header_text.depths[*last] > here.depth) {  // compiled only sometimes, and what it stands in is not: behind its #endif
        while (*last + 1 < code.size() && header_text.depths[*last] > here.depth) ++*last;
        if (*last + 1 >= places.lines.size() || places.lines[*last + 1] != here) continue;
      }
      decl = fmt::format("{}{} {}({});", indent, ret, fn->name, args);
      lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(*last + 1), decl);
    }
    add_includes(lines, includes);
    if (!base::write_file(*header, join_lines(lines))) continue;
    out.push_back(fmt::format("{}: declared `{}` in {}/{}", current, std::string(base::trim(decl)), schema.project.dirs.api, header->filename().string()));
  }
  return out;
}

// --- the header of a block that has none (ADR 0085) ---------------------------------------------

namespace {

// The last part of a name ("shared_types::Vec2" -> "Vec2").
std::string last_name(const std::string& name) {
  auto at = name.rfind("::");
  return at == std::string::npos ? name : name.substr(at + 2);
}

// A parameter of a card as C++: "dt_ms: int" -> "int dt_ms", "int" and "const unsigned char*" as they are.
std::pair<std::string, std::string> card_param(const std::string& p) {
  static const std::regex named(R"(^\s*([A-Za-z_]\w*)\s*:(?!:)\s*(.+)$)");
  std::smatch m;
  if (std::regex_match(p, m, named)) return {cxx_type(m[2].str()), m[1].str()};
  return {cxx_type(p), std::string()};
}

struct TypeHome {
  std::string header;  // how it is included
  std::string scope;   // its namespace
};

}  // namespace

Result<ApiFromCard> write_missing_api(const project::Schema& schema, const std::vector<std::string>& scope) {
  ApiFromCard out;
  if (!project::project_has_cpp(schema.project) || analysis::has_own_cmake(schema.root)) return out;
  const auto& dirs = schema.project.dirs;
  const auto files = analysis::collect_code_files(schema);
  const auto analyzer = analysis::code_analyzer();
  auto symbols_of = [&](const std::string& block, const std::string& role) {
    std::vector<std::pair<std::string, analysis::SymbolFact>> found;  // (file, symbol)
    for (const auto& f : files) {
      if (f.block != block || f.role != role || f.skeleton) continue;
      auto text = base::read_file(schema.root / f.path);
      if (!text) continue;
      for (auto& s : analyzer->analyze(f, *text).symbols) found.emplace_back(f.path, std::move(s));
    }
    return found;
  };
  const auto links = schema.links();
  for (const auto& b : schema.blocks) {
    if ((b.kind != project::BlockKind::Leaf && b.kind != project::BlockKind::Shared) || b.external()) continue;
    if (std::none_of(b.ports.begin(), b.ports.end(), [](const project::Port& p) { return p.dir == project::PortDir::Fn; })) continue;
    if (!project::in_scope(scope, b.id)) continue;
    auto has = [&](const std::string& role) {
      return std::any_of(files.begin(), files.end(), [&](const analysis::CodeFile& f) { return f.block == b.id && f.role == role && !f.skeleton; });
    };
    const bool cpp = std::any_of(files.begin(), files.end(), [&](const analysis::CodeFile& f) {
      const auto* lang = project::language_of(f.path);
      return f.block == b.id && f.role == "impl" && lang != nullptr && lang->id == "cpp";
    });
    if (has("api") || !has("impl") || !cpp) continue;  // it has one, or no code yet: its architect or worker writes api/

    const auto own = symbols_of(b.id, "impl");
    std::map<std::string, TypeHome> types;
    for (const auto& n : project::allowed_api_blocks(schema, b.id, links)) {
      for (const auto& [file, s] : symbols_of(n, "api")) {
        if (s.kind != "class" && s.kind != "struct" && s.kind != "enum" && s.kind != "alias") continue;
        const auto dir = base::rel_str(schema.root, schema.block_dir(n) / dirs.api);
        types.emplace(s.name, TypeHome{file.substr(std::min(file.size(), dir.size() + 1)), s.scope});
      }
    }
    std::string ns;
    std::string why;
    std::set<std::string> std_includes, includes, usings;
    std::vector<std::string> decls;
    auto need = [&](const std::string& type) {
      for (const auto& id : identifiers(type)) {
        if (builtin(id)) continue;
        if (auto h = std_header(id); !h.empty()) {
          std_includes.insert(h);
          continue;
        }
        auto home = types.find(last_name(id));
        if (home == types.end()) {
          if (why.empty()) why = fmt::format("no block it uses declares the type {}", id);
          continue;
        }
        includes.insert(home->second.header);
        if (id == last_name(id) && !home->second.scope.empty()) usings.insert(home->second.scope + "::" + id);
      }
    };
    for (const auto& p : b.ports) {
      if (p.dir != project::PortDir::Fn || !why.empty()) continue;
      // The definition in the code says the exact types and the namespace; without one the card does.
      const analysis::SymbolFact* def = nullptr;
      for (const auto& [file, s] : own) {
        if (s.name != p.name || s.params != static_cast<int>(p.params.size())) continue;
        if (s.kind == "method") {
          why = fmt::format("{} is a member of {}, whose shape the card does not say", p.name, s.scope);
        } else if (s.kind == "function" && !s.scope.ends_with("::") && !base::contains(s.scope, "::::")) {
          def = &s;
        }
      }
      if (!why.empty()) break;
      std::string ret = p.ret.empty() ? "void" : cxx_type(p.ret);
      std::vector<std::pair<std::string, std::string>> params;
      for (const auto& q : p.params) params.push_back(card_param(q));
      if (def != nullptr) {
        auto sig = analysis::decode_signature(def->signature);
        ret = sig.ret;
        params = sig.params;
        if (ns.empty()) ns = def->scope;
      }
      need(ret);
      std::vector<std::string> args;
      for (const auto& [type, name] : params) {
        need(type);
        if (type.find('[') != std::string::npos) why = fmt::format("the type {} of {} is no C++ type", type, p.name);
        args.push_back(name.empty() ? type : type + " " + name);
      }
      if (ret.find('[') != std::string::npos) why = fmt::format("the type {} of {} is no C++ type", ret, p.name);
      decls.push_back(fmt::format("{} {}({});", ret, p.name, base::join(args, ", ")));
    }
    if (!why.empty()) {
      out.left.push_back(fmt::format("{}: {}", b.id, why));
      continue;
    }
    if (ns.empty()) ns = project::target_name(b.id);
    std::string text = fmt::format("#pragma once\n// The contract of {}, written by Karkas from the fn lines of its card (it had no header).\n", b.id);
    for (const auto& h : std_includes) text += fmt::format("#include <{}>\n", h);
    if (!std_includes.empty() && !includes.empty()) text += "\n";
    for (const auto& h : includes) text += fmt::format("#include \"{}\"\n", h);
    text += fmt::format("\nnamespace {} {{\n\n", ns);
    for (const auto& u : usings) {
      if (!u.starts_with(ns + "::")) text += fmt::format("using {};\n", u);
    }
    if (!usings.empty()) text += "\n";
    for (const auto& line : decls) text += line + "\n";
    text += fmt::format("\n}}  // namespace {}\n", ns);
    const auto path = schema.block_dir(b.id) / dirs.api / (project::last_segment(b.id) + ".hpp");
    if (auto w = base::write_file(path, text); !w) return std::unexpected(w.error());
    out.written.push_back(base::rel_str(schema.root, path));
  }
  return out;
}

}  // namespace kk::edit
