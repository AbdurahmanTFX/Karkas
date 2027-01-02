// compile_commands.json: what the build of a project says of its files (docs/adr/0133).
#include <doctest/doctest.h>

#include <chrono>
#include <filesystem>
#include <map>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

#include "kk/analysis/commands.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/project/config.hpp"
#include "kk/test/support.hpp"

using namespace kk;
namespace fs = std::filesystem;

namespace {

analysis::Told told(const std::string& command, const std::string& file = "/p/src/a.c") { return analysis::told_by({"/p/build", analysis::split_words(command)}, file); }

// Without the letter of a drive: on Windows a folder written as /p/include lies on one.
std::vector<std::string> names(const std::vector<fs::path>& paths) {
  std::vector<std::string> out;
  for (const auto& p : paths) out.push_back("/" + p.relative_path().generic_string());
  return out;
}

using Names = std::vector<std::string>;

// A project on the disk with the commands of its build.
struct Built {
  test::TempDir d{"as_built"};
  project::Config cfg;
  nlohmann::json list = nlohmann::json::array();
  std::vector<std::string> order;

  void file(const std::string& path, const std::string& text) {
    test::write(d / path, text);
    order.push_back(path);
  }
  void compile(const std::string& path, const std::string& command) {
    list.push_back({{"directory", (d / "build").string()}, {"file", (d / path).string()}, {"command", command + " -c " + (d / path).string()}});
    test::write(d / "build/compile_commands.json", list.dump());
  }
  std::map<std::string, analysis::FileBuild> read() const {
    std::vector<analysis::Source> sources;
    for (const auto& p : order) sources.push_back({p, test::read(d / p)});
    return analysis::files_as_built(d.path(), cfg, sources);
  }
};

}  // namespace

TEST_CASE("commands: the language is what the compiler takes the file for") {
  const auto lang = [](const std::string& command, const std::string& file) { return told(command, file).lang; };
  CHECK(lang("/usr/bin/cc -c a.c", "/p/a.c") == "c");
  CHECK(lang("/usr/bin/gcc-13 -c a.cpp", "/p/a.cpp") == "cpp");
  CHECK(lang("/usr/bin/g++ -c a.c", "/p/a.c") == "cpp");
  CHECK(lang("ccache x86_64-w64-mingw32-g++-13.exe -c a.c", "/p/a.c") == "cpp");
  CHECK(lang("CCACHE_DIR=/tmp/x ccache clang -c a.c", "/p/a.c") == "c");
  CHECK(lang("g++ -x c -c a.c", "/p/a.c") == "c");
  CHECK(lang("gcc -xc++ -c a.c", "/p/a.c") == "cpp");
  CHECK(lang("gcc -std=c11 -c a.inc", "/p/a.inc") == "c");
  CHECK(lang("gcc -std=gnu++20 -c a.inc", "/p/a.inc") == "cpp");
  CHECK(lang("gcc -c a.inc", "/p/a.inc").empty());
  CHECK(lang("clang-cl /TP /c a.c", "/p/a.c") == "cpp");
  CHECK(lang("cl /c a.c", "/p/a.c") == "c");
  CHECK(lang("gcc -x assembler-with-cpp -c a.S", "/p/a.S").empty());
  CHECK(lang("", "/p/a.c").empty());
}

TEST_CASE("commands: what the name of a file says of its language") {
  for (const char* f : {"a.cpp", "a.CPP", "a.C", "a.H", "a.hh", "b/a.ipp", "a.x.hpp"}) CHECK_MESSAGE(analysis::language_by_name(f) == "cpp", f);
  CHECK(analysis::language_by_name("a.cpp/a.c") == "c");
  for (const char* f : {"a.h", "a", "", "cpp", "a.inc"}) CHECK_MESSAGE(analysis::language_by_name(f).empty(), f);
}

