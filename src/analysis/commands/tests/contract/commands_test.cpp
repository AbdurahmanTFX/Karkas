// compile_commands.json: what the build of a project says of its files (docs/adr/0133).
#include <doctest/doctest.h>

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

std::vector<std::string> names(const std::vector<fs::path>& paths) {
  std::vector<std::string> out;
  for (const auto& p : paths) out.push_back(p.generic_string());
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
    for (const auto& p : order) sources.push_back({p, analysis::includes_in(test::read(d / p))});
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
  p.file("src/a.c", "#include <sys.h>\n#include SYS_MORE\n");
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
  const auto r = analysis::files_as_built(other / "way", p.cfg, {{"src/a.c", {"<a.h>"}}, {"inc/a.h", {}}});
  REQUIRE(r.contains("inc/a.h"));
  CHECK(r.at("inc/a.h").lang == "c");
}
#endif
