#include "kk/guarantees/subjects.hpp"

#include <fmt/format.h>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "kk/guarantees/assembly.hpp"
#include "kk/guarantees/search.hpp"

namespace kk::guarantees {

std::vector<Subject> subjects_of(const Assembly& a) {
  std::vector<Subject> out;
  std::size_t at = 0;
  for (std::size_t i = 0; i < a.parts.size(); ++i) {
    const auto& p = a.parts[i];
    Subject s;
    s.id = p.id();
    s.block = p.block;
    s.title = p.card->purpose.value;
    s.state = state_of(p);
    for (const auto& area : p.card->areas) {
      s.defines.insert(s.defines.end(), area.defines.begin(), area.defines.end());
      s.implements.insert(s.implements.end(), area.implements.begin(), area.implements.end());
    }
    for (const auto* g : p.gives) s.gives.push_back({fmt::format("G{}", g->id), g->claim, g->inner, g->trust});
    for (; at < a.support.size() && a.support[at].part == i; ++at) {
      const auto& x = a.support[at];
      Demand d{fmt::format("A{}", x.need->id), x.need->claim, {}};
      for (const auto& [part, _] : x.by) {
        if (x.met != Met::Broken && (d.met_by.empty() || d.met_by.back() != a.parts[part].id())) d.met_by.push_back(a.parts[part].id());
      }
      if (d.met_by.empty()) d.met_by.push_back(std::string(to_string(x.met)));  // nobody is looked up who only could give it
      s.needs.push_back(std::move(d));
    }
    out.push_back(std::move(s));
  }
  return out;
}

}  // namespace kk::guarantees
