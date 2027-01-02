#pragma once
// The nodes of the shop (docs/adr/0096): ready blocks with their formulas, their code in several languages and its tests. A node is a
// folder of text: node.ksl and a folder for each variant of its code that is laid out like the folder of a block of its language. A
// variant (docs/adr/0103) is a language, "python", or a language and what the code stands on there, "python.sqlite".
#include <cstddef>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/project/config.hpp"
#include "kk/project/model.hpp"
#include "kk/project/words.hpp"

namespace kk::shop {

std::string language_of(std::string_view variant);  // "python"
std::string base_of(std::string_view variant);      // "sqlite"; "" = its own code

// What variants of a node stand on in the place of its own code.
struct Base {
  std::string id;        // "sqlite"
  std::string name;      // "SQLite"
  std::string text, ru;  // what that means for this node, in English and in Russian
};

// What a check with small wrong changes of the code found (`karkas shop verify`).
struct Checked {
  std::string variant;
  std::string code;                   // Node::hash of the files it was measured on
  double all = -1;                    // the share of the changes a test of the node noticed
  std::map<std::string, double> kill;  // "G1" -> the share its own tests noticed
};

// One of several ways a node does its work, chosen while the program runs (docs/adr/0104): "smooth" of a camera.
struct Mode {
  std::string id;
  std::string text, ru;  // what it does, in English and in Russian
};

// A library from outside a variant in C++ is linked with, as CMake names it: find_package(SDL3), SDL3::SDL3.
struct Link {
  std::string package;
  std::vector<std::string> targets;
  bool operator==(const Link&) const = default;
};

// The passport of a library from outside (docs/adr/0125): "install python.argon2 argon2-cffi 25.1.0 MIT import=argon2".
struct Lib {
  std::string variant, name, version, licence;
  std::string import;  // the module the code names, when that is another word
  std::string from;    // a finished project of the internet: "https://github.com/owner/repo"
  bool operator==(const Lib&) const = default;
};

// What a licence asks of the program that uses the library: nothing but its name, that changes of the library are given away, that the whole
// program is.
enum class Sharing { Free, Files, Whole, Unknown };
Sharing sharing(std::string_view licence);  // "Apache 2", "GPLv3", "MIT OR GPL-2.0-only" (Free: whoever takes it chooses)
bool copyleft(std::string_view licence);    // Files or Whole

// What a node does beside computing: "net", "files", "process" or "env", and why.
struct Right {
  std::string kind;
  std::string why, ru;
};

// What a node does not do: "draws nothing".
struct Limit {
  std::string text, ru;
};

// A type several blocks speak, with its meaning written down: which way y goes, what the unit is (docs/adr/0114, templates/shop/types.ksl).
struct CommonType {
  std::string id;                            // "point_down"
  std::string means, ru;                     // in English and in Russian
  std::map<std::string, std::string> forms;  // "python" -> "(x, y)"
};

// What a function of a node takes or gives in a common type: "in update.player point_down", "out update point_down".
struct Spoken {
  std::string function;
  std::string parameter;  // "" = what it gives back
  std::string type;
};

// A function of a node that makes one common type of another.
struct Turn {
  std::string from, to, function;
  std::string loses;  // "" = nothing
};

struct Node {
  std::string id;
  std::string author;                 // "ivan"; "" = Karkas
  std::string folder;                 // the folder of nodes it lies in
  bool online = false;                // the library in the internet brought it (docs/adr/0105)
  std::string card;                   // the text of its node.ksl
  int version = 1;
  std::string group;                  // "web", "data", "kit"
  std::string purpose, ru;            // what it is for, in English and in Russian
  std::map<int, std::string> gives_ru;  // 1 -> its first guarantee in Russian; the English text is the `inv` line of the block
  std::vector<std::string> find;      // words people look for it by
  std::vector<std::string> takes;     // nodes it works with
  std::map<std::string, int> takes_version;  // "sessions" -> the oldest version it works with; not there: any
  std::map<std::string, std::vector<Link>> links;  // "cpp" -> what the build of a project links it with
  std::vector<Mode> modes;
  std::vector<Right> rights;          // none: it only computes
  std::vector<Limit> limits;
  std::vector<Spoken> speaks;
  std::vector<Turn> turns;
  std::vector<Base> bases;
  std::map<std::string, std::string> writers;  // "python.redis" -> "ann", who wrote it: somebody else than the author of the node
  std::map<std::string, std::vector<std::string>> install;  // "python.argon2" -> what has to be there for it, a line each as the card has it
  std::vector<Lib> libs;                                     // those of them that are libraries
  std::optional<project::Block> block;  // nothing: a kit, it only takes others
  std::vector<Checked> checked;
  std::map<std::string, std::string> files;  // "python/cache.py" -> its text

