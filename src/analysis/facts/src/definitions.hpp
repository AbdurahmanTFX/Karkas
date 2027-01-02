#pragma once
// A file cut into its definitions, each with its lines, its hash and the names it uses (docs/adr/0095). The three
// extractors (tree-sitter for C++, tag queries, the lexical one) end with a call of one of these.
#include <tree_sitter/api.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/analysis/analyzer.hpp"
#include "kk/project/lang.hpp"

namespace kk::analysis {

// "env:NAME" and "file:path/name.ext" in a piece of code: what blocks share without a call. Sorted.
std::vector<std::string> shared_flows(std::string_view code);

// The code ends with the word that starts a definition: "  def ", "function* ". The name after it is no call.
bool defines_next(std::string_view before);

// The text without comments and strings, but with the values in the strings: they are code (`${f(x)}`, f"{f(x)}").
std::string code_with_values(const project::Language& lang, std::string_view text);

using ByteSpan = std::pair<std::uint32_t, std::uint32_t>;

// What the parser is given in place of something it does not know.
struct Instead {
  // A class of C++ has no member "LIB_A { ... }": a function "$0() { ... }" stands there, and $0 is LIB_A.
  std::map<std::string, std::string, std::less<>> blocks;
  // int f(a, b) int a; char *b; {: int f(int a, char *b) {. Type and name of each, by the place of the "(".
  using Parameters = std::vector<std::pair<std::string, std::string>>;
  std::map<std::uint32_t, Parameters> old_heads;

  [[nodiscard]] const Parameters* old_head(TSNode parameters) const;
};

// Namespaces in namespaces, classes in classes: nobody writes so many, and the stack of the program has an end.
inline constexpr int kDeepest = 1000;
class Deeper {
 public:
  explicit Deeper(int& depth) : depth_(depth) { ++depth_; }
  ~Deeper() { --depth_; }
  Deeper(const Deeper&) = delete;
  Deeper& operator=(const Deeper&) = delete;

 private:
  int& depth_;
};

// A definition of a syntax tree while its file is being cut.
struct TreeDef {
  DefFact fact;
  TSNode whole{};               // its extent, with what wraps it: template <...>, export
  std::vector<TSNode> heads;    // what stands before it and belongs to it: the attributes of Rust
  std::string own;              // the last part of its name
  std::vector<ByteSpan> holes;  // definitions inside it that stand for themselves
  std::vector<std::string> also_uses;  // names it uses by its place: the class of a method
};

// Hashes and names of the pieces of one syntax tree.
class TreeText {
 public:
  TreeText(std::string_view src, std::string_view lang, const Instead* instead = nullptr) : src_(src), lang_(lang), instead_(instead) {}

  [[nodiscard]] std::string text(TSNode n) const;
  [[nodiscard]] static ByteSpan span(TSNode n) { return {ts_node_start_byte(n), ts_node_end_byte(n)}; }
  // The fact with its lines, hash, calls, uses and flows.
  [[nodiscard]] DefFact finish(TreeDef d) const;
  // The hash of what is left of `nodes` outside `taken`; "" when nothing but punctuation is. A node inside the one before
  // it is counted once; `taken` goes by its start.
  [[nodiscard]] std::string rest(const std::vector<TSNode>& nodes, const std::vector<ByteSpan>& taken) const;
  // What macro this name stands for, if it does for one.
  [[nodiscard]] const std::string* block_macro(std::string_view name) const;

 private:
  // The tokens of a node without comments and holes; a string is one token.
  void tokens(TSNode n, const std::vector<ByteSpan>& holes, std::string_view own, std::string& out, bool* names) const;
  void names(TSNode n, const std::vector<ByteSpan>& holes, DefFact& out, std::string_view own) const;
  void cpp_names(TSNode n, struct Names& into, std::vector<TSNode>& next) const;
  void other_names(TSNode n, struct Names& into, std::vector<TSNode>& next) const;

