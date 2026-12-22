#include "kk/agents/designer.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <nlohmann/json.hpp>

#include "kk/core/paths.hpp"
#include "kk/core/text.hpp"

namespace kk::agents {

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

ToolOutcome ok(std::string text) { return {std::move(text), false, false}; }
ToolOutcome err(std::string text) { return {std::move(text), true, false}; }

std::string sget(const json& j, const char* key) {
  if (!j.is_object() || !j.contains(key) || j[key].is_null()) return {};
  return j[key].is_string() ? j[key].get<std::string>() : j[key].dump();
}

int iget(const json& j, const char* key, int def) {
  if (!j.is_object() || !j.contains(key)) return def;
  if (j[key].is_number_integer()) return j[key].get<int>();
  if (j[key].is_string()) {
    try {
      return std::stoi(j[key].get<std::string>());
    } catch (const std::exception&) {
      return def;
    }
  }
  return def;
}

}  // namespace

DesignToolHost::DesignToolHost(const core::Schema& schema, ShotTarget target, fs::path dir, std::string prefix)
    : sb_(Sandbox::project_wide(schema, {}, {}, {}, false)), target_(std::move(target)), dir_(std::move(dir)), prefix_(std::move(prefix)) {
  for (const auto& b : schema.blocks) {
    if (b.has_code()) blocks_.insert(b.id);
  }
}

std::vector<Tool> DesignToolHost::tools() const {
  auto int_prop = [](const char* d) { return json{{"type", "integer"}, {"description", d}}; };
  auto str_prop = [](const char* d) { return json{{"type", "string"}, {"description", d}}; };
  const json shot = {{"type", "object"},
                     {"properties",
                      {{"width", int_prop("width of the window in pixels (default 1280; a phone: 390)")},
                       {"height", int_prop("height of the window in pixels (default 800; a phone: 844)")},
                       {"wait_ms", int_prop("how long the program runs before the picture is taken (default 2000)")}}}};
  const json path = {{"type", "object"},
                     {"properties", {{"path", str_prop("a path from the project root (blocks/<block>/x.js)")},
                                     {"offset", int_prop("first line (1-based), optional")},
                                     {"limit", int_prop("number of lines, optional")}}},
                     {"required", {"path"}}};
  const json dir = {{"type", "object"}, {"properties", {{"path", str_prop("a folder from the project root, default .")}}}};
  const json report = {
      {"type", "object"},
      {"properties",
       {{"status", {{"type", "string"}, {"enum", {"ok", "defects", "unseen", "failed"}},
                    {"description", "ok: the picture is in order; defects: what is wrong is listed; unseen: you got no picture "
                                    "with the screenshots; failed: no screenshot could be taken"}}},
        {"summary", str_prop("one or two sentences: what you saw")},
        {"defects",
         {{"type", "array"},
          {"items",
           {{"type", "object"},
            {"properties", {{"block", str_prop("the block whose code draws it")},
                            {"what", str_prop("what is wrong and how it should look instead")},
                            {"shot", str_prop("the screenshot it is seen on")}}},
            {"required", {"block", "what"}}}}}}}},
      {"required", {"status", "summary"}}};
  return {{"screenshot", "Take a screenshot of the program: the picture comes with the answer.", shot.dump()},
          {"read_file", "Read a file of the project, to find which block draws what you see.", path.dump()},
          {"list_dir", "List a folder of the project.", dir.dump()},
          {"report", "Finish: what the picture lacks, block by block, or that it is in order.", report.dump()}};
}

ToolOutcome DesignToolHost::call(const ToolCall& c) {
  if (c.name == "screenshot") return screenshot(c.input_json);
  if (c.name == "report") return finish(c.input_json);
  const auto in = json::parse(c.input_json, nullptr, false);
  if (c.name == "read_file") {
    auto p = sb_.resolve_read(sget(in, "path"));
    if (!p) return err(p.error().message);
    std::error_code ec;
    if (fs::is_directory(*p, ec)) return err("this is a folder; use list_dir");
    auto text = core::read_file(*p);
    if (!text) return err("cannot read " + sget(in, "path"));
    reads_.push_back(sb_.display(*p));
    const int offset = iget(in, "offset", 0), limit = iget(in, "limit", 0);
    if (offset > 0 || limit > 0) {
      const auto lines = core::split(*text, '\n', false);
      std::string out;
      const int from = std::max(1, offset);
      const int to = limit > 0 ? from + limit - 1 : static_cast<int>(lines.size());
      for (int i = from; i <= to && i <= static_cast<int>(lines.size()); ++i) out += lines[static_cast<std::size_t>(i - 1)] + "\n";
      return ok(out);
    }
    constexpr std::size_t kMax = std::size_t{48} * 1024;
    if (text->size() > kMax) return ok(core::truncate_utf8(*text, kMax) + "\n... (truncated; use offset/limit)");
    return ok(*text);
  }
  if (c.name == "list_dir") {
    const std::string path = sget(in, "path");
    auto p = sb_.resolve_read(path.empty() ? "." : path);
    if (!p) return err(p.error().message);
    std::error_code ec;
    std::vector<std::string> names;
    for (const auto& e : fs::directory_iterator(*p, ec)) {
      const auto name = e.path().filename().string();
      if (name.starts_with('.')) continue;
      names.push_back(name + (e.is_directory(ec) ? "/" : ""));
    }
    if (ec) return err("cannot list " + (path.empty() ? std::string(".") : path));
    std::sort(names.begin(), names.end());
    return ok(core::join(names, "\n") + "\n");
  }
  return err("unknown tool " + c.name);
}