TEST_CASE("commands: folders stand in the order the compiler looks, macros as the last word says") {
  const auto t = told("g++ -isystem /sys -I../include -I /abs/inc -iquote q -idirafter /late -isystem/sys2 -DA -DB=2 -D C=\\\"c.h\\\" '-DF(x)=x' -DE= -UB -DG=1 -UG -DG=3 -include pre.h -o x.o -MF x.d -c ../src/a.c");
  CHECK(names(t.folders) == Names{"/p/include", "/abs/inc", "/sys", "/sys2", "/late"});
  CHECK(names(t.quoted) == Names{"/p/build/q"});
  CHECK(t.macros == std::map<std::string, std::string>{{"A", "1"}, {"C", "\"c.h\""}, {"E", ""}, {"G", "3"}});
  CHECK(t.undefined == std::set<std::string>{"B"});
  CHECK(names(t.forced) == Names{"/p/build/pre.h"});
  const auto m = told("cl.exe /I..\\\\inc /I /abs /external:I /ext /DX=1 /UY /FIpre.h /c a.cpp", "/p/a.cpp");
  CHECK(m.macros.contains("X"));
  CHECK(m.undefined.contains("Y"));
  CHECK(m.folders.size() == 3);
  CHECK(m.forced.size() == 1);
}

TEST_CASE("commands: what stands in an answer file counts") {
  test::TempDir d{"answers"};
  test::write(d / "inc.rsp", "-I/one -DTWO=2\n");
  const auto t = analysis::told_by({d.path(), {"g++", "@inc.rsp", "@gone.rsp", "-c", "a.cpp"}}, d / "a.cpp");
  CHECK(names(t.folders) == Names{"/one"});
  CHECK(t.macros.at("TWO") == "2");
  // One names another, an editor of Windows wrote it, and one names itself.
  test::write(d / "a.rsp", "-I/one\r\n@b.rsp\r\n-I/three\r\n@a.rsp\r\n");
  test::write(d / "b.rsp", "-I/two");
  CHECK(names(analysis::told_by({d.path(), {"g++", "@a.rsp", "-c", "a.cpp"}}, d / "a.cpp").folders).size() >= 3);
  CHECK(names(analysis::told_by({d.path(), {"g++", "@a.rsp", "-c", "a.cpp"}}, d / "a.cpp").folders)[1] == "/two");
}

TEST_CASE("commands: a folder that is as well one of the system stands among those only, and long words say the same as short ones") {
  CHECK(names(told("g++ -I/one -I/two -isystem /one -c a.cpp").folders) == Names{"/two", "/one"});
  const auto t = told("g++ --include-directory=/one --include-directory /two --define-macro=A=1 --undefine-macro B --include-directory-after=/late -c a.cpp");
  CHECK(names(t.folders) == Names{"/one", "/two", "/late"});
  CHECK(t.macros.at("A") == "1");
  CHECK(t.undefined.contains("B"));
}

TEST_CASE("commands: a broken list says nothing, a broken entry is left out") {
  for (const char* text : {"", "{}", "[", "null", "3", "\"x\""}) CHECK_FALSE(analysis::parse_compile_commands(text).has_value());
  const auto some = analysis::parse_compile_commands(
      R"([1, null, {}, {"file": 3, "directory": "/p", "command": "cc"}, {"file": "a.c", "directory": ["/p"], "command": "cc"}, {"file": "b.c", "directory": "/p"},
          {"file": "c.c", "directory": "/p", "command": 7}, {"file": "d.c", "directory": "/p", "arguments": [1, {}]}, {"file": "e.c", "directory": "/p", "arguments": ["cc", 1, "-c"]},
          {"file": "f.c", "directory": "/p", "command": "cc -c f.c", "output": 3}])");
  REQUIRE(some.has_value());
  CHECK(some->size() == 2);
  CHECK(some->at(base::normalize("/p/e.c")).argv == Names{"cc", "-c"});
}

TEST_CASE("commands: includes are found as they are written") {
  CHECK(analysis::includes_in("#include \"a.h\"\n  #  include <b/c.h> // x\n#include LIB_H\n#include_next <d.h>\n// #include \"no.h\"\nint include;\n#include\n#include \"open\n#include 3\n#if X\n#include \"e.h\"\r\n#endif") ==
        Names{"\"a.h\"", "<b/c.h>", "LIB_H", "<d.h>", "\"e.h\""});
}