  std::string_view src_;
  std::string_view lang_;
  const Instead* instead_;
};

// Base::operator=(lib::move(x)) behind an arrow: the parser loses the operator and takes the rest for a name in Base.
bool loses_operator(TSNode name);

// The name in T::*p, a pointer to a member: p. No node where `d` is none.
TSNode member_pointer(TSNode d);

// `bytes`: the extent of each of out.defs.
void cpp_definitions(TSNode root, std::string_view src, const Instead& instead, FileFacts& out, std::vector<ByteSpan>& bytes);

// The macros in the declarations of C and C++ become blanks: to the parser LIB_API of "LIB_API int f(void)" is the type and of "class LIB_API
// Ring { ... }" the name (T-0012). Every place stays where it was.
void blank_declaration_macros(std::string& code, Instead& instead);

// An #if whose branches do not close the braces they open, from its first line to its #endif.
using Conditional = ByteSpan;
// A piece of a text: a definition, or whatever stands between two of them, with the beginnings of the namespaces around it.
struct Piece {
  std::vector<ByteSpan> spaces;
  ByteSpan code;
  std::size_t open = 0;  // so many of the namespaces are open behind it
};
struct Way {
  std::string text;
  std::size_t end = 0;  // of the code: behind it stand a line end and "}" enough for the namespaces of any piece
  std::vector<Piece> pieces;
  bool spare = false;  // the parser finds its way through the code as it is written, or nearly: this one is for where it does not
  bool even = false;   // every #if closes what it opens: as it is written the code has the same definitions, if the parser follows it
};
// The code as the preprocessor hands it on, with one branch of each such #if: to the parser "#ifdef A\n if (a) {\n#else\n if (b) {\n#endif" opens
// two braces, and the function around it has no end. Of two #ifs with the same condition the same branch is kept. The first text is the whole
// code, the others have the branches it left out with the definitions around them, blanks elsewhere; every place stays where it was. Where no
// setting closes the braces of a definition, those without another one are left out. Empty where every branch closes what it opens.
std::vector<Way> ways_through(std::string_view code, std::vector<Conditional>& open);
// The facts of one text, the extent of each of its definitions, and the lines the parser did not follow.
struct Parsed {
  FileFacts facts;
  std::vector<ByteSpan> bytes;
  std::vector<std::pair<int, int>> broken;
  std::size_t text = 0;  // it is this one of them, or a piece of it
  std::pair<int, int> lines{};  // of a piece
};
// What the texts hold, each thing once. `code` is what was read.
FileFacts joined(std::vector<Parsed> ways, const std::vector<Conditional>& open, std::string_view code);

// A definition a tag query found: its node (with an export around it), its name with its owner, its kind.
struct TagDef {
  TSNode node{};
  std::string own;    // its name
  std::string owner;  // the class, interface, impl or trait it stands in
  std::string kind;   // as in SymbolFact
};
void tag_definitions(TSNode root, std::string_view src, std::string_view lang, std::vector<TagDef> found, FileFacts& out);

// The symbols of `out` tell where the definitions start.
void lexical_definitions(const project::Language& lang, std::string_view text, std::string_view file, FileFacts& out);

// mask_code with its strings in other hands: `inside` is given a quote that opens one, leaves in the text what it wants and
// says where to go on.
using InsideString = std::function<std::size_t(std::size_t quote, std::string& text)>;
std::string masked(const project::Language& lang, std::string_view text, bool strings, const InsideString& inside);
bool runs_on(const project::Language& lang, char quote);  // over the end of the line

// The end of the regular expression of JavaScript that begins with the "/" at `i`, whose quotes open no string; `i` when it divides or closes a
// tag. `before`: the code up to it without its comments, as far as it is known.
std::size_t regex_end(const project::Language& lang, std::string_view text, std::size_t i, std::string_view before);

}  // namespace kk::analysis
