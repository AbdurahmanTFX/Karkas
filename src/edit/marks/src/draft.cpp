// A formula as a model writes it: JSON with the names of functions, claims and words.
#include <fmt/format.h>

#include <initializer_list>
#include <nlohmann/json.hpp>
#include <string>
#include <utility>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/edit/marks.hpp"

namespace kk::edit {

using nlohmann::json;

namespace {

// Reads the fields of one object and remembers the first thing that is wrong with them.
struct Fields {
  const json& j;
  std::string where;
  std::string wrong{};

  const json* at(const char* key) const {
    const auto it = j.find(key);
    return it == j.end() || it->is_null() ? nullptr : &*it;
  }
  void say(const std::string& text) {
    if (wrong.empty()) wrong = where + text;
  }
  std::string text(std::initializer_list<const char*> keys) {
    for (const auto* key : keys) {
      const auto* v = at(key);
      if (v == nullptr) continue;
      if (v->is_string()) return std::string(base::trim(v->get_ref<const std::string&>()));
      say(fmt::format("{} must be a string", key));
    }
    return {};
  }
  bool yes(const char* key, bool otherwise) {
    const auto* v = at(key);
    if (v == nullptr) return otherwise;
    if (v->is_boolean()) return v->get<bool>();
    say(fmt::format("{} must be true or false", key));
    return otherwise;
  }
  std::vector<std::string> names(std::initializer_list<const char*> keys) {
    std::vector<std::string> out;
    for (const auto* key : keys) {
      const auto* v = at(key);
      if (v == nullptr) continue;
      if (v->is_string()) {
        for (auto& s : base::split(v->get_ref<const std::string&>(), ',')) out.push_back(std::move(s));
      } else if (v->is_array()) {
        for (const auto& x : *v) {
          if (!x.is_string()) say(fmt::format("{} must be a list of strings", key));
          else if (const auto s = base::trim(x.get_ref<const std::string&>()); !s.empty()) out.emplace_back(s);
        }
      } else {
        say(fmt::format("{} must be a list of strings", key));
      }
    }
    return out;
  }
};

template <class F>
Result<void> each(const json& j, const char* key, F&& read) {
  const auto it = j.find(key);
  if (it == j.end() || it->is_null()) return {};
  if (!it->is_array()) return fail("args", fmt::format("{} must be a list", key));
  for (std::size_t i = 0; i < it->size(); ++i) {
    const auto& x = (*it)[i];
    if (!x.is_object() && !x.is_string()) return fail("args", fmt::format("{}[{}] must be an object", key, i));
    const json wrapped = x.is_string() ? json{{"claim", x}} : x;
    Fields f{wrapped, fmt::format("{}[{}]: ", key, i)};
    read(f);
    if (!f.wrong.empty()) return fail("args", f.wrong);
  }
  return {};
}

}  // namespace

Result<FormulaDraft> draft_from_json(const json& j) {
  if (!j.is_object()) return fail("args", "a formula is an object with gives and needs");
  FormulaDraft d;
  Fields all{j, ""};
  d.whole = all.yes("whole", true);
  d.holds = all.names({"holds"});
  d.gone = all.names({"gone"});
  d.defines = all.names({"defines"});
  d.implements = all.names({"implements"});
  if (!all.wrong.empty()) return fail("args", all.wrong);
  auto r = each(j, "gives", [&](Fields& f) {
    GiveDraft g;
    g.id = f.text({"id"});
    g.claim = f.text({"claim"});
    g.inner = f.yes("inner", false) || f.text({"kind"}) == "impl";
    g.evidence = f.names({"evidence"});
    g.rely = f.text({"rely"});
    g.doubt = f.text({"doubt"});
    g.source = f.text({"source"});
    if (g.source == "code") g.source.clear();
    if (g.claim.empty()) f.say("it has no claim");
    if (!g.source.empty() && g.source != "requirement") f.say(fmt::format("source is code or requirement, not '{}'", g.source));
    d.gives.push_back(std::move(g));
  });
  if (!r) return std::unexpected(r.error());
  r = each(j, "needs", [&](Fields& f) {
    NeedDraft n{f.text({"id"}), f.text({"claim"}), f.text({"by"})};
    if (n.claim.empty()) f.say("it has no claim");
    d.needs.push_back(std::move(n));
  });
  if (!r) return std::unexpected(r.error());
  r = each(j, "words", [&](Fields& f) {
    const auto name = f.text({"name"}), kind = f.text({"kind"}), text = f.text({"text", "desc"});
    if (name.empty()) f.say("it has no name");
    else if (text.empty()) f.say(fmt::format("'{}' has no text that says what it means", name));
    if (kind == "area") {
      project::Area a;
      a.name = name;
      a.desc = text;
      d.areas.push_back(std::move(a));
      return;
    }
    if (!kind.empty() && kind != "type" && kind != "cond" && kind != "condition") f.say(fmt::format("kind is type, cond or area, not '{}'", kind));
    project::Word w;
    w.name = name;
    w.desc = text;
    w.condition = kind == "cond" || kind == "condition";
    w.is = f.names({"is", "is_a"});
    w.of = f.names({"of", "part_of"});
    w.excludes = f.names({"not", "disjoint_with"});
    d.words.push_back(std::move(w));
  });
  if (!r) return std::unexpected(r.error());
  return d;
}

}  // namespace kk::edit
