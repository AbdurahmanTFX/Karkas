#include <doctest/doctest.h>

#include <algorithm>
#include <cstdlib>
#include <thread>

#include "kk/core/cancel.hpp"
#include "kk/core/config.hpp"
#include "kk/core/paths.hpp"
#include "kk/core/text.hpp"
#include "kk/test/support.hpp"

using namespace kk::core;

TEST_CASE("text: identifiers and paths (4.2)") {
  CHECK(is_ident("ring"));
  CHECK(is_ident("a1_b"));
  CHECK_FALSE(is_ident("Ring"));
  CHECK_FALSE(is_ident("1a"));
  CHECK_FALSE(is_ident(""));
  CHECK(is_block_path("stream.ring"));
  CHECK_FALSE(is_block_path("stream..ring"));
  CHECK_FALSE(is_block_path(".ring"));
  CHECK(is_record_id("T-0042"));
  CHECK(is_record_id("C-3"));
  CHECK_FALSE(is_record_id("X-1"));
  CHECK_FALSE(is_record_id("T-"));
}

TEST_CASE("text: token estimate is in a sane range") {
  std::string_view s = "stream.ring  leaf  lock-free single-producer single-consumer ring of audio frames";
  auto t = estimate_tokens(s);
  CHECK(t >= 15);
  CHECK(t <= 40);
  CHECK(estimate_tokens("") == 0);
}

namespace {
// Strict check of well-formed UTF-8 sequences (lengths only; enough for these tests).
bool valid_utf8(std::string_view s) {
  std::size_t i = 0;
  while (i < s.size()) {
    auto c = static_cast<unsigned char>(s[i]);
    std::size_t len = c < 0x80u ? 1 : (c & 0xE0u) == 0xC0u ? 2 : (c & 0xF0u) == 0xE0u ? 3 : (c & 0xF8u) == 0xF0u ? 4 : 0;
    if (len == 0 || i + len > s.size()) return false;
    for (std::size_t k = 1; k < len; ++k) {
      if ((static_cast<unsigned char>(s[i + k]) & 0xC0u) != 0x80u) return false;
    }
    i += len;
  }
  return true;
}
}  // namespace

TEST_CASE("text: base64 of bytes, with padding (ADR 0093)") {
  CHECK(base64("") == "");
  CHECK(base64("f") == "Zg==");
  CHECK(base64("fo") == "Zm8=");
  CHECK(base64("foobar") == "Zm9vYmFy");
  CHECK(base64(std::string("\x89PNG\r\n\x1a\n", 8)) == "iVBORw0KGgo=");
}

TEST_CASE("text: truncate_utf8 never cuts a multi-byte code point") {
  CHECK(truncate_utf8("", 0) == "");
  CHECK(truncate_utf8("abc", 10) == "abc");
  CHECK(truncate_utf8("abc", 2) == "ab");
  // "абвгд": five 2-byte code points. A cut inside "б" (3 bytes) steps back to its start.
  std::string cyr = "абвгд";
  CHECK(truncate_utf8(cyr, 3) == "а");
  // A cut that lands on a lead byte is already a boundary: nothing is dropped.
  CHECK(truncate_utf8(cyr, 4) == "аб");
  // ASCII, 2-, 3- and 4-byte code points: every cut is a valid prefix, as long as possible.
  std::string mixed = "a\xD0\xB0\xE2\x82\xAC\xF0\x9F\x98\x80z";  // a а € 😀 z
  for (std::size_t n = 0; n <= mixed.size() + 1; ++n) {
    auto cut = truncate_utf8(mixed, n);
    CAPTURE(n);
    CHECK(cut.size() <= n);
    CHECK(std::string_view(mixed).starts_with(cut));
    CHECK(valid_utf8(cut));
    CHECK(cut.size() + 3 >= std::min(n, mixed.size()));  // drops at most one incomplete code point
  }
  CHECK(truncate_utf8(mixed, 5) == "a\xD0\xB0");  // inside € (bytes 3..5)
  CHECK(truncate_utf8(mixed, 9) == "a\xD0\xB0\xE2\x82\xAC");  // inside 😀 (bytes 6..9)
}

