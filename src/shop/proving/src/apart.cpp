// The code of somebody nobody has read yet runs apart from this computer (docs/adr/0113), by bubblewrap.
#include <initializer_list>
#include <system_error>

#include "kk/base/platform.hpp"
#include "kk/shop/proving.hpp"

namespace kk::shop {

namespace fs = std::filesystem;

std::optional<std::vector<std::string>> apart(const std::vector<std::string>& argv, const fs::path& work, const std::vector<fs::path>& read) {
  const auto wrap = base::find_installed("bwrap");
  if (wrap.empty()) return std::nullopt;
  // A new root: what is not named here is not there.
  std::vector<std::string> out{wrap, "--unshare-all", "--die-with-parent", "--new-session", "--clearenv", "--ro-bind", "/usr", "/usr", "--proc", "/proc", "--dev", "/dev", "--tmpfs", "/tmp"};
  const auto add = [&](std::initializer_list<std::string> more) { out.insert(out.end(), more); };
  for (const auto* p : {"/bin", "/sbin", "/lib", "/lib64"}) {  // links into /usr on most systems
    std::error_code ec;
    if (fs::is_symlink(p, ec)) add({"--symlink", fs::read_symlink(p, ec).string(), p});
    else if (fs::is_directory(p, ec)) add({"--ro-bind", p, p});
  }
  for (const auto* p : {"/etc/ld.so.cache", "/etc/alternatives"}) add({"--ro-bind-try", p, p});
  for (const auto& p : read) add({"--ro-bind-try", p.string(), p.string()});
  add({"--bind", work.string(), work.string(), "--chdir", work.string()});
  add({"--setenv", "PATH", "/usr/bin:/bin", "--setenv", "HOME", work.string(), "--setenv", "TMPDIR", work.string(), "--setenv", "LANG", "C.UTF-8", "--"});
  // A program that eats all memory or fills the disk ends before the computer does.
  if (const auto limits = base::find_installed("prlimit"); !limits.empty()) add({limits, "--data=6442450944", "--fsize=1073741824", "--cpu=1800", "--core=0", "--"});
  out.insert(out.end(), argv.begin(), argv.end());
  return out;
}

}  // namespace kk::shop
