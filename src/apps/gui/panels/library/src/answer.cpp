#include "answer.hpp"

#include <algorithm>
#include <utility>

namespace kk::gui {

const agents::Advice* Answer::about(const std::string& node) const {
  const auto it = std::ranges::find(given.blocks, node, &agents::Advice::node);
  return it == given.blocks.end() ? nullptr : &*it;
}

std::vector<std::string> ask_args(const shop::Wanted& w, bool russian) {
  std::vector<std::string> out = {"shop", "ask", "--json"};
  // The value behind a "=": what somebody typed may begin with a dash.
  const auto add = [&](const char* option, const std::string& value) {
    if (!value.empty()) out.push_back(std::string(option) + "=" + value);
  };
  for (const auto& f : w.functions) add("--function", f);
  for (const auto& g : w.gives) add("--gives", g);
  add("--topic", w.filter.group);
  add("--lang", w.filter.language);
  add("--base", w.filter.base);
  if (russian) out.emplace_back("--ru");
  if (!w.words.empty()) out.insert(out.end(), {"--", w.words});
  return out;
}

Answer answer_from(const std::string& line) {
  auto given = agents::read_advised(line);
  return given ? Answer{.given = std::move(*given), .error = {}} : Answer{.given = {}, .error = line};
}

}  // namespace kk::gui
