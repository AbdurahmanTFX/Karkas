kk_program(karkas-gui LIBS kk_imgui fmt::fmt spdlog::spdlog Threads::Threads)
target_compile_definitions(karkas-gui PRIVATE KARKAS_VERSION="${KARKAS_VERSION}")
# One folder per program in the build tree (build/<preset>/src/apps/{cli,gui}), and the window finds karkas beside it.
set_target_properties(karkas-gui PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/src/apps/gui")

# The icon in the title and the task bar (ADR 0046): set through GLFW.
set(icons "")
foreach(size 16 32 48 64 128 256)
  list(APPEND icons "${PROJECT_SOURCE_DIR}/packaging/icons/karkas-${size}.png")
endforeach()
kk_embed_binary(karkas-gui app_icon_pngs ${icons})

# The command line is the program's contract: its reading is tested without a window.
if(KARKAS_TESTS)
  kk_tests(apps.gui.shell.program SOURCES tests/contract/options_test.cpp src/options.cpp LIBS kk_base_text)
  target_include_directories(kk_apps_gui_shell_program_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
endif()
