#include "kk/gui/time_text.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cstdint>
#include <ctime>
#include <string>

#include "kk/base/platform.hpp"
#include "kk/base/text.hpp"
#include "kk/gui/i18n.hpp"

namespace kk::gui {

std::string when(std::int64_t unix_s) {
  if (unix_s <= 0) return {};
  std::time_t t = static_cast<std::time_t>(unix_s);
  std::time_t now = std::time(nullptr);
  std::tm a = base::local_tm(t);
  std::tm b = base::local_tm(now);
  char buf[32];
  if (a.tm_year == b.tm_year && a.tm_yday == b.tm_yday) {
    std::strftime(buf, sizeof buf, "%H:%M", &a);
  } else if (a.tm_year == b.tm_year) {
    std::strftime(buf, sizeof buf, "%d.%m %H:%M", &a);
  } else {
    std::strftime(buf, sizeof buf, "%d.%m.%Y", &a);
  }
  return buf;
}

std::string ago(std::int64_t unix_s) {
  if (unix_s <= 0) return {};
  const std::int64_t now = base::unix_now();
  const std::int64_t s = std::max<std::int64_t>(0, now - unix_s);
  if (s < 60) return tr("just now");
  if (s < 3600) return fmt::format(fmt::runtime(tr("{} min ago")), s / 60);
  const std::tm a = base::local_tm(static_cast<std::time_t>(unix_s));
  const std::tm b = base::local_tm(static_cast<std::time_t>(now));
  if (a.tm_year == b.tm_year && a.tm_yday == b.tm_yday) return fmt::format(fmt::runtime(tr("{} h ago")), s / 3600);
  const std::int64_t days = std::max<std::int64_t>(1, (s + b.tm_hour * 3600 + b.tm_min * 60) / 86400);
  if (s < 2 * 86400 && (b.tm_yday - a.tm_yday == 1 || (a.tm_year != b.tm_year && days <= 1))) return tr("yesterday");
  if (days < 7) return fmt::format(fmt::runtime(tr("{} d ago")), days);
  return when(unix_s).substr(0, a.tm_year == b.tm_year ? 5 : std::string::npos);
}

std::string duration_text(std::int64_t s) {
  if (s < 0) s = 0;
  if (s < 60) return fmt::format(fmt::runtime(tr("{} s")), s);
  if (s < 3600) return fmt::format(fmt::runtime(tr("{} min {:02} s")), s / 60, s % 60);
  return fmt::format(fmt::runtime(tr("{} h {:02} min")), s / 3600, s % 3600 / 60);
}

}  // namespace kk::gui
