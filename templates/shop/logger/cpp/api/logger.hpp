#pragma once
// Writes what happened as one line a message, without secrets, and keeps the last lines at hand. No locks.
#include <cstddef>
#include <deque>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace logger {

enum class Level { Debug, Info, Warn, Error };
using Fields = std::vector<std::pair<std::string, std::string>>;
using Sink = std::function<void(const std::string& line)>;
using Now = std::function<std::string()>;

std::string utc_time();  // "2026-01-31T09:30:00Z"

struct Options {
  Level level = Level::Info;                                             // the least that reaches the sink
  std::size_t keep = 100;                                                // lines of every level at hand
  std::vector<std::string> secrets = {"password", "secret", "token", "key"};  // parts of the names of fields, in big Latin letters or small ones
  Now now = utc_time;
};

class Logger {
 public:
  explicit Logger(Sink sink, Options options = {});

  void log(Level level, const std::string& message, const Fields& fields = {});
  std::vector<std::string> last() const;  // the oldest first

 private:
  Sink sink_;
  Options options_;
  std::deque<std::string> last_;
};

}  // namespace logger