TEST_CASE("commands: of several builds the list written last is taken") {
  test::TempDir d{"lists"};
  const auto at = [&](const std::string& name) { return d / "build" / name / "compile_commands.json"; };
  for (const std::string name : {"debug", "release", "old"}) test::write(at(name), "[]");
  const auto now = fs::last_write_time(at("debug"));
  for (const auto& [name, age] : std::map<std::string, int>{{"debug", 5}, {"release", 1}, {"old", 9}}) fs::last_write_time(at(name), now - std::chrono::hours(age));
  CHECK(analysis::find_compile_commands(d.path(), {}) == at("release"));
  fs::last_write_time(at("debug"), now);
  CHECK(analysis::find_compile_commands(d.path(), {}) == at("debug"));
  test::write(d / "build/compile_commands.json", "[]");
  fs::last_write_time(d / "build/compile_commands.json", now - std::chrono::hours(20));
  CHECK(analysis::find_compile_commands(d.path(), {}) == d / "build/compile_commands.json");
}

TEST_CASE("commands: an include in a comment is none") {
  CHECK(analysis::includes_in("/* #include \"a.h\"\n#include \"b.h\"\n */ #include \"c.h\"\n// /* no\n#include <d.h> /* \"here\"\n#include \"e.h\" */\n#include \"f/*.h\"\n#include <g.h>\n") ==
        Names{"\"c.h\"", "<d.h>", "\"f/*.h\"", "<g.h>"});
  CHECK(analysis::includes_in("const char* a = \"src/*.c\"; char q = '\"';\n#include \"b.h\"\nauto t = R\"x(\n#include \"no.h\"\n)\" \n)x\"; int n = 1'000;\n#include \"c.h\"\nint c = '/*';\n#include \"d.h\"") ==
        Names{"\"b.h\"", "\"c.h\"", "\"d.h\""});
}

TEST_CASE("as built: an include means the file the build finds first") {
  Built p;
  p.file("one/conf.h", "int one;\n");
  p.file("two/conf.h", "int two;\n");
  p.file("src/a.c", "#include \"conf.h\"\n#include <conf.h>\n#include <stdio.h>\n");
  p.file("src/b.c", "#include \"conf.h\"\n");
  p.file("own/conf.h", "int own;\n");
  p.file("own/c.c", "#include \"conf.h\"\n#include <conf.h>\n");
  p.file("src/late.c", "#include \"conf.h\"\n");  // written after the list was made
  p.compile("src/a.c", "cc -I../two -I../one");
  p.compile("src/b.c", "cc -I../one -I../two");
  p.compile("own/c.c", "cc -I../two");
  const auto r = p.read();
  CHECK(r.at("src/a.c").includes == std::map<std::string, Names>{{"\"conf.h\"", {"two/conf.h"}}, {"<conf.h>", {"two/conf.h"}}});
  CHECK(r.at("src/b.c").includes.at("\"conf.h\"") == Names{"one/conf.h"});
  CHECK(r.at("own/c.c").includes.at("\"conf.h\"") == Names{"own/conf.h"});
  CHECK(r.at("own/c.c").includes.at("<conf.h>") == Names{"two/conf.h"});
  CHECK_FALSE(r.contains("src/late.c"));
}

TEST_CASE("as built: a file outside of the project that is found first is said, one that is found nowhere is not") {
  Built p;
  test::write(p.d / "build/gen/lib/conf.h", "int made;\n");
  p.file("old/lib/conf.h", "int old;\n");
  p.file("src/a.c", "#include \"lib/conf.h\"\n");
  p.file("src/b.c", "#include \"lib/conf.h\"\n");
  p.file("src/up.c", "#include \"../old/lib/conf.h\"\n");
  p.compile("src/a.c", "cc -Igen -I../old");
  p.compile("src/b.c", "cc -Inowhere");
  p.compile("src/up.c", "cc");
  const auto r = p.read();
  CHECK(r.at("src/a.c").includes == std::map<std::string, Names>{{"\"lib/conf.h\"", {}}});
  CHECK(r.at("src/b.c").includes.empty());
  CHECK(r.at("src/up.c").includes.at("\"../old/lib/conf.h\"") == Names{"old/lib/conf.h"});
}

