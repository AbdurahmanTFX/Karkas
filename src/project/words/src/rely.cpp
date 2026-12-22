#include "kk/project/rely.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <utility>

namespace kk::project {

namespace {

struct Reader {
  std::string_view s;
  std::string part;
  std::size_t i = 0;
  int depth = 0;

  [[nodiscard]] std::unexpected<Error> bad(const std::string& what) const {
    return kk::fail("S04", fmt::format("rely: {} at column {} of '{}'", what, i + 1, s));
  }
  void skip() {
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
  }

  Result<Rely> any() { return chain('|', Rely::Op::Any, [this] { return all(); }); }
  Result<Rely> all() { return chain('&', Rely::Op::All, [this] { return one(); }); }

  Result<Rely> chain(char sign, Rely::Op op, const std::function<Result<Rely>()>& next) {
    auto first = next();
    if (!first) return first;
    Rely out{op, {}, {}};
    out.args.push_back(std::move(*first));
    while (true) {
      skip();
      if (i >= s.size() || s[i] != sign) break;
      ++i;
      auto more = next();
      if (!more) return more;
      out.args.push_back(std::move(*more));
    }
    return out.args.size() == 1 ? std::move(out.args.front()) : std::move(out);
  }

  Result<Rely> one() {
    skip();
    if (i < s.size() && s[i] == '(') {
      if (++depth > 32) return bad("too many brackets");
      ++i;
      auto inner = any();
      if (!inner) return inner;
      skip();
      if (i >= s.size() || s[i] != ')') return bad("')' expected");
      ++i;
      --depth;
      return inner;
    }
    const auto start = i;
    while (i < s.size() && std::string_view(" \t&|()").find(s[i]) == std::string_view::npos) ++i;
    auto word = std::string(s.substr(start, i - start));
    if (word.empty()) return bad("a name is missing");
    if (word.find('.') == std::string::npos && word.find(':') == std::string::npos) word = part + "." + word;
    auto ref = parse_claim_ref(word);
    if (!ref) return bad(fmt::format("'{}' names no guarantee (G2, <part>.G2, <block>:<part>.G2) and no need (A1)", s.substr(start, i - start)));
    return Rely{Rely::Op::Ref, std::move(*ref), {}};
  }
};

}  // namespace

bool Rely::holds(const std::function<bool(const ClaimRef&)>& is_true) const {
  if (op == Op::Ref) return is_true(ref);
  auto one = [&](const Rely& r) { return r.holds(is_true); };
  return op == Op::All ? std::ranges::all_of(args, one) : std::ranges::any_of(args, one);
}

std::vector<ClaimRef> Rely::refs() const {
  if (op == Op::Ref) return {ref};
  std::vector<ClaimRef> out;
  for (const auto& a : args) {
    for (auto& r : a.refs()) out.push_back(std::move(r));
  }
  return out;
}

Result<Rely> parse_rely(std::string_view text, std::string_view part) {
  Reader r{text, std::string(part)};
  auto out = r.any();
  if (!out) return out;
  r.skip();
  if (r.i < text.size()) return r.bad(fmt::format("unexpected '{}'", text.substr(r.i)));
  return out;
}

}  // namespace kk::project
