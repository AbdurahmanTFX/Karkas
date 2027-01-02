#include "save_file.hpp"

#include <fstream>
#include <iterator>
#include <system_error>

namespace save_file {

namespace fs = std::filesystem;

namespace {

fs::path beside(const fs::path& path, const char* ending) {
  auto out = path;
  out += ending;
  return out;
}

std::optional<std::string> read(const fs::path& path) {
  std::error_code ec;
  if (!fs::is_regular_file(path, ec)) return std::nullopt;
  std::ifstream in(path, std::ios::binary);
  if (!in) return std::nullopt;
  std::string text{std::istreambuf_iterator<char>(in), {}};
  if (in.bad()) return std::nullopt;
  return text;
}

bool whole(const std::string& text, const std::function<bool(const std::string&)>& good) {
  try {
    return !good || good(text);
  } catch (...) {  // a parser says no that way
    return false;
  }
}

}  // namespace

bool save(const fs::path& path, const std::string& text) {
  const auto aside = beside(path, ".tmp");
  std::error_code ec;
  {
    std::ofstream out(aside, std::ios::binary | std::ios::trunc);
    if (!out) return false;  // a folder of this name is not ours
    out << text;
    out.close();
    if (!out) {
      fs::remove(aside, ec);
      return false;
    }
  }
  if (fs::exists(path, ec)) fs::copy_file(path, beside(path, ".bak"), fs::copy_options::overwrite_existing, ec);
  fs::rename(aside, path, ec);
  if (!ec) return true;
  std::error_code ignored;
  fs::remove(aside, ignored);
  return false;
}

std::optional<std::string> load(const fs::path& path, const std::function<bool(const std::string&)>& good) {
  for (const auto& from : {path, beside(path, ".bak")}) {
    if (auto text = read(from); text && whole(*text, good)) return text;
  }
  return std::nullopt;
}

}  // namespace save_file