TEST_CASE("paths: is_within rejects escapes") {
  kk::test::TempDir d{"paths"};
  kk::test::write(d / "blk/impl/a.cpp", "x");
  CHECK(is_within(d / "blk", d / "blk/impl/a.cpp"));
  CHECK(is_within(d / "blk", d / "blk/impl/../impl/new.cpp"));
  CHECK_FALSE(is_within(d / "blk", d / "blk/../other.cpp"));
  CHECK_FALSE(is_within(d / "blk", "/etc/passwd"));
#ifndef _WIN32  // a symlink needs a privilege on Windows (docs/adr/0046)
  std::filesystem::create_directory_symlink("/tmp", d / "blk/link");
  CHECK_FALSE(is_within(d / "blk", d / "blk/link/x"));
#endif
}

TEST_CASE("paths: a text names pictures for an MCP client only under .karkas/design of its project (ADR 0093)") {
  kk::test::TempDir d;
  const auto shot = d.path() / ".karkas" / "design" / "T-0001" / "1-1-390x844.png";
  REQUIRE(write_file(shot, std::string("\x89PNG\r\n\x1a\n", 8)));
  REQUIRE(write_file(d.path() / "secret.png", "x"));
  const std::string text = "screenshot 1\n[image] " + shot.string() + "\n[image] " + (d.path() / "secret.png").string() +
                           "\n[image] " + (d.path() / ".karkas/design/T-0001/gone.png").string() + "\n[image] /etc/passwd\n" +
                           "not a line: [image] " + shot.string() + "\n";
  const auto got = design_images(text, d.path());
  REQUIRE(got.size() == 1);
  CHECK(got[0] == shot);
}

TEST_CASE("paths: atomic write and target names") {
  kk::test::TempDir d{"write"};
  REQUIRE(write_file(d / "a/b/c.txt", "hello"));
  CHECK(read_file(d / "a/b/c.txt").value() == "hello");
  CHECK(target_name("stream.ring") == "stream_ring");
  CHECK(is_code_file("x/impl/a.cpp"));
  CHECK_FALSE(is_code_file("x/block.ksl"));
}

#ifndef _WIN32  // POSIX modes
TEST_CASE("paths: write_file keeps the mode of the file it replaces, so a script stays executable (bugs.txt 23)") {
  namespace fs = std::filesystem;
  kk::test::TempDir d{"mode"};
  const auto script = d / "run.sh";
  REQUIRE(write_file(script, "#!/bin/sh\n"));
  fs::permissions(script, fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec | fs::perms::others_read |
                              fs::perms::others_exec,
                  fs::perm_options::replace);
  REQUIRE(write_file(script, "#!/bin/sh\necho hi\n"));
  CHECK(read_file(script).value() == "#!/bin/sh\necho hi\n");
  const auto mode = fs::status(script).permissions();
  CHECK((mode & fs::perms::owner_exec) != fs::perms::none);
  CHECK((mode & fs::perms::others_exec) != fs::perms::none);
  // A new file gets the default mode: nothing to keep.
  REQUIRE(write_file(d / "new.txt", "x"));
  CHECK((fs::status(d / "new.txt").permissions() & fs::perms::owner_exec) == fs::perms::none);
}
#endif

TEST_CASE("paths: build trees are told by name (build, build-debug, build_linux) but builder is code") {
  for (const char* n : {"build", "build-debug", "build_linux", "build.x", "build64", "buildRelease"}) {
    CHECK_MESSAGE(is_build_dir_name(n), n);
  }
  for (const char* n : {"builder", "buildings", "builds", "rebuild", "src", ""}) CHECK_FALSE_MESSAGE(is_build_dir_name(n), n);
  // A block may be called build_steps: a folder with a card is never a build tree.
  kk::test::TempDir d{"build"};
  kk::test::write(d / "blocks/build_steps/block.ksl", "@block build_steps\n");
  kk::test::write(d / "build_linux/CMakeCache.txt", "");
  CHECK_FALSE(is_build_dir(d / "blocks/build_steps"));
  CHECK(is_build_dir(d / "build_linux"));
  CHECK_FALSE(is_build_dir(d / "blocks/builder"));
}