TEST_CASE("as built: a header is what includes it, through other headers and the branches of every #if") {
  Built p;
  p.file("inc/c.h", "#include \"deep.h\"\n");
  p.file("inc/deep.h", "int class;\n");
  p.file("inc/both.h", "int x;\n");
  p.file("inc/cpp.h", "int y;\n");
  p.file("inc/hidden.h", "int z;\n");
  p.file("inc/nobody.h", "int n;\n");
  p.file("src/a.c", "#include \"c.h\"\n#include \"both.h\"\n#ifdef NEVER\n#include \"hidden.h\"\n#endif\n");
  p.file("src/b.cpp", "#include \"cpp.h\"\n#include \"both.h\"\n");
  p.compile("src/a.c", "cc -I../inc");
  p.compile("src/b.cpp", "c++ -I../inc");
  const auto r = p.read();
  CHECK(r.at("inc/c.h").lang == "c");
  CHECK(r.at("inc/deep.h").lang == "c");
  CHECK(r.at("inc/c.h").includes.at("\"deep.h\"") == Names{"inc/deep.h"});
  CHECK(r.at("inc/cpp.h").lang == "cpp");
  CHECK(r.at("inc/hidden.h").lang == "c");
  CHECK_FALSE(r.contains("inc/both.h"));
  CHECK_FALSE(r.contains("inc/nobody.h"));
}

TEST_CASE("as built: a file the build makes brings those of the project that it includes, as a unity build does") {
  Built p;
  p.file("src/a.c", "#include <in.h>\n");
  p.file("src/b.c", "int b;\n");
  p.file("inc/in.h", "int in;\n");
  p.file("inc/shown.h", "int shown;\n");
  test::write(p.d / "build/unity_0.c", "#include \"" + (p.d / "src/a.c").generic_string() + "\"\n#include \"../src/b.c\"\n#include \"/gone/c.c\"\n");
  test::write(p.d / "build/moc.cpp", "#include <shown.h>\n#include <in.h>\n");
  p.compile("build/unity_0.c", "cc -I../inc");
  const auto one = p.read();
  CHECK(one.at("src/a.c").includes.at("<in.h>") == Names{"inc/in.h"});
  CHECK(one.at("src/b.c").lang == "c");
  CHECK(one.at("inc/in.h").lang == "c");
  p.compile("build/moc.cpp", "c++ -I../inc");
  const auto two = p.read();
  CHECK(two.at("inc/shown.h").lang == "cpp");
  CHECK_FALSE(two.contains("inc/in.h"));
}

TEST_CASE("as built: a file compiled in two ways has both, and only what they agree on is said") {
  Built p;
  p.file("win/sys.h", "int w;\n");
  p.file("unix/sys.h", "int u;\n");
  p.file("src/a.c", "#include <sys.h>\n#include SYS_MORE\nAPI int a(void) SAME { return 1; END\n");
  p.file("src/more.h", "int m;\n");
  p.compile("src/a.c", "cc -I../win -DAPI= -DEND=} -DSAME= -DN=3 '-DSYS_MORE=\"more.h\"'");
  p.compile("src/a.c", "c++ -I../unix -DAPI=x -DSAME= '-DSYS_MORE=\"more.h\"'");
  const auto r = p.read();
  const auto& a = r.at("src/a.c");
  CHECK(a.lang.empty());
  CHECK(a.includes.at("<sys.h>") == Names{"unix/sys.h", "win/sys.h"});
  CHECK(a.includes.at("\"more.h\"") == Names{"src/more.h"});
  CHECK(a.macros == std::map<std::string, std::string>{{"SAME", ""}, {"SYS_MORE", "\"more.h\""}});
}

TEST_CASE("as built: a macro is said only of a file that names it") {
  Built p;
  p.file("src/a.c", "#include \"a.h\"\nint API a(void);\n");
  p.file("src/b.c", "#include \"a.h\"\nint b; /* APIS */\n");
  p.file("src/a.h", "int a OPEN;\n");
  for (const std::string v : {"1", "2"}) {  // a commit, a time: another with each build
    p.list = nlohmann::json::array();
    for (const std::string f : {"a", "b"}) p.compile("src/" + f + ".c", "cc -DAPI= '-DOPEN={}' '-DSHA=\"" + v + "\"' '-DFILE_NAME=\"" + f + ".c\"'");
    const auto r = p.read();
    CHECK(r.at("src/a.c").macros == std::map<std::string, std::string>{{"API", ""}});
    CHECK(r.at("src/b.c").macros.empty());
    CHECK(r.at("src/a.h").macros == std::map<std::string, std::string>{{"OPEN", "{}"}});
  }
}

