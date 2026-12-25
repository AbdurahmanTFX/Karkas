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
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "app.hpp"
#include "kk/agents/advice.hpp"
#include "kk/agents/engine.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/seal.hpp"
#include "kk/base/text.hpp"
#include "kk/models/http.hpp"
#include "kk/project/config.hpp"
#include "kk/project/project_files.hpp"
#include "kk/project/schema.hpp"
#include "kk/shop/catalogue.hpp"
#include "kk/shop/lattice.hpp"
#include "kk/shop/online.hpp"
#include "kk/shop/packing.hpp"
#include "kk/shop/proving.hpp"
#include "kk/shop/rules.hpp"
#include "kk/shop/telling.hpp"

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
};

int verify(const shop::Catalogue& c, const Verify& o) {
  std::vector<std::pair<const shop::Node*, std::string>> todo;
  const auto wanted = [](const std::vector<std::string>& of, const std::string& x) { return of.empty() || std::ranges::find(of, x) != of.end(); };
  const auto add = [&](const shop::Node& n, bool named) {
    for (const auto& v : n.variants()) {
      if (wanted(o.languages, shop::language_of(v)) && wanted(o.bases, shop::base_of(v)) && (named || n.noticed(v) < 0)) todo.emplace_back(&n, v);
    }
  };
  for (const auto& id : o.nodes) {
    const auto& n = node_or_die(c, id);
    const auto before = todo.size();
    add(n, true);
    if (todo.size() > before) continue;
    if (!n.block) die(fmt::format("{} is a kit, it has no code of its own: verify {}", id, base::join(n.takes, ", ")));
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
    if (!o.write) continue;
    if (const auto kept = shop::keep(*n, *v); !kept) {
      std::cerr << "karkas: " << kept.error().message << "\n";
      return 1;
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
};

// Only what Karkas brings and what was named: words and nodes of the project around are nobody's business.
shop::Catalogue catalogue_of(const std::vector<std::string>& folders) {
  auto c = shop::built_in();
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
  const shop::PublishOptions o{.site = p.site, .nodes = p.nodes, .withdraw = versions_of(p.withdraw, p.why), .secret = secret_of(p.key), .date = today()};
  const auto done = shop::publish(c, o);
  if (!done) die(done.error().message);
  for (const auto& b : done->blocks) std::cout << b << " published\n";
  for (const auto& w : o.withdraw) std::cout << w.id << " " << w.version << " withdrawn\n";
  std::cout << (done->changed ? fmt::format("catalogue {} in {}: put this folder behind the address\n", done->serial, p.site) : "nothing new\n");
  return 0;
}

// A block of one's own as the file the page of the library takes.
int bundle(const fs::path& root, const std::vector<std::string>& folders, const std::string& id, const std::string& to) {
  const auto c = catalogue(root, folders);
  auto library = shop::built_in();
  shop::add_library(library, shop::library_store());
  const auto text = shop::bundle(library, node_or_die(c, id));
  if (!text) die(text.error().message);
  const fs::path file = to.empty() ? id + ".json" : to;
  if (const auto w = base::write_file(file, *text); !w) die(w.error().message);
  std::cout << file.string() << ": hand it in on the page of the library, a moderator reads it before anybody else gets it\n";
  return 0;
}

struct Release {
  std::vector<std::string> nodes, withdraw;
  std::string key, why, address;
};

// A text of somebody else for the terminal: nothing in it moves the cursor or hides a line.
std::string harmless(std::string text) {
  std::ranges::replace_if(text, [](unsigned char ch) { return ch < 0x20 || ch == 0x7f; }, ' ');
  return text;
}

// What the moderator sees of a block before it is signed, and the answer.
bool agree(const shop::Node& n, const shop::Node* before, const fs::path& code) {
  std::cout << fmt::format("\n{} {}: {}\n", n.full_name(), n.version, harmless(n.purpose));
  std::cout << (before == nullptr ? std::string("  a new block\n") : fmt::format("  after version {}\n", before->version));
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
  std::cout << fmt::format("  the code: {}\nSign it? Everybody can take it then. [y/N] ", code.string()) << std::flush;
  std::string said;
  std::getline(std::cin, said);
  return said == "y" || said == "yes" || said == "д" || said == "да";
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
  const auto done = shop::release(catalogue_of(folders), [&](const std::string& url, std::size_t most) { return models::fetch_text(*http, url, most); }, post,
                                  {.address = address, .secret = secret_of(p.key), .date = today(), .store = shop::library_store(), .nodes = p.nodes, .withdraw = versions_of(p.withdraw, p.why), .agree = agree});
  if (!done) die(done.error().message);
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
                                 {.address = cfg->shop.library, .keys = shop::library_keys()});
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
  static std::string node, block, to, as;
  static bool russian = false, as_json = false;
  static shop::Wanted wanted;
  static Verify checks;
  static shop::Ask ask;
  static Publish pub;
  static Release rel;

  auto* cmd = cli.add_subcommand("shop", "ready blocks with tested code (cache, login, job queue, ...), the library: find one, take it into the project");
  cmd->alias("library");
  cmd->require_subcommand(1);
  cmd->fallthrough();
  cmd->add_option("--folder", folders, "one more folder of nodes, beside those of [shop] folders");
  cmd->add_flag("--ru", russian, "the Russian texts");

  const auto says = [&app](const shop::Ask& a) {
    const auto root = root_or_here(app);
    out(shop::answer(root, catalogue(root, folders), a, "shop"));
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
    const auto c = catalogue(app.root(), folders);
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
    out(shop::answer(root, catalogue(root, folders), ask, "human"));
  });

  auto* prove = cmd->add_subcommand("verify", "lays a node into an empty project, runs its tests there and changes its code in small wrong ways: do they notice");
  prove->add_option("nodes", checks.nodes, "default: every node that was not measured as it is now");
  prove->add_option("--lang", checks.languages, "only these languages");
  prove->add_option("--base", checks.bases, "only the variants that stand on this");
  prove->add_option("--most", checks.most, "changes a guarantee (default 20)");
  prove->add_flag("--write", checks.write, "keeps the result in the node.ksl of a node of a folder");
  prove->callback([&app] {
    stop_gently();
    if (const int code = verify(catalogue(root_or_here(app), folders), checks); code != 0) std::exit(code);
  });

  auto* updates = cmd->add_subcommand("update", "brings new blocks and newer versions of the library from the internet to this computer, and says what is new for the blocks of the project; its code is not touched");
  updates->add_flag("--json", as_json, "the answer in one line of JSON, for a program");
  updates->callback([&app] {
    if (const int code = update(root_or_here(app), as_json); code != 0) std::exit(code);
  });

  auto* publishes = cmd->add_subcommand("publish", "for who runs a library: puts nodes that keep its rules into the folder behind its address and signs the catalogue anew");
  publishes->add_option("nodes", pub.nodes, "nodes Karkas brings, or those of --folder");
  publishes->add_option("--site", pub.site, "the folder")->required();
  publishes->add_option("--key", pub.key, "the file with the key (karkas shop key <file>)")->required();
  publishes->add_option("--withdraw", pub.withdraw, "a version nobody shall take any more: camera_2d@1")->allow_extra_args(false);
  publishes->add_option("--why", pub.why, "the reason, everybody who took it reads it");
  publishes->callback([] { publish(pub, folders); });

  auto* bundles = cmd->add_subcommand("bundle", "a block of a folder of nodes as one file, to be handed in on the page of the library: a moderator reads it before others get it");
  bundles->add_option("node", block, "it keeps the rules of the library (karkas shop check <node>) and names its author: by <name>")->required();
  bundles->add_option("--to", to, "the file (default: <node>.json)");
  bundles->callback([&app] { bundle(root_or_here(app), folders, block, to); });

  auto* releases = cmd->add_subcommand("release", "for a moderator of the library: brings the blocks approved on its page, asks about each, signs them on this computer and hands the new catalogue in");
  releases->add_option("nodes", rel.nodes, "nodes of one's own that go with them: those Karkas brings, or those of --folder");
  releases->add_option("--key", rel.key, "the file with the key of the library; it is sent nowhere")->required();
  releases->add_option("--withdraw", rel.withdraw, "a version nobody shall take any more: camera_2d@1")->allow_extra_args(false);
  releases->add_option("--why", rel.why, "the reason, everybody who took it reads it");
  releases->add_option("--address", rel.address, "of the library (default: [shop] library)");
  releases->callback([&app] { release(root_or_here(app), rel, folders); });

  auto* keys = cmd->add_subcommand("key", "for who runs a library: makes the key that signs it, or shows the public half of the one that is there");
  keys->add_option("file", to, "outside of every project")->required();
  keys->callback([] { key(to); });

  auto* pack = cmd->add_subcommand("pack", "a block of the project as a node: its card, code, tests and words go into a folder of nodes");
  pack->add_option("block", block)->required();
  pack->add_option("--to", to, "the folder of nodes")->required();
  pack->add_option("--as", as, "another name than the last one of the block");
  pack->callback([&app] {
    const auto root = app.root();
    auto c = shop::open_shop(root);
    if (fs::is_directory(to)) shop::add_folder(c, fs::absolute(to).lexically_normal());
    const auto p = shop::pack(root, block, to, c, as);
    if (!p) die(p.error().message);
    std::cout << shop::to_text(*p);
  });
});

}  // namespace

}  // namespace kk::cli