TEST_CASE("config: appendix E example parses") {
  Config cfg;
  auto r = apply_config_text(cfg, R"([project]
lang      = "cpp"
build_dir = "out"
cmake_args = "-DBUILD_TESTS=ON -DX=1"
[test]
command = "build/test/blobbytest"
[models.strong]
provider = "anthropic"
model    = "claude-opus-5-5"
[models.local]
provider = "openai_compat"
base_url = "http://localhost:11434/v1"
model    = "qwen"
[roles]
worker = "auto"
[routing]
cheap_max = 2
[limits]
max_steps_worker = 30
[cache]
ttl = "1h"
[prices]
"claude-opus-5-5" = { input = 15.0, output = 75.0 }
cache_read = 0.2
[gui]
editor_command = "kitty -e nvim +{line} {file}"
)",
                             "karkas.toml");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(cfg.build_dir == "out");
  CHECK(cfg.cmake_args == "-DBUILD_TESTS=ON -DX=1");
  CHECK(cfg.test_command == "build/test/blobbytest");
  CHECK(cfg.tier("strong")->model == "claude-opus-5-5");
  CHECK(cfg.tier("local")->provider == "openai_compat");
  CHECK(cfg.cheap_max == 2);
  CHECK(cfg.max_steps_worker == 30);
  CHECK(cfg.cache_ttl == "1h");
  CHECK(cfg.prices["claude-opus-5-5"].output == doctest::Approx(75.0));
  CHECK(cfg.cache_read == doctest::Approx(0.2));
  CHECK(cfg.roles["worker"] == "auto");
  CHECK(cfg.editor_command == "kitty -e nvim +{line} {file}");
}

TEST_CASE("config: syntax errors carry file and line") {
  Config cfg;
  auto r = apply_config_text(cfg, "[limits]\nmax_steps_worker = = 3\n", "karkas.toml");
  REQUIRE_FALSE(r);
  CHECK(r.error().loc.file == "karkas.toml");
  CHECK(r.error().loc.line == 2);
  auto bad = apply_config_text(cfg, "[cache]\nttl = \"2h\"\n", "k.toml");
  CHECK_FALSE(bad);
}

TEST_CASE("config: api_key_env takes a variable's name, never the key itself (ADR 0057)") {
  for (const char* name : {"DEEPSEEK_API_KEY", "OPENAI_API_KEY", "GEMINI_API_KEY", "MY_LLM_KEY2", "_X",
                           "OPENAI_COMPATIBLE_PROVIDER_API_KEY"}) {
    CHECK_MESSAGE(is_env_var_name(name), name);
    CHECK_FALSE(looks_like_secret(name));
  }
  for (const char* key : {"sk-abc123", "sk-ant-api03-AbCdEf0123456789", "sk-or-v1-0123456789abcdef", "gsk_0123456789abcdefXYZ",
                          "xai-ABCDEF0123", "AIzaSyD0123456789abcdefghijklmnopqrstu", "AKIAIOSFODNN7EXAMPLE",
                          "hf_abcdefABCDEF0123456789", "a1b2c3d4e5f6a7b8c9d0e1f2a3b4c5d6", "A1B2C3D4E5F6A7B8C9D0E1F2"}) {
    CHECK_MESSAGE(looks_like_secret(key), key);
    CHECK_FALSE(is_env_var_name(key));
  }
  CHECK_FALSE(is_env_var_name("my_key"));  // not a secret, but not a name of capitals either
  CHECK_FALSE(looks_like_secret("my_key"));
  CHECK_FALSE(is_env_var_name("2KEY"));
  CHECK_FALSE(is_env_var_name(""));

  // Loaded: the value is dropped (not kept even in memory), the tier says why, without the value.
  const std::string secret = "sk-0123456789abcdefSECRET";
  Config cfg;
  auto r = apply_config_text(cfg, "[models.strong]\nprovider = \"openai_compat\"\nmodel = \"deepseek-chat\"\napi_key_env = \"" +
                                      secret + "\"\n[models.cheap]\nmodel = \"m\"\napi_key_env = \"lower_name\"\n",
                             "karkas.toml");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  const auto* t = cfg.tier("strong");
  REQUIRE(t != nullptr);
  CHECK(t->api_key_env.empty());
  CHECK(contains(t->key_env_error, "API key itself"));
  CHECK_FALSE(contains(t->key_env_error, "0123456789"));
  CHECK(contains(cfg.tier("cheap")->key_env_error, "A-Z, 0-9 and _"));

  // Written: refused, and the message does not repeat it.
  auto w = set_config_value("[models.strong]\nmodel = \"m\"\n", "models.strong", "api_key_env", secret);
  REQUIRE_FALSE(w);
  CHECK_FALSE(contains(w.error().str(), "0123456789"));
  CHECK(set_config_value("", "models.strong", "api_key_env", std::string("DEEPSEEK_API_KEY")));
  CHECK(set_config_value("[models.strong]\napi_key_env = \"X\"\n", "models.strong", "api_key_env", std::nullopt));
}

