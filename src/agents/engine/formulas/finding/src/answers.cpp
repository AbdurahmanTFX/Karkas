#include "answers.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cstddef>
#include <nlohmann/json.hpp>
#include <string>
#include <utility>
#include <vector>

#include "kk/agents/types.hpp"
#include "kk/base/error.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/text.hpp"
#include "kk/guarantees/assembly.hpp"
#include "kk/guarantees/task.hpp"
#include "kk/project/words.hpp"

namespace kk::agents {

using json = nlohmann::json;

namespace {

json text(const char* what) { return {{"type", "string"}, {"description", what}}; }
json names(const char* what) { return {{"type", "array"}, {"items", {{"type", "string"}}}, {"description", what}}; }
json one_of(std::vector<std::string> values) { return {{"type", "string"}, {"enum", std::move(values)}}; }

json claims(const char* what) {
  return {{"type", "array"}, {"description", what}, {"items", {{"type", "object"}, {"properties", {{"claim", text("decodes(block) @multithread")}}}, {"required", {"claim"}}}}};
}

}  // namespace

Tool request_tool() {
  const json schema = {{"type", "object"},
                       {"properties",
                        {{"kind", one_of({"add", "change", "repair"})},
                         {"need", claims("what must hold when the request is done")},
                         {"given", claims("what is there already and stays")},
                         {"context", names("conditions of the whole situation")},
                         {"preserve", names("areas whose definition must not change")},
                         {"symptom", claims("repair: where the failure is seen")},
                         {"confidence", one_of({"high", "medium", "low"})},
                         {"lacks", names("words the dictionary has none for")},
                         {"notes", text("one sentence")}}},
                       {"required", {"kind", "need"}}};
  return {"request", "Finish: the request in the words of the project.", schema.dump()};
}

Result<guarantees::Task> task_of(const json& answer) {
  auto j = answer;
  if (j.is_object()) {
    if (j.contains("preserve") && j["preserve"].is_array()) j["preserve"] = json{{"defines", j["preserve"]}};
    if (j.contains("lacks")) j["proposed_concepts"] = j["lacks"];
  }
  return guarantees::task_from_json(j);
}

std::string all_words(const project::Words& words) {
  auto told = words.own();
  told.rules.clear();
  told.predicates.clear();
  for (auto& w : told.words) w.trivia = {};
  for (auto& a : told.areas) a.trivia = {};
  auto out = project::write_words(told);
  return out.erase(0, out.find('\n') + 1);  // the @words line
}

std::string Cause::str() const {
  const auto lines = from == to ? fmt::format("{}", from) : fmt::format("{}-{}", from, to);
  return fmt::format("{}:{} ({}) {}", file, lines, confidence, reason);
}

Tool cause_tool() {
  const json schema = {
      {"type", "object"},
      {"properties",
       {{"ranking",
         {{"type", "array"},
          {"description", "the parts, the most likely first"},
          {"items",
           {{"type", "object"},
            {"properties",
             {{"part", text("block:part, as it stands above its code")},
              {"file", text("the file of the lines")},
              {"from", {{"type", "integer"}}},
              {"to", {{"type", "integer"}}},
              {"reason", text("one sentence: what these lines do wrong")},
              {"confidence", one_of({"high", "medium", "low"})}}},
            {"required", {"part", "file", "from", "to", "reason", "confidence"}}}}}},
        {"need_more", names("parts outside the code you see where the cause is more likely")}}},
      {"required", {"ranking"}}};
  return {"cause", "Finish: where the cause is.", schema.dump()};
}

std::string causes_of(const guarantees::Assembly& a, const std::vector<std::size_t>& shown, const json& answer, std::vector<Cause>& causes, std::vector<std::string>& more) {
  causes.clear();
  more.clear();
  const auto list = answer.is_object() && answer.contains("ranking") && answer["ranking"].is_array() ? answer["ranking"] : json::array();
  if (list.empty()) return "- ranking is empty: name the most likely part, with low confidence when nothing speaks for it";
  std::string wrong;
  for (const auto& r : list) {
    auto number = [&](const char* key) { return r.is_object() && r.contains(key) && r[key].is_number_integer() ? r[key].get<int>() : 0; };
    Cause c{base::json_text(r, "part"), base::json_text(r, "file"), number("from"), number("to"), base::json_text(r, "confidence"), base::json_text(r, "reason")};
    const auto part = std::ranges::find_if(shown, [&](std::size_t i) { return a.parts[i].id() == c.part; });
    if (part == shown.end()) {
      std::vector<std::string> ids;
      for (const auto i : shown) ids.push_back(a.parts[i].id());
      wrong += fmt::format("- '{}' is none of the parts you see: {}\n", c.part, base::join(ids, ", "));
      continue;
    }
    bool file = false, lines = false;
    for (const auto u : a.parts[*part].units) {
      for (const auto& at : a.graph->units[u].at) {
        file = file || at.path == c.file;
        lines = lines || (at.path == c.file && c.from >= 1 && c.from <= c.to && c.from <= at.to && c.to >= at.from);
      }
    }
    if (!lines) wrong += file ? fmt::format("- lines {}-{} of {} are not of {}\n", c.from, c.to, c.file, c.part) : fmt::format("- {} is no file of {}\n", c.file, c.part);
    if (c.confidence != "high" && c.confidence != "medium") c.confidence = "low";
    causes.push_back(std::move(c));
  }
  if (answer.contains("need_more") && answer["need_more"].is_array()) {
    for (const auto& m : answer["need_more"]) {
      if (m.is_string() && a.find(m.get<std::string>())) more.push_back(m.get<std::string>());
    }
  }
  return std::string(base::trim(wrong));
}

}  // namespace kk::agents
