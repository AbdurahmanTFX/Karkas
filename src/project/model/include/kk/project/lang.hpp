#pragma once
// Programming languages Karkas knows (docs/adr/0051): which files are code, how their comments and
// strings look, and which files are a contract other blocks read. Data only; the analysis of each
// language lives in kk_code.
#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kk::project {

struct Block;
struct Project;

struct Language {
  std::string id;    // "cpp", "python", ... (the word of `lang` in project.ksl)
  std::string name;  // "C/C++", "Python"
  std::vector<std::string> exts;        // ".py" (lowercase; ".d.ts" style double extensions allowed)
  std::vector<std::string> interface_exts;  // files that only declare: ".h", ".pyi", ".d.ts", ".mli"
  // true: the interface lives in its own files (C/C++ headers) and the other files are implementation;
  // false: every file is its own interface (Python, Go, Rust, shell ...), its public names are the api.
  bool split_interface = false;
  std::vector<std::string> line_comments;                          // "//", "#", "--"
  std::vector<std::pair<std::string, std::string>> block_comments;  // {"/*", "*/"}
  std::string quotes;              // characters that open a string: "\"'`"
  bool triple_quotes = false;      // """ and ''' strings (Python, Kotlin, Swift, Julia ...)
  bool hash_comment_after_space = false;  // shell: '#' starts a comment only at a word start
  bool package_is_folder = false;  // Go: the files of one folder are one module
  std::vector<std::string> aliases;  // other words for `lang`: "c", "c++" -> cpp
};

// Every language Karkas knows, in a fixed order.
const std::vector<Language>& languages();
// By `lang` word or alias ("cpp", "c", "python", "sh"); nullptr when unknown.
const Language* language_by_id(std::string_view id);
// By the file name (extension, ".d.ts" before ".ts"); nullptr when the file is no known code.
const Language* language_of(const std::filesystem::path& p);
// Where the regular expression of JavaScript or TypeScript that begins with the "/" at `at` ends, behind its last "/"; `at` where none begins.
// `before`: what stands before it without comments; behind a value it divides.
std::size_t regex_end(const Language& lang, std::string_view text, std::size_t at, std::string_view before);
// A string that says each character as it is, R"x(...)x" of C++, r#"..."# of Rust, @"..." of C#, `...` of Go, #"..."# of Swift, by its first
// quote: from its first letter to behind its end. Nothing, {quote, quote}, where it is no such one.
std::pair<std::size_t, std::size_t> raw_string(const Language& lang, std::string_view text, std::size_t quote);
// A file that only declares: a C/C++ header, a Python stub (.pyi), a TypeScript .d.ts, an OCaml .mli.
bool is_interface_file(const std::filesystem::path& p);
// A file other blocks may read as the contract of its block: an interface file, or a file of a
// language that keeps no separate interface (its public names are the api).
bool is_contract_file(const std::filesystem::path& p);

// True when project.ksl leaves the language undecided (`lang auto`, chosen on L0 design).
bool is_auto_lang(const Project& p);
// The languages of the project: the words of `lang` in project.ksl ("lang cpp python lua"), each
// resolved through its aliases. Empty for `lang auto`; an empty/unset `lang` means C/C++.
std::vector<const Language*> project_languages(const Project& p);
// True when C/C++ is one of the project's languages (false for `lang auto` and `lang notes`).
bool project_has_cpp(const Project& p);
// The blocks of the project keep their files right in their folder, blocks/<id>/ (docs/adr/0086): every language but C/C++,
// where a file is its own interface, and web pages. False for C/C++ (api/ and impl/), notes and an unsettled `lang auto`.
bool flat_blocks(const Project& p);
// This block does so: of a project like that, or beside C/C++ one whose card says another language (docs/adr/0132).
bool flat_block(const Project& p, const Block& b);
// `lang` names html and no language but JavaScript: the project is a page that loads the files of its blocks, without a
// build step. With another language (a server, TypeScript) the pages are that program's matter, except where JavaScript comes first and
// the schema loader found a page that opens from its file (docs/adr/0120).
bool is_page_project(const Project& p);
// A code file of one of the project's languages (orphan check, import, init).
bool is_project_code(const Project& p, const std::filesystem::path& file);

}  // namespace kk::project