TEST_CASE("config: models pinned per level and per block (ADR 0011)") {
  Config cfg;
  auto r = apply_config_text(cfg, R"([models.local]
provider    = "openai_compat"
model       = "qwen3-coder"
base_url    = "http://localhost:11434/v1"
api_key_env = "LOCAL_KEY"

[levels]
0 = "strong"
2 = "cheap"

[blocks]
"game" = "local"
"game.flow.timer" = "medium"
)", "karkas.toml");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(cfg.tier("local")->key_env() == "LOCAL_KEY");
  CHECK(ModelTier{}.key_env() == "ANTHROPIC_API_KEY");
  CHECK(block_level("") == 0);
  CHECK(block_level("root") == 0);
  CHECK(block_level("world.bird") == 2);
  CHECK(cfg.pin("root").tier == "strong");
  CHECK(cfg.pin("root").by == "level 0");
  CHECK(cfg.pin("world").tier.empty());  // level 1: nothing pinned
  CHECK(cfg.pin("world.bird").tier == "cheap");
  CHECK(cfg.pin("game").by == "block game");
  CHECK(cfg.pin("game.flow").tier == "local");  // inside game: the block beats the level
  CHECK(cfg.pin("game.flow.timer").tier == "medium");  // the longest path wins
  CHECK(cfg.pin("gamepad").tier.empty());  // a prefix of the name is not an ancestor
  Config bad;
  CHECK_FALSE(apply_config_text(bad, "[levels]\ntop = \"strong\"\n", "k.toml"));
  CHECK_FALSE(apply_config_text(bad, "[blocks]\n\"Game\" = \"strong\"\n", "k.toml"));
  // [levels] pin the deciding roles; the work on a leaf goes by [roles] and routing unless
  // [routing] levels_for = "all" (ADR 0026). [blocks] pins every role.
  CHECK(cfg.pin("world.bird", "worker").tier.empty());
  CHECK(cfg.pin("world.bird", "ask").tier == "cheap");
  CHECK(cfg.pin("game.flow.timer", "tester").tier == "medium");
  Config all;
  REQUIRE(apply_config_text(all, "[levels]\n2 = \"cheap\"\n[routing]\nlevels_for = \"all\"\n", "k.toml"));
  CHECK(all.pin("world.bird", "worker").tier == "cheap");
  CHECK_FALSE(apply_config_text(bad, "[routing]\nlevels_for = \"leaves\"\n", "k.toml"));
}

TEST_CASE("config: escalation chain and reasoning effort per role (ADR 0020)") {
  Config cfg;
  CHECK(cfg.escalate.empty());
  auto r = apply_config_text(cfg, R"([routing]
escalate = ["deepseek_flash", "deepseek"]

[effort]
orchestrator = "low"
navigator    = "low"
)", "karkas.toml");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(cfg.escalate == std::vector<std::string>{"deepseek_flash", "deepseek"});
  CHECK(cfg.role_effort.at("orchestrator") == "low");
  CHECK(cfg.role_effort.at("navigator") == "low");
  CHECK_FALSE(cfg.role_effort.contains("worker"));
  CHECK_FALSE(cfg.auto_approve);
  REQUIRE(apply_config_text(cfg, "[agents]\nauto_approve = true\n", "k.toml"));
  CHECK(cfg.auto_approve);
  REQUIRE(apply_config_text(cfg, "[agents]\nauto_approve = \"false\"\n", "k.toml"));
  CHECK_FALSE(cfg.auto_approve);
}

