kk_add_library(runner
  SOURCES src/build.cpp src/ctest.cpp src/log_lines.cpp src/process.cpp
  PUBLIC_DEPS kk_core
  PRIVATE_DEPS reproc++)

kk_add_tests(runner SOURCES tests/process_test.cpp tests/build_test.cpp tests/shell_test.cpp)
