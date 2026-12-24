#pragma once
// Moments and durations in the language of the interface.
#include <cstdint>
#include <string>

namespace kk::gui {

// Local time of a unix moment: "14:05" today, "12.11 14:05" this year, "12.11.2025" before; "" for 0.
std::string when(std::int64_t unix_s);
// "just now", "5 min ago", "3 h ago", "yesterday", "4 days ago", then the date; "" for 0.
std::string ago(std::int64_t unix_s);
// "45 s", "3 min 12 s", "1 h 05 min".
std::string duration_text(std::int64_t s);

}  // namespace kk::gui
