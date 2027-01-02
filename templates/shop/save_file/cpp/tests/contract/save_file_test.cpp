#include <doctest/doctest.h>

#include <fstream>
#include <random>
#include <string>

#include "save_file.hpp"

namespace {

namespace fs = std::filesystem;

// A folder nobody else has: the cases may run at the same time, each in a program of its own.
fs::path own_folder() {
  auto dir = fs::temp_directory_path() / ("save_file_test_" + std::to_string(std::random_device{}()));
  fs::create_directories(dir);
  return dir;
}

struct Bench {
  fs::path dir = own_folder();
  fs::path path = dir / "notes.txt";
  ~Bench() { fs::remove_all(dir); }

  int files() const { return static_cast<int>(std::distance(fs::directory_iterator(dir), fs::directory_iterator())); }
};

bool whole(const std::string& text) { return text.ends_with("."); }

}  // namespace

TEST_CASE("save_file.G1 what was saved is read again") {
  Bench b;
  const std::string text("a\r\n\0Я\x1a b", 10);
  CHECK(save_file::save(b.path, text));
  CHECK(save_file::load(b.path) == text);
  CHECK(save_file::save(b.path, ""));
  CHECK(save_file::load(b.path) == "");
}

TEST_CASE("save_file.G2 a save that fails leaves the file as it was") {
  Bench b;
  save_file::save(b.path, "old");
  fs::create_directories(b.path.string() + ".tmp");  // the text cannot be written aside
  CHECK_FALSE(save_file::save(b.path, "new"));
  CHECK(save_file::load(b.path) == "old");
  CHECK(fs::exists(b.path.string() + ".tmp"));
  CHECK_FALSE(save_file::save(b.dir / "no folder" / "x", "new"));
}

TEST_CASE("save_file.G2 nothing is left beside the file") {
  Bench b;
  save_file::save(b.path, "one");
  CHECK(b.files() == 1);
  save_file::save(b.path, "two");
  CHECK(b.files() == 2);  // with the copy
  fs::create_directories(b.dir / "folder" / "full");
  CHECK_FALSE(save_file::save(b.dir / "folder", "x"));  // it cannot be put in place
  CHECK_FALSE(fs::exists(b.dir / "folder.tmp"));
}

TEST_CASE("save_file.G3 a damaged file is read from its copy") {
  Bench b;
  save_file::save(b.path, "One.");
  save_file::save(b.path, "Two.");
  CHECK(save_file::load(b.path, whole) == "Two.");
  std::ofstream(b.path) << "Tw";
  CHECK(save_file::load(b.path, whole) == "One.");
  CHECK(save_file::load(b.path) == "Tw");
  fs::remove(b.path);
  CHECK(save_file::load(b.path) == "One.");
}

TEST_CASE("save_file.G3 an error of good is a no") {
  Bench b;
  save_file::save(b.path, "1");
  save_file::save(b.path, "one");
  CHECK(save_file::load(b.path, [](const std::string& text) { return std::stoi(text) == 1; }) == "1");
}

TEST_CASE("save_file.G3 a file nobody saved is no text") {
  Bench b;
  CHECK_FALSE(save_file::load(b.path));
  save_file::save(b.path, "bad");
  CHECK_FALSE(save_file::load(b.path, whole));
}
