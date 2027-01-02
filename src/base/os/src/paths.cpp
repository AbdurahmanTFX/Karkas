#include "kk/base/paths.hpp"

#include "kk/base/error.hpp"
#include "kk/base/text.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <fstream>
#include <random>
#include <sstream>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/stat.h>
#endif

namespace kk::base {

fs::path self_executable() {
#ifdef _WIN32
  std::wstring buf(32768, L'\0');
  auto n = ::GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
  if (n == 0 || n >= buf.size()) return {};
  buf.resize(n);
  return fs::path(buf);
#endif
  std::error_code ec;
  auto exe = fs::read_symlink("/proc/self/exe", ec).string();
  if (ec || exe.empty()) return {};
  constexpr std::string_view kDeleted = " (deleted)";
  if (exe.ends_with(kDeleted)) {
    auto again = exe.substr(0, exe.size() - kDeleted.size());
    if (fs::exists(again, ec)) return again;
  }
  return exe;
}

fs::path normalize(const fs::path& p) {
  std::error_code ec;
  auto abs = fs::absolute(p, ec);
  if (ec) abs = p;
  auto canon = fs::weakly_canonical(abs, ec);
  if (ec) return abs.lexically_normal();
  return canon.lexically_normal();
}

bool is_within(const fs::path& root, const fs::path& p) {
  auto r = normalize(root);
  auto q = normalize(p);
  auto rit = r.begin();
  auto qit = q.begin();
  for (; rit != r.end(); ++rit, ++qit) {
    if (rit->empty()) continue;  // trailing separator
    if (qit == q.end() || *rit != *qit) return false;
  }
  return true;
}

std::vector<fs::path> design_images(std::string_view text, const fs::path& project) {
  std::vector<fs::path> out;
  const auto dir = project / ".karkas" / "design";
  for (const auto& line : split(text, '\n')) {
    if (!line.starts_with(kImageLine)) continue;
    const fs::path p(std::string(trim(std::string_view(line).substr(kImageLine.size()))));
    const auto ext = to_lower(p.extension().string());
    std::error_code ec;
    if ((ext != ".png" && ext != ".jpg" && ext != ".jpeg") || !p.is_absolute() || !fs::is_regular_file(p, ec) || !is_within(dir, p)) continue;
    if (std::find(out.begin(), out.end(), p) == out.end()) out.push_back(p);
  }
  return out;
}

std::string rel_str(const fs::path& root, const fs::path& p) {
  auto r = p.lexically_relative(root);
  if (r.empty()) return p.generic_string();
  return r.generic_string();
}

Result<std::string> read_file(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  if (!in) return fail("io", fmt::format("cannot read {}", p.string()));
  std::ostringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

VoidResult write_file(const fs::path& p, std::string_view content) {
  std::error_code ec;
  if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);
  static thread_local std::mt19937_64 rng{std::random_device{}()};
  auto tmp = p;
  tmp += fmt::format(".tmp{:x}", rng());
  {
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    if (!out) return fail("io", fmt::format("cannot write {}", p.string()));
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    out.close();  // the last of it goes out here: a full disk is known only now
    if (!out) {
      fs::remove(tmp, ec);
      return fail("io", fmt::format("cannot write {}", p.string()));
    }
  }
  // The new file replaces the old one by rename: it takes the old one's mode, or a script an agent
  // edited is no longer executable (bugs.txt 23). Best effort: a mode that cannot be read stays default.
  std::error_code mode_ec;
  if (auto st = fs::status(p, mode_ec); !mode_ec && fs::is_regular_file(st)) {
    fs::permissions(tmp, st.permissions(), fs::perm_options::replace, mode_ec);
  }
  fs::rename(tmp, p, ec);
  if (ec) {
    fs::remove(tmp, ec);
    return fail("io", fmt::format("cannot replace {}", p.string()));
  }
  return {};
}

void remove_tree(const fs::path& dir) {
  std::error_code ec;
  fs::remove_all(dir, ec);
#ifdef _WIN32
  if (!ec) return;
  for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; it != end; it.increment(ec)) {
    if (it->is_regular_file(ec) && !it->is_symlink(ec)) fs::permissions(it->path(), fs::perms::owner_write, fs::perm_options::add, ec);
  }
  fs::remove_all(dir, ec);
#endif
}

fs::path private_folder(std::string_view what) {
  std::random_device rd;
  std::error_code ec;
  const auto among = fs::temp_directory_path(ec);
  if (ec) return {};
  for (int i = 0; i < 10; ++i) {
    auto dir = among / fmt::format("{}-{:08x}{:08x}", what, rd(), rd());
#ifdef _WIN32
    if (fs::create_directory(dir, ec)) return dir;
#else
    if (::mkdir(dir.c_str(), 0700) == 0) return dir;
#endif
  }
  return {};
}

VoidResult append_file(const fs::path& p, std::string_view content) {
  std::error_code ec;
  if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);
  std::ofstream out(p, std::ios::binary | std::ios::app);
  if (!out) return fail("io", fmt::format("cannot append to {}", p.string()));
  out.write(content.data(), static_cast<std::streamsize>(content.size()));
  out.close();
  if (!out) return fail("io", fmt::format("cannot append to {}", p.string()));
  return {};
}

}  // namespace kk::base