TEST_CASE("config: the tester and the designer are switched off by [agents], the designer looks by [design] (ADR 0093)") {
  Config cfg;
  CHECK(cfg.tester_on);
  CHECK(cfg.designer_on);
  CHECK(cfg.roles.at("designer") == "medium");
  CHECK(cfg.mcp_maps.roles.at("designer") == "medium");
  CHECK(cfg.max_steps_designer == 12);
  REQUIRE(apply_config_text(cfg, "[agents]\ntester = false\ndesigner = \"false\"\n", "k.toml"));
  CHECK_FALSE(cfg.tester_on);
  CHECK_FALSE(cfg.designer_on);
  REQUIRE(apply_config_text(cfg, "[agents]\ntester = \"true\"\ndesigner = true\n"
                                 "[design]\nscreenshot_command = \"build/app --shot {out}\"\nbrowser = \"/opt/chrome/chrome\"\n"
                                 "[limits]\nmax_steps_designer = 6\n[roles]\ndesigner = \"strong\"\n",
                                 "k.toml"));
  CHECK(cfg.tester_on);
  CHECK(cfg.designer_on);
  CHECK(cfg.design_command == "build/app --shot {out}");
  CHECK(cfg.design_browser == "/opt/chrome/chrome");
  CHECK(cfg.max_steps_designer == 6);
  CHECK(cfg.roles.at("designer") == "strong");
}

TEST_CASE("config: set_config_value edits one key and keeps the rest") {
  std::string text = "# my settings\n[models.strong]\nmodel = \"claude-opus-5-5\"  # best\n\n[roles]\nworker = \"auto\"\n";
  auto a = set_config_value(text, "levels", "1", "strong");
  REQUIRE(a);
  CHECK(*a == text + "\n[levels]\n1 = \"strong\"\n");
  auto b = set_config_value(*a, "blocks", "world.pickups", "cheap");
  REQUIRE(b);
  CHECK(contains(*b, "[blocks]\n\"world.pickups\" = \"cheap\"\n"));
  auto c = set_config_value(*b, "roles", "tester", "medium");
  REQUIRE(c);
  CHECK(contains(*c, "[roles]\nworker = \"auto\"\ntester = \"medium\"\n"));
  auto d = set_config_value(*c, "blocks", "world.pickups", "strong");
  REQUIRE(d);
  CHECK(contains(*d, "\"world.pickups\" = \"strong\""));
  CHECK_FALSE(contains(*d, "cheap"));
  auto e = set_config_value(*d, "blocks", "world.pickups", std::nullopt);
  REQUIRE(e);
  CHECK_FALSE(contains(*e, "world.pickups"));
  CHECK(contains(*e, "# my settings\n"));
  CHECK(contains(*e, "# best"));
  auto f = set_config_value(*e, "models.local", "model", "say \"hi\"");
  REQUIRE(f);
  Config cfg;
  REQUIRE(apply_config_text(cfg, *f, "k.toml"));
  CHECK(cfg.tier("local")->model == "say \"hi\"");
  auto g = remove_config_section(*f, "models.local");
  CHECK_FALSE(contains(g, "local"));
  CHECK(contains(g, "[roles]"));
  CHECK_FALSE(set_config_value(text, "levels", "top", "strong"));  // invalid result is refused
}

TEST_CASE("config: a new key stands under its header or its commented line, not after the comments that follow the section (ADR 0082)") {
  // karkas init writes [test] with the command commented out, then the comments of the models.
  const std::string text =
      "[project]\nlang = \"python\"\n# run_command   = \"python3 main.py\"\n\n[test]\n# command = \"pytest\"\n\n"
      "# --- Models ---\n# [models.strong]\n# model = \"x\"\n\n[roles]\nworker = \"auto\"\n";
  auto a = set_config_value(text, "test", "command", "pytest");
  REQUIRE(a);
  CHECK(contains(*a, "[test]\n# command = \"pytest\"\ncommand = \"pytest\"\n\n# --- Models ---"));
  auto b = set_config_value(text, "project", "run_command", "python3 game.py");
  REQUIRE(b);
  CHECK(contains(*b, "# run_command   = \"python3 main.py\"\nrun_command = \"python3 game.py\"\n"));
  auto c = set_config_value(text, "project", "build_command", "make");
  REQUIRE(c);
  CHECK(contains(*c, "lang = \"python\"\nbuild_command = \"make\"\n# run_command"));
  // A section of comments only: the key goes right under the header.
  auto d = set_config_value("[agents]\n# mode = \"api\"\n# the rest\n", "agents", "launch", "auto");
  REQUIRE(d);
  CHECK(*d == "[agents]\nlaunch = \"auto\"\n# mode = \"api\"\n# the rest\n");
  // An example after an empty line is about another section: the key stays with the settings.
  auto e = set_config_value("[models.strong]\nmodel = \"m\"\n\n# Example:\n# effort = \"high\"\n", "models.strong", "effort", "low");
  REQUIRE(e);
  CHECK(*e == "[models.strong]\nmodel = \"m\"\neffort = \"low\"\n\n# Example:\n# effort = \"high\"\n");
}

