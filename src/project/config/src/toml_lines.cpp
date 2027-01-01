#include "kk/project/toml_lines.hpp"

#include <algorithm>
#include <cstddef>

#include "kk/base/text.hpp"

namespace kk::project {

namespace {

// Where a value may go on over the end of its line.
struct Reader {
  std::string_view quotes;  // of a text in three quotes that is open
  int depth = 0;            // of the lists and tables that are open

  [[nodiscard]] bool open() const { return !quotes.empty() || depth > 0; }

  void read(std::string_view s) {
    for (std::size_t i = 0; i < s.size();) {
      if (!quotes.empty()) {
        if (quotes.front() == '"' && s[i] == '\\') {
          i += 2;
        } else if (s.substr(i).starts_with(quotes)) {
          i += 3;
          while (i < s.size() && s[i] == quotes.front()) ++i;  // a quote of the text right before its end
          quotes = {};
        } else {
          ++i;
        }
        continue;
      }
      const char c = s[i];
      if (c == '#') return;
      if (c == '"' || c == '\'') {
        const std::string_view three = c == '"' ? "\"\"\"" : "'''";
        if (s.substr(i).starts_with(three)) {
          quotes = three;
          i += 3;
          continue;
        }
        for (++i; i < s.size() && s[i] != c; ++i) {
          if (c == '"' && s[i] == '\\') ++i;
        }
      } else if (c == '[' || c == '{') {
        ++depth;
      } else if (c == ']' || c == '}') {
        --depth;
      }
      ++i;
    }
  }
};

// A name of TOML without its quotes and the space around its dots: models . "strong" -> models.strong
std::string plain_name(std::string_view s) {
  std::string out;
  char quote = 0;
  for (const char c : s) {
    if (quote != 0 ? c == quote : c == '"' || c == '\'') quote = quote != 0 ? '\0' : c;
    else if (quote != 0 || (c != ' ' && c != '\t')) out += c;
  }
  return out;
}

// Up to the first `end` outside of quotes; npos = there is none.
std::size_t up_to(std::string_view s, char end) {
  char quote = 0;
  for (std::size_t i = 0; i < s.size(); ++i) {
    if (quote != 0) {
      if (s[i] == quote) quote = 0;
    } else if (s[i] == end) {
      return i;
    } else if (s[i] == '#') {
      return std::string_view::npos;
    } else if (s[i] == '"' || s[i] == '\'') {
      quote = s[i];
    }
  }
  return std::string_view::npos;
}

}  // namespace

std::vector<TomlLine> toml_lines(std::string_view text) {
  std::vector<TomlLine> out;
  Reader reader;
  std::string section;
  for (std::size_t at = 0; at < text.size();) {
    const auto end = std::min(text.find('\n', at), text.size());
    TomlLine line{std::string(text.substr(at, end - at))};
    at = end + 1;
    const auto t = base::trim(line.text);
    if (reader.open()) {
      line.goes_on = true;
      reader.read(line.text);
    } else if (t.starts_with("[")) {
      line.header = true;
      const bool of_list = t.starts_with("[[");
      const auto close = up_to(t.substr(1), ']');
      section = of_list || close == std::string_view::npos ? std::string() : plain_name(t.substr(1, close));
    } else if (const auto eq = up_to(t, '='); eq != std::string_view::npos) {
      line.key = plain_name(t.substr(0, eq));
      reader.read(t.substr(eq + 1));
    }
    line.section = section;
    out.push_back(std::move(line));
  }
  return out;
}

std::string toml_text(const std::vector<TomlLine>& lines) {
  std::string out;
  for (const auto& l : lines) out += l.text + "\n";
  return out;
}

}  // namespace kk::project
