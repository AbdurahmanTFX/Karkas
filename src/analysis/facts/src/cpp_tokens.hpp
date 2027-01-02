#pragma once
// The words and signs of C and C++, for what is looked at before the parser.
#include <algorithm>
#include <cctype>
#include <cstddef>
#include <string>
#include <string_view>

namespace kk::analysis {

inline constexpr auto npos = std::string_view::npos;

inline bool word_start(char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0 || c == '_'; }
inline bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; }

// kind: w a word, n a number, s a string or a character, q "::", # a line of the preprocessor, else the character itself; 0 at the end.
struct Token {
  std::size_t from = 0, to = 0;
  char kind = 0;
};

// The code without its comments.
class Tokens {
 public:
  explicit Tokens(std::string_view code) : s_(code) {}
  [[nodiscard]] std::size_t at() const { return i_; }
  void go(std::size_t to) { i_ = to; }

  Token next(bool lines = false) {
    for (;;) {  // blanks, comments, and the lines of the preprocessor where they are not asked for
      while (i_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[i_])) != 0) ++i_;
      if (i_ >= s_.size()) return {s_.size(), s_.size(), 0};
      const auto line = i_;
      if (s_[i_] == '#' && first_of_line()) {
        end_of_line(true);
        if (lines) return {line, i_, '#'};
      } else if (s_.substr(i_).starts_with("//")) {
        end_of_line(false);
      } else if (s_.substr(i_).starts_with("/*")) {
        const auto end = s_.find("*/", i_ + 2);
        i_ = end == npos ? s_.size() : end + 2;
      } else {
        break;
      }
    }
    const auto from = i_;
    const char c = s_[i_];
    if (word_start(c)) {
      while (i_ < s_.size() && word_char(s_[i_])) ++i_;
      const auto word = s_.substr(from, i_ - from);
      const bool quote = i_ < s_.size() && (s_[i_] == '"' || s_[i_] == '\'');
      if (quote && s_[i_] == '"' && word.ends_with('R') && word.size() < 4) return raw_string(from);
      if (quote && (word == "L" || word == "u" || word == "U" || word == "u8")) return string(from);
      return {from, i_, 'w'};
    }
    if (std::isdigit(static_cast<unsigned char>(c)) != 0) {
      while (i_ < s_.size() && (word_char(s_[i_]) || s_[i_] == '.' || s_[i_] == '\'')) ++i_;
      return {from, i_, 'n'};
    }
    if (c == '"' || c == '\'') return string(from);
    i_ += s_.substr(i_).starts_with("::") ? 2 : 1;
    return {from, i_, i_ - from == 2 ? 'q' : c};
  }

 private:
  [[nodiscard]] bool first_of_line() const {
    const auto line = i_ == 0 ? 0 : s_.rfind('\n', i_ - 1) + 1;
    return s_.substr(line, i_ - line).find_first_not_of(" \t") == npos;
  }
  // A line that ends with a backslash goes on, and so does one of the preprocessor with a comment that does not end in it.
  void end_of_line(bool comments) {
    bool quoted = false;
    for (; i_ < s_.size() && s_[i_] != '\n'; ++i_) {
      if (s_[i_] == '\\') {
        i_ += s_.substr(i_ + 1).starts_with("\r\n") ? 2 : 1;
      } else if (comments && s_[i_] == '"') {
        quoted = !quoted;
      } else if (comments && !quoted && s_.substr(i_).starts_with("//")) {
        comments = false;
      } else if (comments && !quoted && s_.substr(i_).starts_with("/*")) {
        const auto end = s_.find("*/", i_ + 2);
        i_ = end == npos ? s_.size() : end + 1;
      }
    }
    i_ = std::min(i_, s_.size());
  }
  Token string(std::size_t from) {
    const char quote = s_[i_];
    for (++i_; i_ < s_.size() && s_[i_] != quote && s_[i_] != '\n'; ++i_) {
      if (s_[i_] == '\\') ++i_;
    }
    i_ = std::min(i_ + 1, s_.size());
    return {from, i_, 's'};
  }
  Token raw_string(std::size_t from) {
    const auto open = s_.find('(', i_);
    const auto close = open == npos ? npos : s_.find(")" + std::string(s_.substr(i_ + 1, open - i_ - 1)) + "\"", open);
    i_ = close == npos ? s_.size() : close + (open - i_) + 1;
    return {from, i_, 's'};
  }

  std::string_view s_;
  std::size_t i_ = 0;
};

}  // namespace kk::analysis
