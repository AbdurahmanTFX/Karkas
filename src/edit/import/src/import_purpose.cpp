#include "import_steps.hpp"

#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/project/lang.hpp"

namespace kk::edit {

// The first comment block at the top of a file, before the first declaration; its first
// sentence becomes the purpose. License headers and decoration lines are skipped.
std::string comment_purpose(const std::string& text) {
  std::vector<std::string> buf;
  bool collecting = false;
  bool in_block = false;
  auto flush_if_license = [&] {
    std::string all = base::join(buf, " ");
    if (base::contains(all, "Copyright") || base::contains(all, "SPDX") || base::contains(all, "License") ||
        base::contains(all, "(c)")) {
      buf.clear();
      collecting = false;
    }
  };
  for (const auto& raw : base::split(text, '\n', false)) {
    std::string l(base::trim(raw));
    if (in_block) {
      auto end = l.find("*/");
      std::string part = end == std::string::npos ? l : l.substr(0, end);
      while (!part.empty() && part[0] == '*') part.erase(0, 1);
      if (!base::trim(part).empty()) buf.emplace_back(base::trim(part));
      if (end != std::string::npos) {
        in_block = false;
        flush_if_license();
      }
      continue;
    }
    if (l.empty()) {
      if (collecting) {
        flush_if_license();
        if (!buf.empty()) break;
      }
      continue;
    }
    if (l.starts_with("//")) {
      std::string c = l.substr(2);
      while (!c.empty() && (c[0] == '/' || c[0] == '!')) c.erase(0, 1);
      c = std::string(base::trim(c));
      bool decoration = !c.empty() && std::all_of(c.begin(), c.end(), [](char ch) { return ch == '=' || ch == '-' || ch == '*' || ch == '/'; });
      if (!c.empty() && !decoration) buf.push_back(c);
      collecting = true;
      continue;
    }
    if (l.starts_with("/*")) {
      std::string c = l.substr(2);
      while (!c.empty() && (c[0] == '*' || c[0] == '!')) c.erase(0, 1);
      auto end = c.find("*/");
      if (end != std::string::npos) {
        c = c.substr(0, end);
        if (!base::trim(c).empty()) buf.emplace_back(base::trim(c));
        flush_if_license();
      } else {
        if (!base::trim(c).empty()) buf.emplace_back(base::trim(c));
        in_block = true;
      }
      collecting = true;
      continue;
    }
    if (l[0] == '#' || (l.ends_with(";") && (l.starts_with("class ") || l.starts_with("struct ") || l.starts_with("using ")))) {
      if (collecting && !buf.empty()) break;
      continue;
    }
    break;  // the first declaration
  }
  if (buf.empty()) return {};
  std::string all = base::join(buf, " ");
  if (auto dot = all.find(". "); dot != std::string::npos) all = all.substr(0, dot);
  while (!all.empty() && (all.back() == '.' || all.back() == ':' || all.back() == ' ')) all.pop_back();
  if (all.size() > 100) {  // W04: a purpose is one short line
    auto cut = all.rfind(' ', 97);
    all = all.substr(0, cut == std::string::npos ? 97 : cut);
    while (!all.empty() && (all.back() == ',' || all.back() == ' ' || all.back() == ':')) all.pop_back();
    all += "…";
  }
  return all;
}

// The leading comment of a file in a language other than C/C++, as "//" lines for comment_purpose:
// "#" or "--" lines after a shebang, a Python module docstring, a leading block comment (ADR 0051).
std::string lead_comment(const project::Language& lang, const std::string& text) {
  std::string out;
  auto lines = base::split(text, '\n', false);
  std::size_t i = 0;
  while (i < lines.size()) {
    std::string l(base::trim(lines[i]));
    if (l.empty() || l.starts_with("#!") || l.starts_with("<?php") || l.starts_with("# -*-") || l.starts_with("\"use strict\"") ||
        l.starts_with("'use strict'") || l.starts_with("package ")) {
      ++i;
      continue;
    }
    break;
  }
  if (i >= lines.size()) return out;
  std::string first(base::trim(lines[i]));
  if (lang.triple_quotes && (first.starts_with("\"\"\"") || first.starts_with("'''"))) {
    const std::string q = first.substr(0, 3);
    std::string body = first.substr(3);
    for (std::size_t k = i;; ++k) {
      auto end = body.find(q);
      if (end != std::string::npos) body = body.substr(0, end);
      if (!base::trim(body).empty()) out += "// " + std::string(base::trim(body)) + "\n";
      if (end != std::string::npos || k + 1 >= lines.size()) break;
      body = lines[k + 1];
    }
    return out;
  }
  for (const auto& [open, close] : lang.block_comments) {
    if (!first.starts_with(open) || open.front() == '=') continue;
    std::string body = first.substr(open.size());
    for (std::size_t k = i;; ++k) {
      auto end = body.find(close);
      if (end != std::string::npos) body = body.substr(0, end);
      std::string b(base::trim(body));
      while (!b.empty() && (b.front() == '*' || b.front() == '-')) b.erase(0, 1);
      if (!base::trim(b).empty()) out += "// " + std::string(base::trim(b)) + "\n";
      if (end != std::string::npos || k + 1 >= lines.size()) break;
      body = lines[k + 1];
    }
    return out;
  }
  for (; i < lines.size(); ++i) {
    std::string l(base::trim(lines[i]));
    bool comment = false;
    for (const auto& lc : lang.line_comments) {
      if (!l.starts_with(lc)) continue;
      std::string c = l.substr(lc.size());
      while (!c.empty() && c.front() == lc.back()) c.erase(0, 1);  // "##", "---", "///"
      out += "// " + std::string(base::trim(c)) + "\n";
      comment = true;
      break;
    }
    if (!comment) break;
  }
  return out;
}

}  // namespace kk::edit
