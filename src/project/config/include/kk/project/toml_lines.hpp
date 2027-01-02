#pragma once
// karkas.toml line by line, for whoever changes one setting of it and leaves the rest as the person wrote it.
#include <string>
#include <string_view>
#include <vector>

namespace kk::project {

struct TomlLine {
  std::string text;      // as it stands, with the space before it and the \r behind it
  std::string section;   // the table it is in: "models.strong"; of a header its own; "" above the first one
  std::string key;       // of `key = value`, without quotes; "" for a header, a comment, an empty line
  bool header = false;   // [section]; the header of a list, [[section]], is one without a name
  bool goes_on = false;  // a part of the value that began above it: a text in three quotes, a list
};
std::vector<TomlLine> toml_lines(std::string_view text);

// The lines again, each with its end; with "" = nothing at all.
std::string toml_text(const std::vector<TomlLine>& lines);

}  // namespace kk::project
