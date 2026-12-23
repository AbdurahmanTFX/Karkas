#include "settings.hpp"

#include <sstream>
#include <utility>

namespace settings {

namespace {

std::string trim(const std::string& s) {
  const auto first = s.find_first_not_of(" \t\r");
  return first == std::string::npos ? "" : s.substr(first, s.find_last_not_of(" \t\r") - first + 1);
}

// '\' and line breaks as two signs; and back.
std::string packed(const std::string& s) {
  std::string out;
  for (const char c : s) out += c == '\\' ? "\\\\" : c == '\n' ? "\\n" : std::string(1, c);
  return out;
}

std::string unpacked(const std::string& s) {
  std::string out;
  for (std::size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '\\' && i + 1 < s.size()) out += s[++i] == 'n' ? '\n' : s[i];
    else out += s[i];
  }
  return out;
}

}  // namespace

Settings::Settings(std::map<std::string, Setting> all) : all_(std::move(all)) {}

std::string Settings::get(const std::string& name) const {
  if (const auto it = set_.find(name); it != set_.end()) return it->second;
  const auto it = all_.find(name);
  return it == all_.end() ? "" : it->second.standard;
}

bool Settings::set(const std::string& name, const std::string& value) {
  const auto it = all_.find(name);
  if (it == all_.end() || (it->second.fits && !it->second.fits(value))) return false;
  if (value == it->second.standard) set_.erase(name);
  else set_[name] = value;
  return true;
}

void Settings::reset(const std::string& name) { set_.erase(name); }

std::vector<std::string> Settings::load(const std::string& text) {
  set_.clear();
  std::vector<std::string> problems;
  std::istringstream in(text);
  std::string line;
  for (int n = 1; std::getline(in, line); ++n) {
    line = trim(line);
    if (line.empty() || line.front() == '#') continue;
    const auto equals = line.find('=');
    const auto name = trim(line.substr(0, equals));
    if (equals == std::string::npos || !set(name, unpacked(trim(line.substr(equals + 1))))) {
      problems.push_back("line " + std::to_string(n) + ": " + name + (all_.contains(name) ? " has a value that does not fit" : " is no setting"));
    }
  }
  return problems;
}

std::string Settings::save() const {
  std::string out;
  for (const auto& [name, value] : set_) out += name + " = " + packed(value) + "\n";
  return out;
}

}  // namespace settings