  [[nodiscard]] std::string full_name() const;  // "ivan/camera_2d"; "cache" of Karkas
  [[nodiscard]] std::string about(bool russian) const;  // its description, about.md or about.ru.md; "" = there is none
  // The program that shows how the node is used, from the folder <variant>/example: "main.py". It never gets into a project.
  [[nodiscard]] std::map<std::string, std::string> example(std::string_view variant) const;
  [[nodiscard]] std::vector<std::string> examples() const;   // the variants it has one of, of a kit its languages
  [[nodiscard]] std::vector<std::string> languages() const;  // it has code in, by name; a kit has none
  [[nodiscard]] std::vector<std::string> variants() const;   // by language, its own code first
  [[nodiscard]] const Base* stands_on(std::string_view base) const;
  // The files of one variant, from the folder of the block: "api/cache.hpp". The tests of the language hold for each variant of it; one
  // that needs another test of that name brings its own.
  [[nodiscard]] std::map<std::string, std::string> files_of(std::string_view variant) const;
  [[nodiscard]] std::string hash(std::string_view variant) const;  // of these files
  // The small wrong changes the tests of a guarantee noticed, and those any test of the node did. -1: not measured, or the files are
  // others now.
  [[nodiscard]] double kill(std::string_view variant, int guarantee) const;
  [[nodiscard]] double noticed(std::string_view variant) const;