TEST_CASE("as built: a header is of what every command that reaches it says, a file of its own command") {
  Built p;
  p.file("src/a.c", "#include \"x.h\"\nint OWN a;\n");
  p.file("src/b.c", "#include \"x.h\"\nint OWN b;\n");
  p.file("src/x.h", "int OWN x BOTH;\n");
  p.compile("src/a.c", "cc -DOWN= -DBOTH=()");
  p.compile("src/b.c", "cc '-DOWN=()' '-DBOTH=()'");
  const auto r = p.read();
  CHECK(r.at("src/a.c").macros == std::map<std::string, std::string>{{"OWN", ""}});
  CHECK(r.at("src/b.c").macros == std::map<std::string, std::string>{{"OWN", "()"}});
  CHECK(r.at("src/x.h").macros == std::map<std::string, std::string>{{"BOTH", "()"}});
}

TEST_CASE("as built: a header that is C++ by its name stays so, though a C file names it in an #ifdef __cplusplus") {
  Built p;
  p.file("src/low.c", "#include \"low.h\"\n");
  p.file("src/low.h", "#ifdef __cplusplus\n#include \"low.hpp\"\n#endif\n");
  p.file("src/low.hpp", "class Low {};\n");
  p.compile("src/low.c", "cc");
  const auto r = p.read();
  CHECK(r.at("src/low.h").lang == "c");
  CHECK_FALSE(r.contains("src/low.hpp"));
}

TEST_CASE("as built: a header the build passes on is the header of the project") {
  // build/include/ring.hpp is what the files see: one that includes the real one, or a copy of it.
  for (const std::string how : {"passes on", "copy"}) {
    Built p;
    p.file("user/user.cpp", "#include \"ring.hpp\"\n#include <core/ring.hpp>\n#include \"conf.h\"\n");
    p.file("ring/include/ring.hpp", "int ring();\n");
    p.file("old/ring.hpp", "int old();\n");
    p.file("old/conf.h", "int of_old;\n");
    const std::string text = how == "copy" ? "int ring();\n" : "// made\n#include \"" + (p.d / "ring/include/ring.hpp").generic_string() + "\"\n";
    test::write(p.d / "build/include/ring.hpp", text);
    test::write(p.d / "build/include/core/ring.hpp", how == "copy" ? text : "#include \"../../../ring/include/ring.hpp\"\n");
    test::write(p.d / "build/include/conf.h", "int made;\n");  // another one of that name
    p.compile("user/user.cpp", "c++ -Iinclude -I../old");
    const auto r = p.read();
    CHECK_MESSAGE(r.at("user/user.cpp").includes.at("\"ring.hpp\"") == Names{"ring/include/ring.hpp"}, how);
    CHECK(r.at("user/user.cpp").includes.at("\"conf.h\"").empty());
    CHECK(r.at("ring/include/ring.hpp").lang == "cpp");
  }
  // It names one of the project only through another folder: nothing is said, it is read as without a list.
  Built p;
  p.file("user/user.cpp", "#include \"ring.hpp\"\n");
  p.file("ring/include/ring.hpp", "int ring();\n");
  test::write(p.d / "build/include/ring.hpp", "#include <core/ring.hpp>\n");
  p.compile("user/user.cpp", "c++ -Iinclude");
  CHECK_FALSE(p.read().at("user/user.cpp").includes.contains("\"ring.hpp\""));
}

TEST_CASE("as built: what is no file is not read, a folder with the name of a header is none") {
  Built p;
  p.file("src/a.c", "#include <in.h>\n");
  p.file("inc/in.h", "int in;\n");
  fs::create_directories(p.d / "odd/in.h");
  fs::create_directories(p.d / "build/unity.c");
  p.compile("src/a.c", "cc -I../odd -I../inc @../odd");
  p.compile("build/unity.c", "cc");
  CHECK(p.read().at("src/a.c").includes.at("<in.h>") == Names{"inc/in.h"});
#ifndef _WIN32
  p.compile("../../../../../../../../dev/zero", "cc @/dev/zero");  // has no end
  CHECK(p.read().at("src/a.c").lang == "c");
#endif
}

