#include "logger.hpp"

#include <algorithm>
#include <chrono>
#include <ctime>

namespace logger {

namespace {

std::string one_line(const std::string& text) {
  std::string out;
  for (const char c : text) {
    const auto code = static_cast<unsigned char>(c);
    if (c == '\n') out += "\\n";
    else if (code < 32 || code == 127) out += ' ';
    else out += c;
  }
  return out;
}

// In quotes when the end of the value could not be seen without them.
std::string value(const std::string& text) {
  const auto line = one_line(text);
  if (!line.empty() && line.find_first_of(" \"=") == std::string::npos) return line;
  std::string out = "\"";
  for (const char c : line) {
    if (c == '"') out += '\\';
    out += c;
  }
  return out + "\"";
}

bool secret(std::string name, const std::vector<std::string>& words) {
  std::transform(name.begin(), name.end(), name.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; });
  return std::any_of(words.begin(), words.end(), [&](const std::string& word) { return name.find(word) != std::string::npos; });
}

}  // namespace

std::string utc_time() {
  const auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
  char text[32];
  return {text, std::strftime(text, sizeof text, "%Y-%m-%dT%H:%M:%SZ", std::gmtime(&now))};
}

Logger::Logger(Sink sink, Options options) : sink_(std::move(sink)), options_(std::move(options)) {}

void Logger::log(Level level, const std::string& message, const Fields& fields) {
  static const char* const kNames[] = {"debug", "info", "warn", "error"};
  std::string line = options_.now() + " " + kNames[static_cast<int>(level)] + " " + one_line(message);
  for (const auto& [name, text] : fields) line += " " + name + "=" + (secret(name, options_.secrets) ? "***" : value(text));
  last_.push_back(line);
  if (last_.size() > options_.keep) last_.pop_front();
  if (level < options_.level) return;
  try {
    sink_(line);
  } catch (...) {  // a full disk is no reason to stop the program; last() still has the line
  }
}

std::vector<std::string> Logger::last() const { return {last_.begin(), last_.end()}; }

}  // namespace logger
