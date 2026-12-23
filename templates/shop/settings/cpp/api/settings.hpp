#pragma once
// Holds the settings: only known names with values that fit, defaults for everything else. No locks.
//
// A value is a text; how it must look is up to `fits`. The file has a line "name = value" for each setting that differs from its
// default; '#' begins a comment, line breaks in a value are written as \n.
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace settings {

struct Setting {
  std::string standard;                          // the default
  std::function<bool(const std::string&)> fits;  // nothing: every text
};

class Settings {
 public:
  explicit Settings(std::map<std::string, Setting> all);

  std::string get(const std::string& name) const;              // "" for a name nobody defined
  bool set(const std::string& name, const std::string& value);  // false: refused, nothing changed
  void reset(const std::string& name);

  std::vector<std::string> load(const std::string& text);  // what was wrong, a line each; settings the text does not name get their defaults
  std::string save() const;

 private:
  std::map<std::string, Setting> all_;
  std::map<std::string, std::string> set_;
};

}  // namespace settings