 private:
  [[nodiscard]] std::vector<std::string> folders() const;  // of its code and its examples
  [[nodiscard]] const Checked* measured(std::string_view variant) const;
};

// A version of a block nobody shall take any more.
struct Withdrawn {
  std::string id;
  int version = 0;
  std::string why;
  bool operator==(const Withdrawn&) const = default;
};

struct Catalogue {
  std::vector<Node> nodes;  // by name
  project::Words words;     // of their formulas
  std::vector<std::string> problems;  // nodes that could not be read, folders that are not there
  std::vector<Withdrawn> withdrawn;
  std::vector<CommonType> types;  // in the order of their file
  [[nodiscard]] const Node* find(std::string_view id) const;
  [[nodiscard]] const CommonType* type(std::string_view id) const;
};

// What Karkas itself knows: the words formulas are made of and the common types. No node comes with the program (docs/adr/0116).
Catalogue dictionary();
// Every folder in `folder` with a node.ksl is a node, words.ksl beside them has their words. A node with the name of an older one
// takes its place.
void add_folder(Catalogue& c, const std::filesystem::path& folder);
// A node out of its files, node.ksl among them; `where` names them in an error.
Result<Node> read_node(const std::string& id, std::map<std::string, std::string> files, const std::string& where);

// Where the blocks from the internet lie on this computer (docs/adr/0105): the folder blocks with the nodes, library.json with what is known of
// them. KARKAS_LIBRARY names another place; it need not be there.
std::filesystem::path library_store();
// The blocks that lie there. One takes the place of a node with the same name when its version is newer; withdrawn versions go.
void add_library(Catalogue& c, const std::filesystem::path& store);

// The folder of the blocks a person made, for every project of theirs: where one is packed when no other folder is named, and from where it
// is handed in to the library of all (docs/adr/0113). It lies beside the blocks from the internet.
std::filesystem::path own_blocks();

// The nodes from the internet, as they lie on this computer, one's own and those of [shop] folders; without `cfg` it is read.
Catalogue open_shop(const std::filesystem::path& root, const project::Config& cfg);
Catalogue open_shop(const std::filesystem::path& root);

// How what one function gives becomes what another one takes (docs/adr/0114): through functions of nodes, none when it is the same type.
struct Way {
  struct Step {
    const Node* node = nullptr;
    const Turn* turn = nullptr;
  };
  std::string from, to;
  std::vector<Step> steps;
};
// Between two common types, or places that speak one: "camera_2d.update" is what it gives, "camera_2d.update.player" what it takes. The way
// that loses nothing first, then the shortest. `language`: only nodes with code in it.
Result<Way> way(const Catalogue& c, const std::string& from, const std::string& to, const std::string& language = {});

// An import of the code, its tests and its example that nobody brings: not the language, not the node, nothing it takes, no line of its card.
struct Import {
  std::string file;  // "api/pager.py"
  int line = 0;
  std::string module;  // "yaml"
};
std::vector<Import> hidden_imports(const Node& n, std::string_view variant);  // Python, JavaScript, TypeScript and C++; none is known of others
std::string needs_of(const Node& n, std::string_view variant);  // for people: "argon2-cffi 25.1.0 (MIT), Node 22.13+"; "" = nothing
// What the licences of its libraries ask of whoever takes this code: "licence GPL-3.0 of qpdf: your program has to be given away under it too".
std::string licence_note(const Node& n, std::string_view variant);  // "" = nothing but their names
// It has code, as all it brings has, that asks nothing: only such is offered to somebody who has not named the node.
bool offered(const Catalogue& c, const Node& n, std::string_view language = {}, std::string_view base = {});

// What is missing before a node can be believed: a word nobody explains, a guarantee without a case, a case a variant lacks.
std::vector<std::string> check_node(const Catalogue& c, const Node& n);
// "cache.G1 a value that was put comes back" as a test of this language is named; Python: "test_cache_G1_a_value_that_was_put_comes_back".
std::string case_name(std::string_view language, const project::Proof& p);

// The blocks that come with a node, itself last: what it takes and what that takes, each once. Kits are no blocks and left out.
std::vector<const Node*> with_taken(const Catalogue& c, const Node& n);
// The blocks that work with this one, those that do it through others too: a new version of it has to suit them.
std::vector<const Node*> takers(const Catalogue& c, std::string_view id);
// The node of this name, or an error that says which one was likely meant.
Result<const Node*> node_named(const Catalogue& c, const std::string& id);
// By words of any language, the best first: names, synonyms, what the node is for and what it guarantees.
std::vector<const Node*> find_words(const Catalogue& c, std::string_view words);
struct Found {
  const Node* node = nullptr;
  double score = 0;  // beside that of another node for the same words
};
std::vector<Found> score_words(const Catalogue& c, std::string_view words);
// A text cut into its words once, to be compared with many others: in small letters, without the marks between them.
using Speech = std::vector<std::u32string>;
Speech speech(std::string_view text);
Speech gist(std::string_view text);  // without the words every sentence has: "a", "is", "не"
// Two words of a speech; another form of a word is that word: "entry" and "entries", "срок" and "срока".
bool same_word(std::u32string_view a, std::u32string_view b);
// How much of what somebody asked for, its gist, a text says.
struct Said {
  double share = 0;       // of its words, 0 to 1
  std::size_t words = 0;  // it has
  std::size_t found = 0;  // of them
};
Said said_in(const Speech& gist, const Speech& text);

}  // namespace kk::shop
