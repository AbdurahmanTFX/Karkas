// What a test command of karkas.toml starts: ctest alone, or something that runs the tests of other languages too (T-0022).
#include "../../src/commands.hpp"

#include <doctest/doctest.h>

#include <string>

#include "kk/test/support.hpp"

using namespace kk;

TEST_CASE("commands: ctest in any dress is ctest") {
  test::TempDir d{"ctest"};
  test::write(d / "gen.sh", "#!/bin/sh\n");
  test::write(d / "build/unit_tests", "\x7f" "ELF");
  for (const char* c :
       {"ctest", "ctest --preset dev", "ctest3 --test-dir build", "/usr/bin/ctest -j4", "\"C:/Program Files/CMake/bin/ctest.exe\"", "$CTEST", "ctest -j$(nproc)", "ctest # all the tests",
        "cd build && ctest --output-on-failure", "(cd build && ctest)", "cmake -S . -B build && cmake --build build && ctest --test-dir build", "make -C build && ctest --test-dir build",
        "mkdir -p test-results; cd build; cmake ..; make -j; ctest", "rc=0; ctest || rc=$?; exit $rc", "ctest --test-dir build || (cat build/Testing/Temporary/LastTest.log; false)",
        "cp tests/data.txt build && ctest", "ls build; ctest", "date; ctest", "ulimit -c 0; ctest", "trap 'rm -f x' EXIT; ctest", "unset X; ctest", "ctest; find . -name core -delete",
        "for i in 1 2; do ctest; done", "if ctest; then echo ok; fi", "[ -d build ] && ctest", "[[ -d build ]] && ctest", "case $X in a) ctest;; esac", "tests=1 ctest", "ctest \\\n --test-dir build",
        "ctest 2>&1 | sed 's/test/b/'", "ctest | awk '{print}'", "ctest -C \"Debug;Release\"", "ctest -E \"a|b\" > log.txt 2>&1", "QUIET=1 ctest &> log.txt",
        "timeout 50 ctest", "timeout -k 5 50s ctest", "nice -n 5 ctest", "xvfb-run -a ctest", "env CTEST_OUTPUT_ON_FAILURE=1 ctest", "sh -c \"cd build && ctest\"", "bash -lc \"ctest\"", "bash -ec \"cd build; ctest\"",
        "bash -e -o pipefail -c \"ctest | tee log\"", "docker run img ctest", "nix develop -c ctest", "nix-shell --run \"ctest\"", "conda run -n x ctest", "wine ctest.exe", "cmake -E chdir build ctest", "cmake -E env X=1 ctest",
        "cmake --workflow --preset dev", "cmake --build build --target test", "cmake --build build --target check", "cmake --build build --target all test", "cmake --build build -t test --parallel 4",
        "cmake --build build --target RUN_TESTS", "ninja -C build && ninja -C build test", "ninja -C build check", "make -C build test", "make test", "cd build && make -j 4 test",
        ". ./env.sh && ctest", "source venv/bin/activate; ctest", "./gen.sh && ctest", "python3 gen.py && ctest", "pip install -r tests/requirements.txt && ctest", "npm ci && ctest", "./build/unit_tests && ctest"}) {
    CHECK_MESSAGE(build::only_ctest(d.path(), c), c);
  }
}

TEST_CASE("commands: what runs other tests, or none of ctest, is the project's own") {
  test::TempDir d{"no_ctest"};
  test::write(d / "Makefile", "test:\n\tpytest\n");
  test::write(d / "all_tests", "#!/bin/sh\npytest\n");
  for (const char* c :
       {"", "./run_tests.sh", "ctest && pytest", "ctest && ./test_scripts.sh", "ctest; python3 tests.py", "ctest && python3 -m unittest", "ctest && python3 -B -m pytest -q", "ctest && ./all_tests",
        "./all.sh ctest", "tests/run.sh --with ctest", "npm test -- ctest", "ctest && npm run test:py", "ctest && poetry run pytest", "pytest -k ctest", "pytest tests/ctest", "cargo test ctest", "go test ./ctest",
        "tox -e ctest", "ctest && tox", "just ctest", "make test", "make -C . test", "ctest && make test", "make check", "bazel test //ctest", "docker run img sh -c \"ctest && pytest\"", "bash -c \"ctest\" && pytest",
        "bash -c \"ctest && pytest\"", "bash run.sh -c ctest", "bash tests.sh -c \"ctest\"", "ctest && bash tests.sh", "python -c \"import x; x.main()\" ctest", "echo ctest", "cat ctest", "rm -rf ctest", "cd ctest && make",
        "source ctest/env.sh", ". ./tests.sh && ctest", "uv run ctest_runner.py", "uvx nox -s ctest", "cmake -P run_tests.cmake && ctest", "cmake --build build && cmake --build build --target pytest", "ninja -C test",
        "cmake --build test", "cmake --build build --target test && pytest", "cmake --build build --target check test-python pytest test", "cmake --build build --target test python_tests", "ctest | xargs pytest"}) {
    CHECK_MESSAGE(!build::only_ctest(d.path(), c), c);
  }
  // The Makefile CMake wrote is not the project's own.
  test::write(d / "build/Makefile", "test:\n\tctest\n");
  test::write(d / "build/CMakeCache.txt", "");
  CHECK(build::only_ctest(d.path(), "make -C build test"));
  CHECK(build::only_ctest(d.path(), "cd build && make test"));
}
