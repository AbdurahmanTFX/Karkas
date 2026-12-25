// An accent colour out of a settings file: numbers for a shader, half as bright, written back.
#include <cstdio>
#include <initializer_list>

#include "colors.hpp"

int main() {
  for (const char* written : {"#ff8800", "#4af", "#20406080"}) {
    auto c = colors::from_bytes(colors::from_text(written));
    std::printf("%-9s  for the shader %.3f %.3f %.3f %.3f", written, c.r, c.g, c.b, c.a);
    c.r /= 2;
    c.g /= 2;
    c.b /= 2;
    std::printf("  half as bright %s\n", colors::to_text(colors::to_bytes(c)).c_str());
  }
}
