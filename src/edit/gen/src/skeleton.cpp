#include "kk/edit/gen.hpp"

#include <algorithm>
#include <cctype>
#include <expected>
#include <filesystem>
#include <fmt/format.h>
#include <functional>
#include <regex>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "kk/analysis/code_files.hpp"
#include "kk/base/error.hpp"
#include "kk/base/generated.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/target_template.hpp"
#include "kk/base/text.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/model.hpp"
#include "kk/project/page.hpp"
#include "kk/project/project_files.hpp"
#include "kk/project/schema.hpp"

namespace kk::edit {

namespace fs = std::filesystem;

namespace {

// Words JavaScript or Python keep for themselves: "export" and "class" are good names in a card and none in the code.
bool is_reserved(std::string_view name) {
  static const std::set<std::string, std::less<>> kWords = {
      "and", "arguments", "as", "assert", "async", "await", "break", "case", "catch", "class", "const", "continue", "debugger", "def", "default", "del",
      "delete", "do", "elif", "else", "enum", "eval", "except", "export", "extends", "false", "finally", "for", "from", "function", "global", "if",
      "implements", "import", "in", "instanceof", "interface", "is", "lambda", "let", "new", "nonlocal", "not", "null", "or", "package", "pass",
      "private", "protected", "public", "raise", "return", "static", "super", "switch", "this", "throw", "true", "try", "typeof", "var", "void",
      "while", "with", "yield"};
  return kWords.contains(name);
}

// A parameter of a card ("items", "x: int", "Frame[]") as a name of the code and, when the card tells it, its type.
struct ParamName {
  std::string name, type;
};

std::vector<ParamName> param_names(const project::Block& b, const project::Port& fn) {
  std::vector<ParamName> out;
  for (const auto& p : fn.params) {
    ParamName n;
    const auto colon = p.find(':');
    n.name = std::string(base::trim(std::string_view(p).substr(0, colon)));
    if (colon != std::string::npos) n.type = std::string(base::trim(std::string_view(p).substr(colon + 1)));
    static const std::regex kName("[a-z_$][A-Za-z0-9_$]*");
    if (!std::regex_match(n.name, kName)) {  // a type without a name
      if (n.type.empty()) n.type = n.name;
      n.name = base::to_ident(n.name);
      if (!base::is_ident(n.name)) n.name = "arg";
    }
    if (n.type.empty()) {  // the port of the same name says what it is
      if (const auto* in = b.port(n.name); in != nullptr && in->dir == project::PortDir::In) n.type = in->type;
    }
    const auto same = std::count_if(out.begin(), out.end(), [&](const ParamName& o) { return o.name == n.name || o.name.starts_with(n.name + "_"); });
    if (same > 0) n.name += "_" + std::to_string(same + 1);
    if (is_reserved(n.name)) n.name += "_";
    out.push_back(std::move(n));
  }
  return out;
}

std::string param_list(const std::vector<ParamName>& params) {
  std::vector<std::string> names;
  for (const auto& p : params) names.push_back(p.name);
  return base::join(names, ", ");
}

// The files of a block of a web page: "css", "js" ... in its folder, without its tests.
std::vector<fs::path> own_files_of(const project::Schema& s, const project::Block& b) {
  auto out = project::flat_block_files(s, b);
  std::erase_if(out, [](const fs::path& f) { return !project::is_code_file(f) && !project::is_page_file(f); });
  return out;
}

bool has_fn(const project::Block& b) {
  return std::any_of(b.ports.begin(), b.ports.end(), [](const project::Port& p) { return p.dir == project::PortDir::Fn; });
}

std::string jsdoc_of(const project::Block& b, const project::Port& fn, std::string_view indent) {
  std::string out = fmt::format("{}/**\n{} * {}\n", indent, indent, fn.signature());
  for (const auto& p : param_names(b, fn)) {
    if (!p.type.empty()) out += fmt::format("{} * @param {{{}}} {}\n", indent, p.type, p.name);
  }
  if (!fn.ret.empty() && fn.ret != "void") out += fmt::format("{} * @returns {{{}}}\n", indent, fn.ret);
  return out + fmt::format("{} */\n", indent);
}

// The types of the cards nobody declares: their fields are for the block's worker to write down.
std::string typedefs_of(const project::Block& b) {
  std::string out;
  std::set<std::string> seen;
  for (const auto& p : b.ports) {
    if (p.dir != project::PortDir::Out || b.kind != project::BlockKind::Shared) continue;
    auto type = p.type.substr(0, p.type.find('['));
    if (!type.empty() && std::isupper(static_cast<unsigned char>(type[0])) != 0 && seen.insert(type).second) {
      out += fmt::format("/**\n * @typedef {{Object}} {}\n */\n\n", type);
    }
  }
  return out;
}

// A classic script (docs/adr/0086): it runs in a page opened from a file, where a browser loads no modules, and node's
// require() loads it for the tests.
std::string classic_script(const project::Block& b) {
  std::string body = fmt::format("// karkas:skeleton\n// block: {}\n", b.id);
  if (b.purpose.set) body += fmt::format("// {}\n", b.purpose.value);
  if (b.kind == project::BlockKind::Entry) {
    return body + "// The page loads this script last: it calls the other blocks along the links of the card.\n";
  }
  body += "\n" + typedefs_of(b);
  if (!has_fn(b)) return body;
  const auto global = script_global(b.id);
  body += fmt::format("var {} = {{\n", global);
  for (const auto& p : b.ports) {
    if (p.dir != project::PortDir::Fn) continue;
    body += jsdoc_of(b, p, "  ") + fmt::format("  {}: function ({}) {{\n    throw new Error(\"{}.{} is not written yet\");\n  }},\n", p.name,
                                               param_list(param_names(b, p)), global, p.name);
  }
  return body + fmt::format("}};\n\nif (typeof module !== \"undefined\") module.exports = {};\n", global);
}

// The page of the entry block: it loads the stylesheets and the scripts of the other blocks, a script after the scripts
// of the blocks it uses, then its own.
std::string page_text(const project::Schema& s, const project::Block& entry, const std::string& own_script) {
  std::vector<std::string> order;
  std::set<std::string> seen = {entry.id};
  const auto links = s.links();
  std::function<void(const project::Block&)> visit = [&](const project::Block& b) {
    if (!b.has_code() || b.external() || !seen.insert(b.id).second) return;
    if (!project::is_style_block(s.project, b, s.root)) {  // it may read every block, it needs none
      for (const auto& n : project::allowed_api_blocks(s, b.id, links)) {
        if (const auto* nb = s.find(n)) visit(*nb);
      }
    }
    order.push_back(b.id);
  };
  for (const auto& b : s.blocks) visit(b);
  std::string styles, scripts;
  for (const auto& id : order) {
    const auto& b = *s.find(id);
    for (const auto& f : own_files_of(s, b)) {
      const auto rel = fs::path(b.dir + "/" + base::rel_str(s.root / b.dir, f)).lexically_relative(entry.dir).generic_string();
      const auto ext = base::to_lower(f.extension().string());
      if (ext == ".css") styles += fmt::format("  <link rel=\"stylesheet\" href=\"{}\">\n", rel);
      if (ext == ".js" && has_fn(b)) scripts += fmt::format("  <script src=\"{}\"></script>\n", rel);
    }
  }
  return fmt::format(
      "<!DOCTYPE html>\n<!-- karkas:skeleton: the page of block {} -->\n<html>\n<head>\n  <meta charset=\"utf-8\">\n"
      "  <meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">\n  <title>{}</title>\n{}</head>\n<body>\n"
      "  <main id=\"{}\"></main>\n{}  <script src=\"{}\"></script>\n</body>\n</html>\n",
      entry.id, s.project.name, styles, project::target_name(entry.id), scripts, own_script);
}

// One starter file per block without files, right in blocks/<id>/ (MLANG-04): its fn lines as stubs of the language.
Result<GenResult> write_flat_skel(const project::Schema& s, std::string_view block) {
  base::GenResult g;
  const bool page = project::is_page_project(s.project);
  if (project::project_languages(s.project).empty() && !page) return g;
  auto write = [&](const fs::path& path, const std::string& body) -> VoidResult {
    if (auto r = base::write_file(path, body); !r) return r;
    g.written.push_back(base::rel_str(s.root, path));
    return {};
  };
  std::vector<const project::Block*> pages;
  for (const auto& b : s.blocks) {
    if (!b.has_code() || b.external()) continue;
    if (!block.empty() && block != "all" && !project::Schema::is_under(block, b.id)) continue;
    if (!project::flat_block(s.project, b) || !own_files_of(s, b).empty()) continue;
    const auto root = s.root / b.dir;
    const auto name = project::last_segment(b.id);
    if (project::is_style_block(s.project, b, s.root)) {
      const std::string purpose = b.purpose.set ? fmt::format("/* {} */\n", base::replace_all(b.purpose.value, "*/", "* /")) : std::string();
      if (auto r = write(root / (name + ".css"), fmt::format("/* karkas:skeleton */\n/* block: {} */\n{}", b.id, purpose)); !r) return std::unexpected(r.error());
      continue;
    }
    // Each block in its own language: a page whose pictures Python makes has both (docs/adr/0120). Where nobody says which it is (W16),
    // a file of the wrong one would only be in the way.
    const auto* lang = b.language.empty() ? nullptr : project::language_by_id(b.language);
    if (lang == nullptr) continue;
    std::string ext;
    for (const auto& e : lang->exts) {
      if (std::find(lang->interface_exts.begin(), lang->interface_exts.end(), e) == lang->interface_exts.end()) {
        ext = e;
        break;
      }
    }
    if (ext.empty()) continue;
    const std::string cmt = lang->line_comments.empty() ? "//" : lang->line_comments.front();
    const bool script = lang->id == "javascript" || lang->id == "typescript";
    if (page && lang->id == "javascript") {
      if (auto r = write(root / (name + ".js"), classic_script(b)); !r) return std::unexpected(r.error());
      if (b.kind == project::BlockKind::Entry) pages.push_back(&b);
      continue;
    }
    const std::string stem = b.kind == project::BlockKind::Entry ? (script ? "index" : "main") : name;
    std::string body = fmt::format("{} karkas:skeleton\n{} block: {}\n", cmt, cmt, b.id);
    if (b.purpose.set) body += fmt::format("{} {}\n", cmt, b.purpose.value);
    body += "\n";
    if (script) body += typedefs_of(b);
    for (const auto& p : b.ports) {
      if (p.dir != project::PortDir::Fn) continue;
      const auto params = param_list(param_names(b, p));
      if (lang->id == "python") {
        body += fmt::format("def {}({}):\n    raise NotImplementedError\n\n", p.name, params);
      } else if (script) {
        body += jsdoc_of(b, p, "") + fmt::format("export function {}({}) {{\n  throw new Error('not implemented');\n}}\n\n", p.name, params);
      } else if (lang->id == "rust") {
        body += fmt::format("pub fn {}() {{\n    todo!();\n}}\n\n", p.name);
      } else if (lang->id == "go") {
        std::string nm = p.name;
        if (!nm.empty()) nm[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(nm[0])));
        body += fmt::format("func {}() {{\n\tpanic(\"not implemented\")\n}}\n\n", nm);
      }
    }
    if (auto r = write(root / (stem + ext), body); !r) return std::unexpected(r.error());
  }
  for (const auto* b : pages) {  // after the files they load
    if (auto r = write(s.root / b->dir / "index.html", page_text(s, *b, project::last_segment(b->id) + ".js")); !r) return std::unexpected(r.error());
  }
  return g;
}

}  // namespace