TEST_CASE("config: [project] run_command, written with quotes and read back (ADR 0037)") {
  auto t = set_config_value("[project]\nbuild_dir = \"build\"\n", "project", "run_command", R"(build/game --name "Player 1")");
  REQUIRE(t);
  Config cfg;
  REQUIRE(apply_config_text(cfg, *t, "k.toml"));
  CHECK(cfg.run_command == R"(build/game --name "Player 1")");
  CHECK(cfg.build_dir == "build");
  CHECK(Config{}.run_command.empty());
}

TEST_CASE("text: to_ident makes KSL identifiers from C++ and file names") {
  CHECK(to_ident("ResolveCollision") == "resolve_collision");
  CHECK(to_ident("Update") == "update");
  CHECK(to_ident("getPosition") == "get_position");
  CHECK(to_ident("HTTPServer") == "http_server");
  CHECK(to_ident("ScreenToWorld") == "screen_to_world");
  CHECK(to_ident("audio_manager") == "audio_manager");
  CHECK(to_ident("2d-math") == "x2d_math");
  CHECK(to_ident("glibc_compat") == "glibc_compat");
  CHECK(to_ident("Vec2") == "vec2");
  CHECK(to_ident("__x__") == "x");
  CHECK(to_ident("") == "");
  CHECK(is_ident(to_ident("Draw_UI")));
}

TEST_CASE("cancel: process flag and per-thread scopes (ADR 0019)") {
  reset_cancel();
  CHECK_FALSE(cancelled());
  bool stop = false;
  {
    CancelScope outer([&] { return stop; });
    CHECK_FALSE(cancelled());
    {
      CancelScope inner([] { return false; });
      stop = true;
      CHECK(cancelled());  // an outer scope counts inside an inner one
    }
    stop = false;
    CHECK_FALSE(cancelled());
    bool other_thread = true;
    std::thread([&] {
      stop = true;
      other_thread = cancelled();  // scopes belong to their thread
    }).join();
    CHECK_FALSE(other_thread);
    CHECK(cancelled());
  }
  CHECK_FALSE(cancelled());
  request_cancel();
  CHECK(cancel_requested());
  CHECK(cancelled());
  reset_cancel();
  CHECK_FALSE(cancelled());
}

TEST_CASE("config: [agents] mode picks the model maps of that mode, both are kept (ADR 0024)") {
  Config c;
  REQUIRE(apply_config_text(c, R"(
[levels]
1 = "deepseek_flash"
[roles]
orchestrator = "deepseek"
[routing]
escalate = ["deepseek_flash", "deepseek"]
[mcp.levels]
1 = "cheap"
[mcp.roles]
orchestrator = "strong"
[mcp.blocks]
"game.flow" = "medium"
[mcp.routing]
escalate = ["cheap", "medium", "strong"]
)",
                            "karkas.toml"));
  CHECK(c.agents_mode == "api");
  CHECK(c.levels.at(1) == "deepseek_flash");
  CHECK(c.roles.at("orchestrator") == "deepseek");
  CHECK(c.escalate == std::vector<std::string>{"deepseek_flash", "deepseek"});
  CHECK(c.map_section("levels") == "levels");
  CHECK(c.mcp_maps.levels.at(1) == "cheap");
  // The project file switches the mode: the MCP maps become the active ones.
  REQUIRE(apply_config_text(c, "[agents]\nmode = \"mcp\"\n", "karkas.toml"));
  CHECK(c.mcp());
  CHECK(c.levels.at(1) == "cheap");
  CHECK(c.roles.at("orchestrator") == "strong");
  CHECK(c.roles.at("navigator") == "medium");  // a role the MCP maps leave out keeps its default
  CHECK(c.block_tiers.at("game.flow") == "medium");
  CHECK(c.escalate == std::vector<std::string>{"cheap", "medium", "strong"});
  CHECK(c.api_maps.levels.at(1) == "deepseek_flash");  // the API maps stay for the switch back
  CHECK(c.map_section("levels") == "mcp.levels");
  CHECK(c.pin("game.flow").tier == "medium");
  Config bad;
  CHECK_FALSE(apply_config_text(bad, "[agents]\nmode = \"sampling\"\n", "karkas.toml"));
  // The GUI writes the maps of a mode into its own section.
  auto text = set_config_value("[agents]\nmode = \"mcp\"\n", "mcp.levels", "2", std::string("cheap"));
  REQUIRE(text);
  CHECK(contains(*text, "[mcp.levels]\n2 = \"cheap\""));
}