TEST_CASE("as built: a thousand commands that each have a macro of their own are read at once") {
  Built p;
  std::string all;
  for (int i = 0; i < 150; ++i) {
    const auto n = std::to_string(i);
    p.file("inc/h" + n + ".h", "#pragma once\n#include <h" + std::to_string(i + 1) + ".h>\n#include <h" + std::to_string((i * 7) % 150) + ".h>\n");
    all += "#include <h" + n + ".h>\n";
  }
  auto list = nlohmann::json::array();
  for (int i = 0; i < 1000; ++i) {
    const auto f = "src/f" + std::to_string(i) + ".c";
    p.file(f, all);
    list.push_back({{"directory", (p.d / "build").string()}, {"file", (p.d / f).string()}, {"command", "cc -I../inc '-DFILE_NAME=\"" + f + "\"' -c " + f}});
  }
  test::write(p.d / "build/compile_commands.json", list.dump());
  const auto from = std::chrono::steady_clock::now();
  const auto r = p.read();
  const auto took = std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count();
  CHECK(r.at("inc/h149.h").lang == "c");
  CHECK(took < 5.0);  // it was 20 times that
}

TEST_CASE("as built: no list, a broken one and one of another folder say nothing") {
  Built p;
  p.file("src/a.c", "int a;\n");
  CHECK(p.read().empty());
  test::write(p.d / "build/compile_commands.json", "[{\"file\": ");
  CHECK(p.read().empty());
  test::write(p.d / "build/compile_commands.json", R"([{"directory": "/elsewhere/build", "file": "/elsewhere/src/a.c", "command": "cc -c ../src/a.c"}])");
  CHECK(p.read().empty());
  p.compile("src/a.c", "cc");  // written anew: it is read again
  CHECK(p.read().at("src/a.c").lang == "c");
}

#ifndef _WIN32
TEST_CASE("as built: a project opened by a link is the same project") {
  Built p;
  p.file("src/a.c", "#include <a.h>\n");
  p.file("inc/a.h", "int a;\n");
  p.compile("src/a.c", "cc -I../inc");
  test::TempDir other{"by_link"};
  fs::create_directory_symlink(p.d.path(), other / "way");
  const auto r = analysis::files_as_built(other / "way", p.cfg, {{"src/a.c", "#include <a.h>\n"}, {"inc/a.h", "int a;\n"}});
  REQUIRE(r.contains("inc/a.h"));
  CHECK(r.at("inc/a.h").lang == "c");
}

TEST_CASE("as built: a folder or a file of the project that is a link is where the project has it") {
  test::TempDir away{"away"};
  test::write(away / "ring/include/ring.hpp", "int ring();\n");
  test::write(away / "ring/src/ring.cpp", "#include \"ring.hpp\"\n");
  Built p;
  fs::create_directories(p.d / "blocks");
  fs::create_directory_symlink(away / "ring", p.d / "blocks/ring");
  p.order = {"blocks/ring/include/ring.hpp", "blocks/ring/src/ring.cpp"};
  p.file("blocks/user/user.cpp", "#include \"ring.hpp\"\n#include \"shown.hpp\"\n");
  p.file("blocks/user/real.hpp", "int real;\n");
  p.file("old/shown.hpp", "int old;\n");
  p.file("inc/shown.hpp", "int shown;\n");
  fs::create_directories(p.d / "build/include");
  fs::create_symlink(p.d / "inc/shown.hpp", p.d / "build/include/shown.hpp");
  p.compile("blocks/user/user.cpp", "c++ -I../blocks/ring/include -Iinclude -I../old");
  p.compile("blocks/ring/src/ring.cpp", "c++ -I../blocks/ring/include");
  const auto r = p.read();
  CHECK(r.at("blocks/user/user.cpp").includes.at("\"ring.hpp\"") == Names{"blocks/ring/include/ring.hpp"});
  CHECK(r.at("blocks/user/user.cpp").includes.at("\"shown.hpp\"") == Names{"inc/shown.hpp"});
  CHECK(r.at("blocks/ring/src/ring.cpp").includes.at("\"ring.hpp\"") == Names{"blocks/ring/include/ring.hpp"});
}
#endif