std::string script_global(std::string_view block) {
  // Names `var x = {}` cannot set in a window: read-only, or turned into a string.
  static const std::set<std::string, std::less<>> kTaken = {"window", "document", "location", "top", "history", "navigator", "closed", "frames", "name",
                                                            "status", "self", "parent", "length", "origin", "screen", "event", "crypto", "caches",
                                                            "localStorage", "sessionStorage", "module", "exports", "require"};
  auto name = project::target_name(block);
  return kTaken.contains(name) || is_reserved(name) ? name + "_block" : name;
}

Result<GenResult> write_skel(const project::Schema& s, std::string_view block) {
  if (!project::project_has_cpp(s.project)) return write_flat_skel(s, block);
  auto beside = write_flat_skel(s, block);  // the blocks in other languages
  if (!beside) return beside;
  base::GenResult g = std::move(*beside);
  const auto& dirs = s.project.dirs;
  const auto files = analysis::collect_code_files(s);
  auto touch = [&](const fs::path& p) -> VoidResult {
    if (fs::exists(p)) return {};
    if (auto r = base::write_file(p, ""); !r) return r;
    g.written.push_back(base::rel_str(s.root, p));
    return {};
  };
  for (const auto& b : s.blocks) {
    if (!b.has_code() || b.kind == project::BlockKind::Shared) continue;
    if (b.external() || project::flat_block(s.project, b)) continue;  // imported code: the project builds it itself (docs/adr/0009)
    if (!block.empty() && block != "all" && !project::Schema::is_under(block, b.id)) continue;
    auto root = s.root / b.dir;
    std::string includes;
    std::error_code ec;
    std::vector<std::string> hs;
    for (fs::recursive_directory_iterator it(root / dirs.api, fs::directory_options::skip_permission_denied, ec), end; it != end; it.increment(ec)) {
      const auto& e = *it;
      if (e.is_regular_file(ec) && project::is_code_file(e.path())) hs.push_back(base::rel_str(root / dirs.api, e.path()));
    }
    std::sort(hs.begin(), hs.end());
    if (b.kind == project::BlockKind::Entry) {
      std::vector<std::string> all;
      for (const auto& x : s.blocks) {
        if (!x.has_code() || x.id == b.id) continue;
        for (fs::recursive_directory_iterator it(s.root / x.dir / dirs.api, fs::directory_options::skip_permission_denied, ec), end; it != end; it.increment(ec)) {
          const auto& e = *it;
          if (e.is_regular_file(ec) && project::is_code_file(e.path())) all.push_back(base::rel_str(s.root / x.dir / dirs.api, e.path()));
        }
      }
      std::sort(all.begin(), all.end());
      for (const auto& h : all) includes += fmt::format("#include \"{}\"\n", h);
      if (!project::has_cpp(root / dirs.impl)) {
        auto m = base::target_template("skel_main.cpp", {{"block", b.id}});
        auto c = base::target_template("skel_compose.cpp", {{"project", s.project.name}, {"includes", includes}});
        if (!m || !c) return kk::fail("templates", "missing entry skeleton templates");
        if (auto r = base::write_file(root / dirs.impl / "main.cpp", *m); !r) return std::unexpected(r.error());
        if (auto r = base::write_file(root / dirs.impl / "compose.cpp", *c); !r) return std::unexpected(r.error());
        g.written.push_back(base::rel_str(s.root, root / dirs.impl / "main.cpp"));
        g.written.push_back(base::rel_str(s.root, root / dirs.impl / "compose.cpp"));
      }
      continue;
    }
    for (const auto& h : hs) includes += fmt::format("#include \"{}\"\n", h);
    if (!project::has_cpp(root / dirs.impl) && !analysis::whole_in_headers(s, files, b.id)) {
      auto t = base::target_template("skel_impl.cpp", {{"block", b.id}, {"api", dirs.api}, {"includes", includes}});
      if (!t) return std::unexpected(t.error());
      auto p = root / dirs.impl / (project::last_segment(b.id) + ".cpp");
      if (auto r = base::write_file(p, *t); !r) return std::unexpected(r.error());
      g.written.push_back(base::rel_str(s.root, p));
    }
    for (const auto& sub : {fs::path(dirs.tests) / "contract" / ".gitkeep", fs::path(dirs.tests) / "unit" / ".gitkeep",
                            fs::path(dirs.mocks) / ".gitkeep"}) {
      if (auto r = touch(root / sub); !r) return std::unexpected(r.error());
    }
  }
  return g;
}

}  // namespace kk::edit
