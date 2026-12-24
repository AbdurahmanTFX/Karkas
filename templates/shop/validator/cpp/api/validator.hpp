#pragma once
// Checks a record against what its fields must be and tells everything that is wrong at once. The record is one of texts, as a form
// or a file gives them.
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace validator {

using Record = std::map<std::string, std::string>;

struct Field {
  std::string name;
  enum class Kind { Text, Whole, Number, YesNo } kind = Kind::Text;  // YesNo: "true" or "false"
  bool required = true;
  std::optional<double> least, most;                                 // of the number, of a text its length in letters
  std::function<bool(const std::string&)> test;                      // of our own, asked last
};

struct Problem {
  std::string field;
  std::string code;  // missing | unknown | kind | small | large | form
  bool operator==(const Problem&) const = default;
};

class Validator {
 public:
  explicit Validator(std::vector<Field> fields);
  std::vector<Problem> check(const Record& record) const;  // in the order of the fields, the unknown ones last

 private:
  std::vector<Field> fields_;
};

}  // namespace validator
