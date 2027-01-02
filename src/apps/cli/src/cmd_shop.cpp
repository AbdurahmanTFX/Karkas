// karkas shop (docs/adr/0096): ready blocks with tested code, chosen by words or by what they guarantee. What is taken is a change of the
// schema that waits for its approval like any other.
#include <fmt/format.h>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <nlohmann/json.hpp>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include "app.hpp"
#include "kk/agents/advice.hpp"
#include "kk/agents/engine.hpp"
#include "kk/analysis/unused.hpp"
#include "kk/base/cancel.hpp"
#include "kk/base/computer.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/process.hpp"
#include "kk/base/seal.hpp"
#include "kk/base/text.hpp"
#include "kk/models/http.hpp"
#include "kk/project/config.hpp"
#include "kk/project/project_files.hpp"
#include "kk/project/schema.hpp"
#include "kk/shop/account.hpp"
#include "kk/shop/catalogue.hpp"
#include "kk/shop/lattice.hpp"
#include "kk/shop/online.hpp"
#include "kk/shop/packing.hpp"
#include "kk/shop/proving.hpp"
#include "kk/shop/rules.hpp"
#include "kk/shop/telling.hpp"
#include "kk/shop/variants.hpp"

namespace kk::cli {

namespace {

// The project where there is one, for its [shop] folders; the shop can be read without any.
fs::path root_or_here(const App& app) {
  if (!app.project_opt.empty()) return base::normalize(app.project_opt);
  const auto root = project::find_project_root(fs::current_path());
  return root ? *root : fs::current_path();
}

shop::Catalogue catalogue(const fs::path& root, const std::vector<std::string>& folders) {
  auto c = shop::open_shop(root);
  for (const auto& f : folders) shop::add_folder(c, fs::absolute(f).lexically_normal());
  for (const auto& p : c.problems) std::cerr << "· " << p << "\n";
  return c;
}

// For whoever looks for a block or takes one: with what is new in the internet (docs/adr/0118).
shop::Catalogue fresh_catalogue(const fs::path& root, const std::vector<std::string>& folders) {
  say_fresh_library(root);
  return catalogue(root, folders);
}

const shop::Node& node_or_die(const shop::Catalogue& c, const std::string& id) {
  const auto n = shop::node_named(c, id);
  if (!n) die(n.error().message);
  return **n;
}

std::string common_text(const shop::Catalogue& c, const std::vector<std::string>& nodes) {
  if (!nodes.empty()) {
    for (const auto& id : nodes) (void)node_or_die(c, id);
    return shop::to_text(shop::common(c, nodes));
  }
  std::string out;
  for (const auto& f : shop::families(c)) out += shop::to_text(f);
  return out.empty() ? "no two nodes guarantee the same\n" : out;
}

// A project for one node, gone when it was measured.
struct Workshop {
  fs::path dir = fs::temp_directory_path() / fmt::format("karkas-shop-{}", std::chrono::steady_clock::now().time_since_epoch().count());
  Workshop() = default;
  Workshop(const Workshop&) = delete;
  Workshop& operator=(const Workshop&) = delete;
  ~Workshop() {
    std::error_code ec;
    fs::remove_all(dir, ec);
  }
};

struct Verify {
  std::vector<std::string> nodes, languages, bases;
  int most = 20;
  bool write = false;
  bool takers = true;
};

// The blocks that work with a new version pass their tests beside it (docs/adr/0125).
VoidResult holds(const shop::Catalogue& c, const shop::Node& n, const std::vector<std::string>& languages = {}) {
  if (!n.block) {  // nobody takes a kit, but what it shows has to run
    for (const auto& language : n.examples()) {
      const Workshop at;
      const auto v = shop::verify(c, n, language, at.dir);
      if (!v) return std::unexpected(v.error());
      if (!v->problems.empty()) return fail("shop", shop::to_text(*v));
    }
    return {};
  }
  const auto takers = shop::takers(c, n.id);
  if (takers.empty()) return {};
  std::vector<std::string> names;
  for (const auto* t : takers) names.push_back(t->id);
  std::cerr << fmt::format("· the tests of what works with {}: {}\n", n.id, base::join(names, ", "));
  const Workshop at;
  const auto broken = shop::verify_takers(c, n, at.dir, languages);
  if (!broken) return std::unexpected(broken.error());
  if (broken->empty()) return {};
  const bool tried = std::ranges::any_of(*broken, [](const std::string& b) { return !base::contains(b.substr(0, b.find('\n')), ": not tried with "); });
  return fail("shop", fmt::format("{} {} {}:\n{}", n.id, n.version, tried ? "breaks what works with it, repair it or give it another name" : "was not tried beside all that works with it, install what is missing and do it again",
                                  base::join(*broken, "\n")));
}

int verify(const shop::Catalogue& c, const Verify& o) {
  std::vector<std::pair<const shop::Node*, std::string>> todo;
  const auto wanted = [](const std::vector<std::string>& of, const std::string& x) { return of.empty() || std::ranges::find(of, x) != of.end(); };
  const auto add = [&](const shop::Node& n, bool named) {
    if (!n.block && !named) return;  // a kit has nothing to be measured, its example can be run
    for (const auto& v : n.block ? n.variants() : n.examples()) {
      if (wanted(o.languages, shop::language_of(v)) && wanted(o.bases, shop::base_of(v)) && (named || n.noticed(v) < 0)) todo.emplace_back(&n, v);
    }
  };
  for (const auto& id : o.nodes) {
    const auto& n = node_or_die(c, id);
    const auto before = todo.size();
    add(n, true);
    if (todo.size() > before) continue;
    if (!n.block) die(fmt::format("{} is a kit without an example{}, it has no code of its own: verify {}", id, o.languages.empty() ? "" : " in " + base::join(o.languages, ", "), base::join(n.takes, ", ")));
    die(fmt::format("{} has no code{}{}", id, o.languages.empty() ? "" : " in " + base::join(o.languages, ", "), o.bases.empty() ? "" : " on " + base::join(o.bases, ", ")));
  }
  if (o.nodes.empty()) std::ranges::for_each(c.nodes, [&](const auto& n) { add(n, false); });
  if (todo.empty()) std::cout << "every node was measured as it is now\n";
  int weak = 0;
  for (const auto& [n, variant] : todo) {
    const Workshop at;
    const auto v = shop::verify(c, *n, variant, at.dir, {.most = o.most, .on_step = [](std::string_view step) { std::cerr << "· " << step << "\n"; }});
    if (!v) {
      std::cerr << "karkas: " << v.error().message << "\n";
      return v.error().code == "cancelled" ? 130 : 1;
    }
    std::cout << shop::to_text(*v) << std::flush;
    if (!v->problems.empty()) ++weak;
    if (!o.write || !n->block) continue;
    if (const auto kept = shop::keep(*n, *v); !kept) {
      std::cerr << "karkas: " << kept.error().message << "\n";
      return 1;
    }
  }
  std::set<const shop::Node*> asked;
  for (const auto& [n, _] : todo) {
    if (!o.takers || !asked.insert(n).second) continue;
    if (const auto h = holds(c, *n, o.languages); !h) {
      if (h.error().code == "cancelled") return 130;
      std::cout << h.error().message << "\n" << std::flush;
      ++weak;
    }
  }
  return weak > 0 ? 1 : 0;
}

int check(const shop::Catalogue& c, const std::vector<std::string>& ids) {
  bool whole = true;
  for (const auto& id : ids) {
    const auto lacks = shop::lacking(c, node_or_die(c, id));
    whole &= lacks.empty();
    std::cout << id << (lacks.empty() ? ": nothing is lacking, a person may look at it\n" : " lacks:\n");
    for (const auto& l : lacks) std::cout << "  " << l << "\n";
  }
  return whole ? 0 : 1;
}

std::string secret_of(const fs::path& file) {
  const auto text = base::read_file(file);
  if (!text) die(text.error().message);
  return std::string(base::trim(*text));
}

// The key of a library lies in a file only its owner reads; what is printed is the half everybody may know.
int key(const fs::path& file) {
  if (std::error_code none; !fs::exists(file, none)) {
    fs::create_directories(file.parent_path(), none);
    // Closed to others before the key is in it.
    if (!base::create_exclusive(file)) die(fmt::format("{} cannot be written", file.string()));
    std::error_code ec;
    fs::permissions(file, fs::perms::owner_read | fs::perms::owner_write, ec);
    if (ec) die(fmt::format("{}: {}", file.string(), ec.message()));
    if (const auto w = base::append_file(file, base::new_secret() + "\n"); !w) die(w.error().message);
    std::cout << "a new key, keep a copy of it in another place: without it the library cannot be continued, whoever has it can sign\n";
  }
  const auto open = base::public_key(secret_of(file));
  if (!open) die(open.error().message);
  std::cout << "public key: " << *open << "\n";
  return 0;
}

struct Publish {
  std::vector<std::string> nodes, withdraw;
  std::string site, key, why;
  int after = 0;
};

// Only the words of Karkas and what was named: words and nodes of the project around are nobody's business.
shop::Catalogue catalogue_of(const std::vector<std::string>& folders) {
  auto c = shop::dictionary();
  for (const auto& f : folders) shop::add_folder(c, fs::absolute(f).lexically_normal());
  for (const auto& x : c.problems) std::cerr << "· " << x << "\n";
  return c;
}

std::string today() {
  const auto now = base::utc_tm(std::chrono::system_clock::to_time_t(std::chrono::system_clock::now()));
  return fmt::format("{:04}-{:02}-{:02}", now.tm_year + 1900, now.tm_mon + 1, now.tm_mday);
}

std::vector<shop::Withdrawn> versions_of(const std::vector<std::string>& names, const std::string& why) {
  std::vector<shop::Withdrawn> out;
  for (const auto& w : names) {
    const auto at = w.find('@');
    int version = 0;
    if (at != std::string::npos) std::from_chars(w.data() + at + 1, w.data() + w.size(), version);
    if (version == 0) die(fmt::format("--withdraw names a block and its version: {}@1", w.substr(0, at)));
    out.push_back({w.substr(0, at), version, why});
  }
  return out;
}

int publish(const Publish& p, const std::vector<std::string>& folders) {
  const auto c = catalogue_of(folders);
  const shop::PublishOptions o{.site = p.site, .nodes = p.nodes, .withdraw = versions_of(p.withdraw, p.why), .secret = secret_of(p.key), .date = today(), .after = p.after,
                               .holds = [](const shop::Catalogue& library, const shop::Node& n) { return holds(library, n); }};
  const auto done = shop::publish(c, o);
  if (!done) die(done.error().message);
  for (const auto& b : done->blocks) std::cout << b << " published\n";
  for (const auto& w : o.withdraw) std::cout << w.id << " " << w.version << " withdrawn\n";
  std::cout << (done->changed ? fmt::format("catalogue {} in {}: put this folder behind the address\n", done->serial, p.site) : "nothing new\n");
  return 0;
}

// A block of one's own as the file the page of the library takes.
// A block somebody else published goes back to the library with a variant of its code more, and with nothing else (docs/adr/0135).
void only_adds(const shop::Catalogue& library, const shop::Node& n, const std::string& who) {
  const auto* before = library.find(n.id);
  if (before == nullptr || who.empty() || n.author == who || before->author != n.author) return;
  const auto a = shop::added(*before, n, who);
  if (!a.touched.empty()) die(fmt::format("{} is by {}: you may add a variant of its code to it, not change {}", n.id, n.author, base::join(a.touched, ", ")));
  if (a.variants.empty()) die(fmt::format("{} is by {}, and nothing of yours is in it: karkas shop variant {} <language>[.<base>]", n.id, n.author, n.id));
  if (n.version != before->version + 1) die(fmt::format("the library has version {} of {}, the next one is {}, not {}", before->version, n.id, before->version + 1, n.version));
}

int begin_variant(const fs::path& root, const std::string& id, const std::string& variant, std::string who, const std::string& to) {
  if (who.empty()) {
    if (const auto a = shop::load_account()) who = a->author;
  }
  if (who.empty()) die("who writes it? Choose your name as an author (karkas library login, karkas library author <name>), or say it: --by <name>");
  auto library = shop::dictionary();
  shop::add_library(library, shop::library_store());  // what everybody has, not a copy of one's own
  const auto c = library.find(id) != nullptr ? library : catalogue(root, {});
  const auto b = shop::begin_variant(node_or_die(c, id), variant, who, to.empty() ? shop::own_blocks() : fs::absolute(to).lexically_normal());
  if (!b) die(b.error().message);
  std::cout << fmt::format("{}: version {} of {} with the variant {}{}\n", b->folder.string(), b->version, id, variant, b->there ? ", what lay there is as it was" : "");
  for (const auto& f : b->files) std::cout << "  " << f << "\n";
  if (!b->write.empty()) std::cout << "left to you; the other files of the block and the other lines of its card stay as they are:\n";
  for (const auto& w : b->write) std::cout << "  " << w << "\n";
  const auto base = shop::base_of(variant);
  const auto in = to.empty() ? std::string() : fmt::format(" --folder {}", to);
  std::cout << fmt::format("then: karkas shop{} verify {} --lang {}{} --write\n      karkas shop{} send {} --mine\n", in, id, shop::language_of(variant), base.empty() ? "" : " --base " + base, in, id);
  return 0;
}

int bundle(const fs::path& root, const std::vector<std::string>& folders, const std::string& id, const std::string& to) {
  const auto c = catalogue(root, folders);
  auto library = shop::dictionary();
  shop::add_library(library, shop::library_store());
  const auto text = shop::bundle(library, node_or_die(c, id));
  if (!text) die(text.error().message);
  const auto& n = node_or_die(c, id);
  if (const auto a = shop::load_account()) only_adds(library, n, a->author);
  const fs::path file = to.empty() ? fmt::format("{}-{}.zip", id, n.version) : to;
  if (const auto w = base::write_file(file, *text); !w) die(w.error().message);
  std::cout << file.string() << ": hand it in on the page of the library, a moderator reads it before anybody else gets it\n";
  return 0;
}

struct Release {
  std::vector<std::string> nodes, withdraw, yes;
  std::string key, why, address;
  bool look = false, json = false;
};

// Where the owner's key lies when nothing else is said; the window looks there too.
fs::path own_key() { return base::config_home() / "karkas" / "library-signing.key"; }

// A text of somebody else for the terminal: nothing in it moves the cursor or hides a line.
std::string harmless(std::string text) {
  std::ranges::replace_if(text, [](unsigned char ch) { return ch < 0x20 || ch == 0x7f; }, ' ');
  return text;
}

// Measures a node of `nodes`, a folder in `work`, with its code apart from this computer: no network, nothing of the person's folders. Its
// exit code; nothing: there is no way to run it apart here.
std::optional<int> tried_apart(const std::string& id, const fs::path& nodes, const fs::path& work, bool quiet = false) {
  const auto self = base::self_executable();
  const auto argv = shop::apart({self.string(), "shop", "--folder", nodes.string(), "verify", id}, work, {self, shop::library_store()});
  if (!argv) return std::nullopt;
  const auto r = base::run({.argv = *argv, .cwd = work, .timeout = std::chrono::minutes(60), .clean_env = false, .on_output = [quiet](std::string_view piece) {
    for (const auto& line : base::split(piece, '\n', true)) {
      if (!base::trim(line).empty() && !quiet) std::cout << "  " << harmless(line) << "\n" << std::flush;
    }
  }});
  if (!r) die(r.error().message);
  if (r->timed_out && !quiet) std::cout << "  it did not end in an hour\n";
  return r->exit_code;
}
constexpr std::string_view kNotApart = "this computer cannot run its tests apart (bubblewrap, `bwrap`, is not there; Linux only)";

// A block somebody handed in, as a file, before anybody reads it: what it lacks, and whether its tests hold.
int try_out(const fs::path& file, bool here) {
  const auto text = base::read_file(file);
  if (!text) die(text.error().message);
  const Workshop at;
  const auto nodes = at.dir / "nodes";
  const auto id = shop::unpack(*text, nodes);
  if (!id) die(id.error().message);
  auto c = shop::dictionary();
  shop::add_library(c, shop::library_store());
  shop::add_folder(c, nodes);
  for (const auto& p : c.problems) std::cout << harmless(p) << "\n";
  const auto& n = node_or_die(c, *id);
  std::cout << fmt::format("{} {}: {}\n", n.full_name(), n.version, harmless(n.purpose));
  const auto lacks = shop::lacking(c, n);
  for (const auto& l : lacks) std::cout << "  lacks: " << harmless(l) << "\n";
  const auto code = here ? std::optional(verify(c, {.nodes = {*id}, .languages = {}, .bases = {}})) : tried_apart(*id, nodes, at.dir);
  if (!code) die(std::string(kNotApart));
  return lacks.empty() && *code == 0 ? 0 : 1;
}

// What the moderator sees of a block before it is signed, and the answer.
// Who else than its author worked on it, and on what: the writers its card names for what is not as it was.
void by_others(const shop::Asked& a, shop::Waiting::Block& b) {
  if (a.before == nullptr) return;
  std::set<std::string> writers;
  for (const auto& [_, writer] : a.node.writers) writers.insert(writer);
  for (const auto& w : writers) {
    auto one = shop::added(*a.before, a.node, w);
    if (one.variants.empty() || w == a.node.author) continue;
    b.by = w;
    b.adds = std::move(one.variants);
    b.touched = std::move(one.touched);
    return;
  }
}

bool agree(const shop::Asked& a) {
  const auto& [n, before, code, _] = a;
  std::cout << fmt::format("\n{} {}: {}\n", n.full_name(), n.version, harmless(n.purpose));
  std::cout << (before == nullptr ? std::string("  a new block\n") : fmt::format("  after version {}\n", before->version));
  shop::Waiting::Block by;
  by_others(a, by);
  if (!by.by.empty()) std::cout << fmt::format("  {} adds {}, {}\n", by.by, harmless(base::join(by.adds, ", ")), by.touched.empty() ? "nothing else is changed" : "AND CHANGED BESIDES: " + harmless(base::join(by.touched, ", ")));
  for (const auto& r : n.rights) std::cout << fmt::format("  right: {} ({})\n", r.kind, harmless(r.why));
  for (const auto& [path, text] : n.files) {
    const auto lines = std::ranges::count(text, '\n');
    const auto* what = "";
    if (before != nullptr) {
      const auto old = before->files.find(path);
      what = old == before->files.end() ? ", new" : old->second != text ? ", changed" : ", as before";
    }
    std::cout << fmt::format("  {} ({} lines{})\n", path, lines, what);
  }
  if (before != nullptr) {
    for (const auto& [path, text] : before->files) {
      if (!n.files.contains(path)) std::cout << fmt::format("  {} (gone)\n", path);
    }
  }
  std::cout << "  its tests, apart from this computer:\n";
  const auto tried = n.block ? tried_apart(n.id, code.parent_path(), code.parent_path().parent_path()) : std::optional(0);
  std::cout << fmt::format("  {}\n", !tried ? kNotApart : *tried == 0 ? "they hold" : "THEY DO NOT HOLD, see above");
  std::cout << fmt::format("  the code: {}\nSign it? Everybody can take it then. [y/N] ", code.string()) << std::flush;
  std::string said;
  std::getline(std::cin, said);
  return said == "y" || said == "yes" || said == "д" || said == "да";
}

// The same for the window: tried, told, not signed.
shop::Waiting::Block told(const shop::Asked& a) {
  std::cerr << "· " << a.node.full_name() << "\n" << std::flush;
  shop::Waiting::Block b{.name = a.node.full_name(), .version = a.node.version, .before = a.before == nullptr ? 0 : a.before->version, .sha256 = a.sha256, .purpose = a.node.purpose, .ru = a.node.ru, .rights = {},
                         .files = static_cast<int>(a.node.files.size()), .changed = 0, .tests = "hold", .by = {}, .adds = {}, .touched = {}};
  for (const auto& r : a.node.rights) b.rights.push_back(r.kind);
  by_others(a, b);
  if (a.before != nullptr) {
    b.changed = static_cast<int>(std::ranges::count_if(a.node.files, [&](const auto& f) { const auto old = a.before->files.find(f.first); return old == a.before->files.end() || old->second != f.second; }) +
                                 std::ranges::count_if(a.before->files, [&](const auto& f) { return !a.node.files.contains(f.first); }));
  }
  if (!a.node.block) return b;
  const auto tried = tried_apart(a.node.id, a.code.parent_path(), a.code.parent_path().parent_path(), true);
  b.tests = !tried ? "apart" : *tried == 0 ? "hold" : "fail";
  return b;
}

int release(const fs::path& root, const Release& p, const std::vector<std::string>& folders) {
  auto address = p.address;
  if (address.empty()) {
    const auto cfg = project::load_config(root);
    if (!cfg) die(cfg.error().str());
    address = cfg->shop.library;
  }
  const auto http = models::web_transport();
  const auto post = [&](const std::string& url, const std::string& body) -> Result<std::string> {
    models::HttpRequest req;
    req.url = url;
    req.headers = {{"content-type", "application/json"}};
    req.body = body;
    req.timeout_s = 60;
    auto r = http->post(req);
    if (!r) return std::unexpected(r.error());
    if (r->status == 200) return std::move(r->body);
    const auto why = base::json_str(nlohmann::json::parse(r->body, nullptr, false), "error");
    return fail("http", fmt::format("it answers with {}{}", r->status, why.empty() ? "" : ": " + why));
  };
  shop::Waiting waits;
  const auto said = [&](const shop::Asked& a) {
    if (p.look) {
      waits.blocks.push_back(told(a));
      return false;
    }
    if (!p.yes.empty()) return std::ranges::find(p.yes, a.sha256) != p.yes.end();
    return !p.json && agree(a);
  };
  const auto done = shop::release(catalogue_of(folders), [&](const std::string& url, std::size_t most) { return models::fetch_text(*http, url, most); }, post,
                                  {.address = address, .secret = secret_of(p.key.empty() ? own_key() : fs::path(p.key)), .date = today(), .store = shop::library_store(), .nodes = p.nodes, .withdraw = versions_of(p.withdraw, p.why), .agree = said,
                                   .holds = [](const shop::Catalogue& library, const shop::Node& n) { return holds(library, n); }});
  if (!done) die(done.error().message);
  if (p.look) {
    for (const auto& l : done->left) {
      if (std::ranges::none_of(waits.blocks, [&](const auto& b) { return l.starts_with(fmt::format("{} {}: ", b.name, b.version)); })) waits.left.push_back(l);
    }
  }
  if (p.json) {
    if (!p.look) waits.left = done->left, waits.done = done->blocks;
    std::cout << shop::waiting_json(waits) << "\n";
    return 0;
  }
  if (p.look) {
    for (const auto& b : waits.blocks) std::cout << fmt::format("{} {}: {}\n  its tests: {}\n  sign it: karkas shop release --yes {}\n", b.name, b.version, harmless(b.purpose), b.tests == "hold" ? "they hold" : b.tests == "fail" ? "THEY DO NOT HOLD" : kNotApart, b.sha256);
    for (const auto& l : waits.left) std::cout << "cannot be signed: " << l << "\n";
    if (waits.blocks.empty() && waits.left.empty()) std::cout << "nothing waits for a signature\n";
    return 0;
  }
  std::cout << "\n";
  for (const auto& b : done->blocks) std::cout << b << " signed\n";
  for (const auto& l : done->left) std::cout << "not signed: " << l << "\n";
  std::cout << (done->blocks.empty() && p.withdraw.empty() ? "nothing new in the library\n" : fmt::format("the library has catalogue {}, everybody gets it with `karkas library update`\n", done->serial));
  return 0;
}

int update(const fs::path& root, bool as_json) {
  const auto cfg = project::load_config(root);
  if (!cfg) die(cfg.error().str());
  if (cfg->shop.library.empty()) die("the library in the internet is switched off: [shop] library of karkas.toml is empty");
  const auto http = models::web_transport();
  const auto done = shop::update([&](const std::string& url, std::size_t most) { return models::fetch_text(*http, url, most); }, shop::library_store(),
                                 {.address = cfg->shop.library, .keys = shop::library_keys(), .at_once = 8});
  if (!done) die(done.error().message);
  if (as_json) {
    std::cout << shop::to_json(*done) << "\n";
    return 0;
  }
  std::cout << shop::to_text(*done);
  if (const auto s = project::load_schema(root)) {
    for (const auto& line : shop::news(s->blocks, shop::open_shop(root, *cfg))) std::cout << shop::to_text(line) << "\n";
  }
  return done->problems.empty() ? 0 : 1;
}

// ---- the account at the library (docs/adr/0110)

std::string library_of(const fs::path& root) {
  const auto cfg = project::load_config(root);
  if (!cfg) die(cfg.error().str());
  if (cfg->shop.library.empty()) die("the library in the internet is switched off: [shop] library of karkas.toml is empty");
  return cfg->shop.library;
}

Result<shop::Reply> call_library(const std::string& url, const std::string& body, const std::string& key) {
  static const auto http = models::web_transport();
  models::HttpRequest req;
  req.url = url;
  if (!key.empty()) req.headers.emplace_back("authorization", "Bearer " + key);
  if (!body.empty()) req.headers.emplace_back("content-type", body.starts_with("PK\x03\x04") ? "application/zip" : "application/json");  // a block is a zip
  req.body = body;
  req.timeout_s = 60;
  const auto r = body.empty() ? http->get(req) : http->post(req);
  if (!r) return std::unexpected(r.error());
  return shop::Reply{.status = r->status, .body = r->body};
}

shop::Account signed_in(const fs::path& root) {
  const auto a = shop::load_account();
  if (!a || a->address != library_of(root)) die("nobody is signed in to the library: karkas library login");
  return *a;
}

// A sign-in the library does not know any more is of no use here.
[[noreturn]] void refused(const Error& e) {
  if (e.code == "signed_out") (void)shop::forget_account();
  die(e.message);
}

// Who is signed in and what became of the blocks this person sent; kept for the window, which does not ask the network.
int tell_account(const shop::Account& before, bool as_json) {
  const auto a = shop::who_is(call_library, before);
  if (!a) refused(a.error());
  if (const auto kept = shop::save_account(*a); !kept) die(kept.error().message);
  const auto sent = shop::sent(call_library, *a);
  if (!sent) refused(sent.error());
  if (as_json) {
    std::cout << shop::to_json(*a, *sent) << "\n";
    return 0;
  }
  std::cout << "signed in as " << a->called() << " (" << a->account << (a->moderator ? ", a moderator" : "") << ")\n";
  if (a->author.empty()) std::cout << "no name as an author yet: karkas library author <name>\n";
  for (const auto& s : *sent) std::cout << fmt::format("{:>5}  {} {}  {}{}\n", s.id, s.name, s.version, s.status, s.remark.empty() ? "" : ": " + harmless(s.remark));
  return 0;
}

int login(const fs::path& root, bool as_json) {
  stop_gently();
  const auto address = library_of(root);
  const auto q = shop::ask_to_sign_in(call_library, address, base::computer_name());
  if (!q) die(q.error().message);
  if (as_json) std::cerr << "· " << q->shown << " " << q->page << "\n" << std::flush;  // read by LibraryLink
  else std::cout << "open " << q->page << "\nit has to show this code: " << q->shown << "\n" << std::flush;
  const auto a = shop::sign_in(call_library, *q, address, [](int seconds) {
    for (int i = 0; i < seconds * 10 && !base::cancelled(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    return !base::cancelled();
  });
  if (!a) die(a.error().message);
  if (const auto kept = shop::save_account(*a); !kept) die(kept.error().message);
  return tell_account(*a, as_json);
}

// The key is forgotten here also when the library cannot be reached: then it ends by itself there.
int logout(const fs::path& root, bool everywhere, bool as_json) {
  const auto a = signed_in(root);
  const auto r = shop::sign_out(call_library, a, everywhere);
  if (!r && everywhere && r.error().code != "signed_out") die(r.error().message);
  if (const auto gone = shop::forget_account(); !gone) die(gone.error().message);
  std::cout << (as_json ? "{}\n" : "signed out\n");
  return 0;
}

struct Person {
  std::string name;
  int id = 0;
  bool everywhere = false, mine = false;
};

int hand_in(const fs::path& root, const std::vector<std::string>& folders, const std::string& id, bool mine, bool as_json) {
  const auto a = signed_in(root);
  if (!mine) die("a block is handed in under the MIT license: say --mine when the code is yours or you may give it away");
  const auto c = catalogue(root, folders);
  auto library = shop::dictionary();
  shop::add_library(library, shop::library_store());
  only_adds(library, node_or_die(c, id), a.author);
  const auto text = shop::bundle(library, node_or_die(c, id));
  if (!text) die(text.error().message);
  const auto s = shop::hand_in(call_library, a, *text);
  if (!s) refused(s.error());
  if (!as_json) std::cout << s->name << " " << s->version << " is with the moderator: others get it when it is approved\n";
  return as_json ? tell_account(a, true) : 0;
}

// The options that describe a block; the words are read into `words` first, they come one by one.
void describes(CLI::App* cmd, shop::Wanted& w, std::vector<std::string>& words) {
  cmd->add_option("words", words, "what the block must do, in any words");
  cmd->add_option("--function", w.functions, "a function it must have: \"put(key, value)\". Several: one --function each")->allow_extra_args(false);
  cmd->add_option("--gives", w.gives, "what it must guarantee: in words, as a claim \"keeps(session)\", or as one of a node, cache.G3. Several: one --gives each")->allow_extra_args(false);
  cmd->add_option("--topic", w.filter.group, "only of this topic: app | data | game | reliability | web | work | kit");
  cmd->add_option("--lang", w.filter.language, "only with code in cpp | python | javascript");
  cmd->add_option("--base", w.filter.base, "only with code that stands on this: sqlite | argon2");
}

std::string advised_text(const shop::Catalogue& c, const agents::Advised& a) {
  std::string text;
  for (const auto& x : a.blocks) {
    const auto* on = c.find(x.node)->stands_on(x.base);
    text += fmt::format("{}{}: {}\n", x.node, on == nullptr ? "" : " on " + on->name, x.why);
    if (!x.lacks.empty()) text += "  lacks: " + x.lacks + "\n";
    text += fmt::format("  karkas shop take {}{}\n", x.node, x.base.empty() ? "" : " --base " + x.base);
  }
  if (a.blocks.empty()) text += "the library has no such block\n";
  if (!a.missing.empty()) text += "missing: " + a.missing + "\n";
  if (!a.model.empty()) text += a.model + (a.cost > 0 ? fmt::format(", ${:.4f}", a.cost) : "") + "\n";
  return text;
}

AutoRegister reg([](CLI::App& cli, App& app) {
  static std::vector<std::string> folders, nodes, needs, words;
  static std::string node, block, to, as, writer;
  static bool russian = false, as_json = false, here = false;
  static shop::Wanted wanted;
  static Verify checks;
  static shop::Ask ask;
  static Publish pub;
  static Release rel;
  static Person person;

  auto* cmd = cli.add_subcommand("shop", "ready blocks with tested code (cache, login, job queue, ...), the library: find one, take it into the project");
  cmd->alias("library");
  cmd->require_subcommand(1);
  cmd->fallthrough();
  cmd->add_option("--folder", folders, "one more folder of nodes, beside those of [shop] folders");
  cmd->add_flag("--ru", russian, "the Russian texts");

  const auto says = [&app](const shop::Ask& a) {
    const auto root = root_or_here(app);
    out(shop::answer(root, fresh_catalogue(root, folders), a, "shop"));
  };
  cmd->add_subcommand("list", "every node, by group")->callback([says] { says({.russian = russian}); });

  auto* find = cmd->add_subcommand("find", "nodes that do what you describe, in a few words or line by line, without a model: karkas shop find sign in; karkas shop find --function \"take()\"");
  describes(find, wanted, words);
  find->callback([says] {
    wanted.words = base::join(words, " ");
    if (wanted == shop::Wanted{}) die("say what the block must do: karkas shop find sign in, --function \"put(key, value)\", --gives \"nothing is lost\"");
    says({.wanted = wanted, .russian = russian});
  });

  auto* asked = cmd->add_subcommand("ask", "a model reads what every node does and names those that do what you describe, with its reasons");
  describes(asked, wanted, words);
  asked->add_flag("--json", as_json, "the answer in one line of JSON, for a program");
  asked->callback([&app] {
    wanted.words = base::join(words, " ");
    const auto c = fresh_catalogue(app.root(), folders);
    const auto r = engine(app)->advise(c, wanted, russian ? "Russian" : "");
    if (!r) out(std::unexpected(r.error()));
    std::cout << (as_json ? agents::to_json(*r) + "\n" : advised_text(c, *r));
  });

  auto* show = cmd->add_subcommand("show", "one node: its functions, guarantees, the variants of its code and what its tests notice");
  show->add_option("node", node)->required();
  show->callback([says] { says({.node = node, .russian = russian}); });

  auto* about = cmd->add_subcommand("about", "how a node is used: what it is for, its modes and settings, what it does not do; with --lang an example too");
  about->add_option("node", ask.about)->required();
  about->add_option("--lang", ask.how.language, "the example in cpp | python | javascript");
  about->callback([says] {
    ask.russian = russian;
    says(ask);
  });

  auto* lacks = cmd->add_subcommand("check", "what a node still lacks before the library of all may take it: its card, description, example, tests, what its code does beside computing");
  lacks->add_option("nodes", nodes)->required();
  lacks->callback([&app] {
    if (const int code = check(catalogue(root_or_here(app), folders), nodes); code != 0) std::exit(code);
  });

  auto* types = cmd->add_subcommand("types", "the types blocks of different authors speak, with what they mean: which way y goes, what the unit is; and who speaks them");
  types->callback([says] { says({.join = {"types"}, .russian = russian}); });

  auto* join = cmd->add_subcommand("join", "how what one block gives becomes what another one takes: camera_2d.update map.show.place, or two common types");
  join->add_option("from_and_to", needs, "<node>.<function> or a type, then <node>.<function>.<parameter> or a type")->required()->expected(2);
  join->add_option("--lang", ask.how.language, "only by blocks with code in cpp | python | javascript");
  join->callback([says] { says({.how = {.language = ask.how.language}, .join = needs, .russian = russian}); });

  auto* pick = cmd->add_subcommand("pick", "the smallest choices of nodes that guarantee all of this: \"keeps(session)\" passwords.G1");
  pick->add_option("needs", needs, "claims, or guarantees of nodes")->required();
  pick->callback([says] { says({.needs = needs}); });

  auto* common = cmd->add_subcommand("common", "what these blocks guarantee in common; without names: every family of the library");
  common->add_option("nodes", nodes);
  common->callback([&app] { std::cout << common_text(catalogue(root_or_here(app), folders), nodes); });

  auto* take = cmd->add_subcommand("take", "proposes the change (C-NNNN) that brings nodes into the project; karkas approve lays their code. With --lang or --base of a block that is there: another variant in its place, while nobody has changed its code");
  take->add_option("nodes", ask.take, "nodes or a kit")->required();
  take->add_option("--into", ask.how.into, "a group of the project (default: the top level)");
  take->add_option("--lang", ask.how.language, "cpp | python | javascript, where the project has several or `lang auto`");
  take->add_option("--base", ask.how.bases, "what the code stands on, where a node has such a variant: sqlite (karkas shop show <node>). Several: --base sqlite --base argon2")
      ->allow_extra_args(false);
  take->add_option("--for", ask.how.users, "a block that calls them: it gets the link");
  take->add_flag("--anyway", ask.how.anyway, "into a project with imported code too: replacing code that works is your decision");
  take->callback([&app] {
    const auto root = app.root();
    out(shop::answer(root, fresh_catalogue(root, folders), ask, "human"));
  });

  auto* renew = cmd->add_subcommand("renew", "proposes the change (C-NNNN) that brings the newest version of blocks the project took, of all of them without names; karkas approve lays their code. Code that was changed in the project stays");
  renew->add_option("blocks", nodes, "blocks of the project");
  renew->add_flag("--anyway", ask.how.anyway, "over code that was changed here too: what you changed is lost, git has it");
  renew->callback([&app] {
    const auto root = app.root();
    if (ask.how.anyway && nodes.empty()) die("--anyway replaces code you changed: name the blocks");
    ask.how.renew = true;
    const auto r = shop::take(root, fresh_catalogue(root, folders), nodes, ask.how, "human");
    if (!r) die(r.error().message);
    std::cout << shop::to_text(*r);
  });

  auto* unused = cmd->add_subcommand("unused", "the functions of blocks of the library that nothing in the project calls, tests and examples left out; nothing is deleted");
  unused->add_option("blocks", nodes, "blocks of the project (default: all that came from the library)");
  unused->callback([&app] {
    const auto idx = open_index(app.root());
    int said = 0;
    for (const auto& id : nodes) {
      if (const auto* b = idx->schema()->find(id); b == nullptr || !b->from_shop()) die(fmt::format("{} is no block of the library in this project", id));
    }
    for (const auto& b : idx->schema()->blocks) {
      if (!b.from_shop() || (!nodes.empty() && std::ranges::find(nodes, b.id) == nodes.end())) continue;
      if (const auto line = analysis::unused_line(analysis::unused_functions(*idx, b)); !line.empty()) {
        std::cout << b.id << ": " << line << "\n";
        ++said;
      }
    }
    std::cout << (said == 0 ? "every function of the blocks of the library is used\n"
                            : "nothing is deleted: a block with a function cut out is no more the one that was measured, and gets no newer version\n");
  });

  auto* tidy = cmd->add_subcommand("tidy", "proposes the change (C-NNNN) that takes out what came along with blocks of the library and nothing needs any more; what you asked for stays");
  tidy->callback([&app] {
    const auto root = app.root();
    const auto r = shop::tidy(root, catalogue(root, folders), "human");
    if (!r) die(r.error().message);
    std::cout << shop::to_text(*r);
  });

  auto* prove = cmd->add_subcommand("verify", "lays a node into an empty project, runs its tests there and changes its code in small wrong ways: do they notice");
  prove->add_option("nodes", checks.nodes, "default: every node that was not measured as it is now");
  prove->add_option("--lang", checks.languages, "only these languages");
  prove->add_option("--base", checks.bases, "only the variants that stand on this");
  prove->add_option("--most", checks.most, "changes a guarantee (default 20)");
  prove->add_flag("--write", checks.write, "keeps the result in the node.ksl of a node of a folder");
  prove->add_flag("!--no-takers", checks.takers, "without the tests of the blocks that work with it");
  prove->callback([&app] {
    stop_gently();
    if (const int code = verify(catalogue(root_or_here(app), folders), checks); code != 0) std::exit(code);
  });

  auto* updates = cmd->add_subcommand("update", "brings new blocks and newer versions of the library from the internet to this computer, and says what is new for the blocks of the project; its code is not touched");
  updates->add_flag("--json", as_json, "the answer in one line of JSON, for a program");
  updates->callback([&app] {
    if (const int code = update(root_or_here(app), as_json); code != 0) std::exit(code);
  });

  const auto json_too = [](CLI::App* c) { c->add_flag("--json", as_json, "the answer in one line of JSON, for a program"); };
  auto* logs_in = cmd->add_subcommand("login", "signs you in to the library in the internet, to hand blocks in; taking them needs no account. A page opens there with GitHub or Google, no password comes here");
  json_too(logs_in);
  logs_in->callback([&app] { login(root_or_here(app), as_json); });

  auto* logs_out = cmd->add_subcommand("logout", "signs you out of the library on this computer");
  logs_out->add_flag("--everywhere", person.everywhere, "in every browser and on every computer");
  json_too(logs_out);
  logs_out->callback([&app] { logout(root_or_here(app), person.everywhere, as_json); });

  auto* accounts = cmd->add_subcommand("account", "who is signed in to the library and what became of the blocks you sent");
  accounts->add_option("--delete", person.name, "deletes the account: write your name there to say you mean it. Published blocks stay, everything else goes");
  json_too(accounts);
  accounts->callback([&app] {
    const auto a = signed_in(root_or_here(app));
    if (person.name.empty()) {
      tell_account(a, as_json);
      return;
    }
    if (const auto r = shop::delete_account(call_library, a, person.name); !r) refused(r.error());
    if (const auto gone = shop::forget_account(); !gone) die(gone.error().message);
    std::cout << (as_json ? "{}\n" : "the account is deleted\n");
  });

  auto* authors = cmd->add_subcommand("author", "chooses your name as an author: it stands before the names of your blocks (ann/steps) and is never changed");
  authors->add_option("name", person.name, "2 to 32 small letters, digits and _")->required();
  json_too(authors);
  authors->callback([&app] {
    const auto a = signed_in(root_or_here(app));
    if (const auto r = shop::choose_author(call_library, a, person.name); !r) refused(r.error());
    tell_account(a, as_json);
  });

  auto* sends = cmd->add_subcommand("send", "hands a block of a folder of nodes in to the library: a moderator reads it before others get it");
  sends->add_option("node", block, "it keeps the rules of the library (karkas shop check <node>) and names you: by <name>")->required();
  sends->add_flag("--mine", person.mine, "the code is yours, or you have the right to give it away; it goes out under the MIT license");
  json_too(sends);
  sends->callback([&app] { hand_in(root_or_here(app), folders, block, person.mine, as_json); });

  auto* takes_back = cmd->add_subcommand("take-back", "takes back a block you sent, while it waits or was returned");
  takes_back->add_option("id", person.id, "its number in karkas shop account")->required();
  json_too(takes_back);
  takes_back->callback([&app] {
    const auto a = signed_in(root_or_here(app));
    if (const auto r = shop::take_back(call_library, a, person.id); !r) refused(r.error());
    tell_account(a, as_json);
  });

  auto* publishes = cmd->add_subcommand("publish", "for who runs a library: puts nodes that keep its rules into the folder behind its address and signs the catalogue anew");
  publishes->add_option("nodes", pub.nodes, "nodes of --folder");
  publishes->add_option("--site", pub.site, "the folder")->required();
  publishes->add_option("--key", pub.key, "the file with the key (karkas shop key <file>)")->required();
  publishes->add_option("--after", pub.after, "the number of the last catalogue, when the library is begun anew in an empty folder");
  publishes->add_option("--withdraw", pub.withdraw, "a version nobody shall take any more: camera_2d@1")->allow_extra_args(false);
  publishes->add_option("--why", pub.why, "the reason, everybody who took it reads it");
  publishes->callback([] { publish(pub, folders); });

  auto* begins = cmd->add_subcommand("variant", "begins another variant of a block of the library: the same functions and guarantees in another language or on another base (python.redis). It lies among your own blocks, comes out as the next version with your name, and nothing else of the block is touched");
  begins->add_option("node", block)->required();
  begins->add_option("variant", as, "a language, or a language and its base: javascript, python.redis")->required();
  begins->add_option("--by", writer, "who writes it (default: your name as an author in the library)");
  begins->add_option("--to", to, "the folder of nodes (default: your own blocks, which every project of yours sees)");
  begins->callback([&app] { begin_variant(root_or_here(app), block, as, writer, to); });

  auto* bundles = cmd->add_subcommand("bundle", "a block of a folder of nodes as one file, to be handed in on the page of the library: a moderator reads it before others get it");
  bundles->add_option("node", block, "it keeps the rules of the library (karkas shop check <node>) and names its author: by <name>")->required();
  bundles->add_option("--to", to, "the file (default: <node>-<version>.zip)");
  bundles->callback([&app] { bundle(root_or_here(app), folders, block, to); });

  auto* tries = cmd->add_subcommand("try", "for a moderator of the library: says what a block that was handed in lacks and runs its tests apart from this computer, without the network and your folders; the file is the one the page gives");
  tries->add_option("file", to, "cache-1.zip")->required();
  tries->add_flag("--here", here, "without that: only on a machine that is thrown away afterwards");
  tries->callback([] {
    if (const int code = try_out(to, here); code != 0) std::exit(code);
  });

  auto* releases = cmd->add_subcommand("release", "for a moderator of the library: brings the blocks approved on its page, asks about each, signs them on this computer and hands the new catalogue in");
  releases->add_option("nodes", rel.nodes, "nodes of --folder that go with them");
  releases->add_option("--key", rel.key, "the file with the key of the library, it is sent nowhere (default: library-signing.key beside the settings of karkas)");
  releases->add_flag("--look", rel.look, "signs nothing: says what waits and whether its tests hold");
  releases->add_option("--yes", rel.yes, "signs the approved block whose zip has this SHA-256 without a question, and no other. Several: one --yes each")->allow_extra_args(false);
  releases->add_flag("--json", rel.json, "the answer in one line of JSON, for a program");
  releases->add_option("--withdraw", rel.withdraw, "a version nobody shall take any more: camera_2d@1")->allow_extra_args(false);
  releases->add_option("--why", rel.why, "the reason, everybody who took it reads it");
  releases->add_option("--address", rel.address, "of the library (default: [shop] library)");
  releases->callback([&app] { release(root_or_here(app), rel, folders); });

  auto* keys = cmd->add_subcommand("key", "for who runs a library: makes the key that signs it, or shows the public half of the one that is there");
  keys->add_option("file", to, "outside of every project")->required();
  keys->callback([] { key(to); });

  auto* pack = cmd->add_subcommand("pack", "a block of the project as a node: its card, code, tests and words go into a folder of nodes");
  pack->add_option("block", block)->required();
  pack->add_option("--to", to, "the folder of nodes; without it your own blocks, which every project of yours sees");
  pack->add_option("--as", as, "another name than the last one of the block");
  pack->callback([&app] {
    const auto root = app.root();
    auto c = shop::open_shop(root);
    if (to.empty()) to = shop::own_blocks().string();
    if (fs::is_directory(to)) shop::add_folder(c, fs::absolute(to).lexically_normal());
    const auto p = shop::pack(root, block, to, c, as);
    if (!p) die(p.error().message);
    std::cout << shop::to_text(*p);
  });
});

}  // namespace

}  // namespace kk::cli
