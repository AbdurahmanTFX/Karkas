#pragma once
// What an HTML page loads (docs/adr/0086). A page is no code of a known language: the program only reads which local
// files its tags name, so that a page that asks for a file nobody wrote is found without a model and without a browser.
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace kk::project {

struct Block;
struct Project;
struct Schema;

// .html, .htm and .css: files of a web page. They hold no facts (no symbols, no calls) but are part of their block.
bool is_page_file(const std::filesystem::path& p);
bool is_html_file(const std::filesystem::path& p);

struct PageRef {
  std::string tag;     // "script", "link", "img" ...
  std::string target;  // as written
  int line = 0;
  bool module = false;  // <script type="module">
};
// The files the tags of a page load, in order. Comments and the bodies of <script> and <style> are skipped.
std::vector<PageRef> page_refs(std::string_view html);

// The project file a reference of the page `page` (path relative to the project root) names; "" when it is no file next
// to the page: an address, data:, a path from the server's root, a template placeholder, or a file outside the project.
std::string page_ref_file(std::string_view page, std::string_view target);

// The block that holds the stylesheet of a page: it offers no function and its files or its card say so. Its agent reads
// every page and script it styles and works after them; otherwise it invents the names of their classes.
bool is_style_block(const Project& project, const Block& b, const std::filesystem::path& root);

// The files in the folder of a block outside C/C++ (flat_blocks), absolute and sorted: no card, no pins, no agent files, no
// mocks, nothing hidden, no build trees and nothing of a child block; its tests only when asked.
std::vector<std::filesystem::path> flat_block_files(const Schema& schema, const Block& b, bool with_tests = false);

}  // namespace kk::project
