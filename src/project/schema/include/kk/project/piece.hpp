#pragma once
// One function or class of a file instead of the whole file (docs/adr/0088): what a chat reads is sent again with each
// of its later steps. Found in the text itself, so it works in every language with braces, in Python, and in languages
// that end a body with `end`.
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace kk::project {

struct Piece {
  int from = 0, to = 0;  // lines, 1-based
  std::string text;      // with the comment lines right above it
};
// The definitions of `name` ("now", "Index::now", "Player.step") in a file: a call or a declaration without a body is
// none. Each overload is one piece.
std::vector<Piece> pieces_of(std::string_view text, const std::filesystem::path& file, std::string_view name);

// The same for who asks about every definition of a file: the text is read once.
class Cuts {
 public:
  Cuts(std::string_view text, const std::filesystem::path& file);
  ~Cuts();
  Cuts(const Cuts&) = delete;
  Cuts& operator=(const Cuts&) = delete;
  // The last line of the definition of `name` (without its class) that starts in line `line`; 0: that line defines nothing
  // with a body, or Karkas cannot tell where a body ends in this language.
  [[nodiscard]] int end_of(int line, std::string_view name) const;

 private:
  struct Text;
  std::unique_ptr<Text> text_;
};

}  // namespace kk::project