TEST_CASE("config: the client of the agents' turns starts by itself unless a file says otherwise (ADR 0075)") {
  kk::test::TempDir d{"launch_default"};
  setenv("XDG_CONFIG_HOME", (d.path() / "user").string().c_str(), 1);
  auto with = [&](const std::string& line) {
    kk::test::write(d / "karkas.toml", "[agents]\nmode = \"mcp\"\n" + line);
    auto c = load_config(d.path());
    REQUIRE(c);
    return c->mcp_launch;
  };
  CHECK(with("") == "auto");
  CHECK(with("launch = true\n") == "auto");
  CHECK(with("launch = false\n").empty());
  CHECK(with("launch = \"on\"\n") == "auto");
  CHECK(with("launch = \"off\"\n").empty());
  CHECK(with("launch = \"\"\n").empty());  // how the choice "no" was written before
  CHECK(with("launch = \"claude\"\n") == "claude");
  CHECK(with("launch = \"agy\"\n") == "agy");
  // The user's own file counts for every project.
  kk::test::write(d / "user/karkas/config.toml", "[agents]\nlaunch = \"off\"\n");
  CHECK(with("").empty());
  CHECK(with("launch = \"auto\"\n") == "auto");
  unsetenv("XDG_CONFIG_HOME");
}

TEST_CASE("config: in mode mcp a tier nobody defined is the client's (ADR 0055, ADR 0086)") {
  Config c;
  c.models["cheap"] = {"openai_compat", "m", "", "", "auto", "", ""};
  CHECK_FALSE(c.role_tier("strong"));  // mode api: nothing to call
  CHECK(c.role_tier("cheap")->model == "m");
  c.agents_mode = "mcp";
  auto any = c.role_tier("strong");
  REQUIRE(any);
  CHECK(any->is_mcp());
  CHECK(any->mcp_client.empty());
  CHECK(any->model == "strong");  // a hint for the client
  c.mcp_client = "claude";
  auto own = c.role_tier("strong");
  REQUIRE(own);
  CHECK(own->bound_client() == "claude");
  CHECK(own->model.empty());  // Claude Code's default
  c.models["mcp_claude"] = {"mcp", "claude-sonnet-5-5", "", "", "auto", "", "claude"};
  CHECK(c.role_tier("medium")->model == "claude-sonnet-5-5");
  CHECK(c.role_tier("cheap")->model == "m");  // a defined one stays
}

TEST_CASE("config: [agents] client and generalized launch modes (ADR 0055)") {
  Config c;
  CHECK(c.mcp_client == "any");
  CHECK_FALSE(c.mcp_claude_only());
  REQUIRE(apply_config_text(c, R"(
[models.ds]
provider = "openai_compat"
model = "deepseek-reasoner"
base_url = "https://api.deepseek.com/v1"
[roles]
orchestrator = "ds"
[levels]
0 = "ds"
[agents]
mode = "mcp"
client = "any"
launch = "custom"
launch_template = "my-cli --mcp {mcp_config} --model {model} {prompt}"
)",
                            "karkas.toml"));
  CHECK(c.mcp_client == "any");
  CHECK(c.mcp_launch == "custom");
  CHECK(c.mcp_launch_template == "my-cli --mcp {mcp_config} --model {model} {prompt}");
  // Non-Claude project with client = "any": mcp_maps_from_api mirrors the API maps.
  auto fitted = mcp_maps_from_api(c);
  CHECK(fitted.roles.at("orchestrator") == "ds");
  CHECK(fitted.levels.at(0) == "ds");

  // client = "claude" restricts to Claude tiers.
  REQUIRE(apply_config_text(c, "[agents]\nclient = \"claude\"\n", "karkas.toml"));
  CHECK(c.mcp_claude_only());

  Config bad;
  CHECK_FALSE(apply_config_text(bad, "[agents]\nclient = \"unknown\"\n", "karkas.toml"));
  CHECK_FALSE(apply_config_text(bad, "[agents]\nlaunch = \"bogus\"\n", "karkas.toml"));
}
