// Two saves; then the file is damaged, and the copy of the save before comes.
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>

#include "save_file.hpp"

int main() {
  const auto whole = [](const std::string& text) { return text.ends_with("end\n"); };
  const auto folder = std::filesystem::temp_directory_path() / ("save_file_example_" + std::to_string(std::random_device{}()));
  std::filesystem::create_directories(folder);
  const auto game = folder / "game.txt";
  std::printf("before the first save: %s\n", save_file::load(game) ? "a file" : "nothing");
  save_file::save(game, "level 1\nend\n");
  save_file::save(game, "level 2\nend\n");
  std::printf("saved: %.7s\n", save_file::load(game, whole).value_or("nothing").c_str());
  std::ofstream(game) << "level 3\n";  // another program stopped in the middle
  std::printf("damaged, so the copy: %.7s\n", save_file::load(game, whole).value_or("nothing").c_str());
  std::filesystem::remove_all(folder);
}