ToolOutcome DesignToolHost::screenshot(const std::string& input_json) {
  const auto in = json::parse(input_json, nullptr, false);
  if (static_cast<int>(shots_.size()) >= kMaxShots) return err(fmt::format("{} screenshots are enough: report what you saw", kMaxShots));
  const auto size = clamp_shot({.width = iget(in, "width", kDesktopShot.width),
                                .height = iget(in, "height", kDesktopShot.height),
                                .wait_ms = iget(in, "wait_ms", kDesktopShot.wait_ms)});
  const auto name = fmt::format("{}{}-{}x{}.png", prefix_, shots_.size() + 1, size.width, size.height);
  auto r = take_screenshot(target_, size, dir_ / name);
  if (!r) {
    ++failed_shots_;
    return err("the screenshot failed: " + r.error().message);
  }
  auto bytes = core::read_file(*r);
  if (!bytes) return err("the screenshot cannot be read: " + bytes.error().message);
  auto path = *r;
  const auto type = image_type(*bytes);
  if (type == "image/jpeg") {
    // A command may write a JPEG: its name says so, for the client that gets the file.
    auto jpg = path;
    jpg.replace_extension(".jpg");
    std::error_code ec;
    fs::rename(path, jpg, ec);
    if (!ec) path = std::move(jpg);
  }
  shots_.push_back(path);
  ToolOutcome out = ok(fmt::format("screenshot {}: {}x{}, {} ms after the start of {}. The picture comes with this answer; "
                                   "if you see no picture here, report status unseen.",
                                   path.filename().string(), size.width, size.height, size.wait_ms, target_.shown));
  out.images.push_back({type, core::base64(*bytes), path.string()});
  return out;
}

ToolOutcome DesignToolHost::finish(const std::string& input_json) {
  const auto in = json::parse(input_json, nullptr, false);
  DesignReport rep;
  rep.status = sget(in, "status");
  rep.summary = sget(in, "summary");
  if (rep.status != "ok" && rep.status != "defects" && rep.status != "unseen" && rep.status != "failed") {
    return err("status is ok, defects, unseen or failed");
  }
  if (rep.status == "failed" && failed_shots_ == 0) return err("take a screenshot first: failed is for screenshots that cannot be taken");
  if (rep.status != "failed" && shots_.empty()) return err("take a screenshot first: you judge the picture, not the code");
  if (in.is_object() && in.contains("defects") && in["defects"].is_array()) {
    std::vector<std::string> names;
    names.reserve(shots_.size());
    for (const auto& s : shots_) names.push_back(s.filename().string());
    for (const auto& d : in["defects"]) {
      DesignDefect x{sget(d, "block"), std::string(core::trim(sget(d, "what"))), std::string(core::trim(sget(d, "shot")))};
      if (x.what.empty()) return err("a defect says what is wrong (what)");
      if (!blocks_.contains(x.block)) {
        return err(fmt::format("{} is no block with code; name the one that draws it: {}", x.block.empty() ? "\"\"" : x.block,
                               core::join(std::vector<std::string>(blocks_.begin(), blocks_.end()), ", ")));
      }
      if (!x.shot.empty() && std::find(names.begin(), names.end(), x.shot) == names.end()) {
        return err(fmt::format("{} is none of your screenshots: {}", x.shot, core::join(names, ", ")));
      }
      rep.defects.push_back(std::move(x));
    }
  }
  if (rep.status == "defects" && rep.defects.empty()) return err("status defects lists them in defects");
  if (rep.status == "ok") rep.defects.clear();
  report_ = std::move(rep);
  return {"reported", false, true};
}

}  // namespace kk::agents
