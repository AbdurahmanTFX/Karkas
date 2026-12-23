#include "kk/project/page.hpp"

#include <algorithm>
#include <cctype>

#include "kk/base/text.hpp"
#include "kk/project/model.hpp"
#include "kk/project/project_files.hpp"
#include "kk/project/schema.hpp"

namespace kk::project {

namespace {

constexpr auto npos = std::string_view::npos;

bool space(char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; }
bool name_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '-' || c == ':' || c == '_'; }

// Position of `what` (lower case) from `at`, without regard to case.
std::size_t find_nocase(std::string_view text, std::string_view what, std::size_t at) {
  for (; at + what.size() <= text.size(); ++at) {
    std::size_t i = 0;
    while (i < what.size() && std::tolower(static_cast<unsigned char>(text[at + i])) == what[i]) ++i;
    if (i == what.size()) return at;
  }
  return npos;
}

// The attribute whose value names the file a tag loads, "" for a tag that loads none.
std::string_view loads(std::string_view tag) {
  if (tag == "link") return "href";
  for (std::string_view t : {"script", "img", "source", "audio", "video", "iframe", "track", "embed"}) {
    if (tag == t) return "src";
  }
  return {};
}

}  // namespace

bool is_html_file(const std::filesystem::path& p) {
  const auto ext = base::to_lower(p.extension().string());
  return ext == ".html" || ext == ".htm";
}

bool is_page_file(const std::filesystem::path& p) { return is_html_file(p) || base::to_lower(p.extension().string()) == ".css"; }

std::vector<PageRef> page_refs(std::string_view html) {
  std::vector<PageRef> out;
  int line = 1;
  std::size_t counted = 0;
  for (std::size_t i = html.find('<'); i < html.size(); i = html.find('<', i)) {
    if (html.substr(i).starts_with("<!--")) {
      const auto end = html.find("-->", i + 4);
      if (end == npos) break;
      i = end + 3;
      continue;
    }
    const std::size_t at = i++;
    std::string tag;
    while (i < html.size() && name_char(html[i])) tag += static_cast<char>(std::tolower(static_cast<unsigned char>(html[i++])));
    if (tag.empty()) continue;  // "</a>", "<!doctype", "a < b"
    PageRef ref{tag, "", 0, false};
    const auto wanted = loads(tag);
    while (i < html.size() && html[i] != '>') {
      if (!name_char(html[i])) {
        ++i;
        continue;
      }
      std::string name;
      while (i < html.size() && name_char(html[i])) name += static_cast<char>(std::tolower(static_cast<unsigned char>(html[i++])));
      while (i < html.size() && space(html[i])) ++i;
      if (i >= html.size() || html[i] != '=') continue;
      ++i;
      while (i < html.size() && space(html[i])) ++i;
      std::string_view value;
      if (i < html.size() && (html[i] == '"' || html[i] == '\'')) {
        const auto end = html.find(html[i], i + 1);
        if (end == npos) return out;
        value = html.substr(i + 1, end - i - 1);
        i = end + 1;
      } else {
        const auto from = i;
        while (i < html.size() && !space(html[i]) && html[i] != '>') ++i;
        value = html.substr(from, i - from);
      }
      if (name == wanted && !wanted.empty()) ref.target = std::string(base::trim(value));
      if (name == "type" && base::to_lower(base::trim(value)) == "module") ref.module = true;
    }
    if (i >= html.size()) break;
    if (!ref.target.empty()) {
      line += static_cast<int>(std::count(html.begin() + static_cast<std::ptrdiff_t>(counted), html.begin() + static_cast<std::ptrdiff_t>(at), '\n'));
      counted = at;
      ref.line = line;
      out.push_back(std::move(ref));
    }
    if (tag == "script" || tag == "style") {
      i = find_nocase(html, "</" + tag, i);
      if (i == npos) break;
    }
  }
  return out;
}

bool is_style_block(const Project& project, const Block& b, const std::filesystem::path& root) {
  const auto words = base::split_ws(base::to_lower(project.lang.value));
  const bool web = std::any_of(words.begin(), words.end(), [](const std::string& w) { return w == "html" || w == "css"; });
  if (!web || b.external() || (b.kind != BlockKind::Leaf && b.kind != BlockKind::Shared)) return false;
  if (std::any_of(b.ports.begin(), b.ports.end(), [](const Port& p) { return p.dir == PortDir::Fn; })) return false;
  std::string card = b.purpose.value;
  for (const auto* list : {&b.invs, &b.notes}) {
    for (const auto& t : *list) card += "\n" + t.text;
  }
  card = base::to_lower(card);
  if (base::contains(card, "stylesheet") || base::contains(card, ".css") || base::contains(card, "css file")) return true;
  bool css = false;
  std::error_code ec;
  for (std::filesystem::recursive_directory_iterator it(root / b.dir, std::filesystem::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
    if (base::to_lower(it->path().extension().string()) == ".css") css = true;
    if (is_code_file(it->path()) && it->path().lexically_relative(root / b.dir).begin()->string() != project.dirs.tests) return false;
  }
  return css;
}

std::vector<std::filesystem::path> flat_block_files(const Schema& schema, const Block& b, bool with_tests) {
  namespace fs = std::filesystem;
  const auto root = schema.root / b.dir;
  const auto& dirs = schema.project.dirs;
  std::vector<fs::path> out;
  std::error_code ec;
  for (auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec); !ec && it != fs::recursive_directory_iterator();
       it.increment(ec)) {
    const auto name = it->path().filename().string();
    std::error_code fec;
    if (it->is_directory(fec)) {
      const bool top = it.depth() == 0;
      if (name.starts_with(".") || name == "node_modules" || name == "__pycache__" || is_build_dir(it->path()) || (top && name == dirs.mocks) ||
          (top && !with_tests && name == dirs.tests) || fs::exists(it->path() / "block.ksl", fec)) {
        it.disable_recursion_pending();
      }
      continue;
    }
    if (it->is_regular_file(fec) && !name.starts_with(".") && !name.ends_with(".ksl") && name != "AGENTS.md" && name != "CLAUDE.md") out.push_back(it->path());
  }
  std::sort(out.begin(), out.end());
  return out;
}

std::string page_ref_file(std::string_view page, std::string_view target) {
  target = target.substr(0, target.find_first_of("?#"));
  if (target.empty() || target.front() == '/' || target.find_first_of("{}<>\\") != npos) return {};
  if (const auto colon = target.find(':'); colon != npos && colon < target.find('/')) return {};  // a scheme
  std::string path;
  for (std::size_t i = 0; i < target.size(); ++i) {
    if (target[i] != '%') {
      path += target[i];
      continue;
    }
    const auto hex = [](char c) { return std::isxdigit(static_cast<unsigned char>(c)) != 0; };
    if (i + 2 >= target.size() || !hex(target[i + 1]) || !hex(target[i + 2])) return {};  // %PUBLIC_URL%
    path += static_cast<char>(std::stoi(std::string(target.substr(i + 1, 2)), nullptr, 16));
    i += 2;
  }
  const auto file = (std::filesystem::path(page).parent_path() / path).lexically_normal().generic_string();
  return file.starts_with("..") || file == "." ? std::string() : file;
}

}  // namespace kk::project
