#include "router.hpp"

#include <algorithm>

namespace router {

namespace {

std::vector<std::string> split(const std::string& path) {
  std::vector<std::string> parts;
  std::size_t from = 0;
  for (auto slash = path.find('/'); slash != std::string::npos; slash = path.find('/', from)) {
    parts.push_back(path.substr(from, slash - from));
    from = slash + 1;
  }
  parts.push_back(path.substr(from));
  return parts;
}

int digit(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

std::string decoded(const std::string& part) {
  std::string out;
  for (std::size_t i = 0; i < part.size(); ++i) {
    if (part[i] == '%' && i + 2 < part.size() && digit(part[i + 1]) >= 0 && digit(part[i + 2]) >= 0) {
      out += static_cast<char>(digit(part[i + 1]) * 16 + digit(part[i + 2]));
      i += 2;
    } else {
      out += part[i];
    }
  }
  return out;
}

bool parameter(const std::string& part) { return part.size() > 2 && part.front() == '{' && part.back() == '}'; }

bool fits(const std::vector<std::string>& pattern, const std::vector<std::string>& parts) {
  return std::equal(pattern.begin(), pattern.end(), parts.begin(), parts.end(),
                    [](const auto& want, const auto& have) { return parameter(want) ? !have.empty() : want == decoded(have); });
}

// Of two patterns that fit, the one with the first fixed part where the other has a parameter.
bool closer(const std::vector<std::string>& a, const std::vector<std::string>& b) {
  return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(),
                                      [](const auto& x, const auto& y) { return !parameter(x) && parameter(y); });
}

}  // namespace

void Paths::add(const std::string& method, const std::string& pattern) { entries_.push_back({method, split(pattern)}); }

Found<std::size_t> Paths::find(const std::string& method, const std::string& path) const {
  const auto parts = split(path);
  Found<std::size_t> found;
  const Entry* best = nullptr;
  for (const auto& e : entries_) {
    if (!fits(e.parts, parts)) continue;
    if (std::find(found.allowed.begin(), found.allowed.end(), e.method) == found.allowed.end()) found.allowed.push_back(e.method);
    if (e.method == method && (best == nullptr || closer(e.parts, best->parts))) best = &e;
  }
  if (best == nullptr) return found;
  found.route = static_cast<std::size_t>(best - entries_.data());
  for (std::size_t i = 0; i < parts.size(); ++i) {
    const auto& name = best->parts[i];
    if (parameter(name)) found.params[name.substr(1, name.size() - 2)] = decoded(parts[i]);
  }
  return found;
}

}  // namespace router
