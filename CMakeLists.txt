cmake_minimum_required(VERSION 3.29)
project(karkas VERSION 0.5.2 LANGUAGES C CXX)
# The version shown by --version and in package names: PROJECT_VERSION plus a pre-release label
# ("-beta.1"); the label is empty for a release.
set(KARKAS_VERSION_LABEL "")
set(KARKAS_VERSION "${PROJECT_VERSION}${KARKAS_VERSION_LABEL}")
if(WIN32)
  enable_language(RC)  # icons, version and manifest of the .exe files (docs/adr/0046)
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)  # no C++ modules here: one process less per source file (ADR 0074)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(KARKAS_GUI "Build GUI" ON)
option(KARKAS_TESTS "Build tests" ON)
option(KARKAS_SANITIZERS "ASan + UBSan" OFF)
option(KARKAS_SYSTEM_DEPS "Prefer system packages" ON)
option(KARKAS_WERROR "Treat warnings as errors (CI only)" OFF)
option(KARKAS_CCACHE "Use ccache when available" ON)
option(KARKAS_MOLD "Use mold linker when available" ON)
option(KARKAS_LINK_COMPILE_COMMANDS "Symlink compile_commands.json into the source root" OFF)
option(KARKAS_STATIC_RUNTIME "Link the C++ runtime statically (packages, docs/adr/0046)" OFF)
option(KARKAS_GRAPHVIZ "Use Graphviz for the layout when it is installed" ON)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

# --- Faster builds on weak machines (19.4) ---------------------------------
if(KARKAS_CCACHE)
  find_program(KK_CCACHE ccache)
  if(KK_CCACHE)
    set(CMAKE_C_COMPILER_LAUNCHER "${KK_CCACHE}")
    set(CMAKE_CXX_COMPILER_LAUNCHER "${KK_CCACHE}")
  endif()
endif()
if(KARKAS_MOLD)
  find_program(KK_MOLD mold)
  if(KK_MOLD)
    set(CMAKE_LINKER_TYPE MOLD)
  else()
    message(STATUS "karkas: mold not found, using the default linker")
  endif()
endif()
set_property(GLOBAL APPEND PROPERTY JOB_POOLS link=1)
set(CMAKE_JOB_POOL_LINK link)

if(WIN32)
  # Windows 10 and newer; <windows.h> without min/max macros (docs/adr/0046).
  add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00 WINVER=0x0A00)
  if(MINGW)
    add_link_options(-Wl,--stack,8388608)  # as much as on Linux: with the usual 2 MB code nested 20000 deep ended the program
  endif()
endif()

if(KARKAS_STATIC_RUNTIME)
  if(MINGW)
    add_link_options(-static)  # one .exe: libstdc++, libgcc and winpthread inside
  else()
    add_link_options(-static-libstdc++ -static-libgcc)
  endif()
endif()

include(Warnings)
include(Sanitizers)
include(Dependencies)
include(ThirdPartyTargets)
include(KarkasBlocks)

if(KARKAS_TESTS)
  enable_testing()
endif()

# The program: one library per block of src/, linked by the cards (docs/adr/0094).
if(KARKAS_TESTS)
  add_subdirectory(tests/support)
endif()
add_subdirectory(src)
if(KARKAS_TESTS)
  add_subdirectory(tests/integration)
  add_subdirectory(tests/nodes)
endif()

include(Packaging)

if(KARKAS_LINK_COMPILE_COMMANDS)
  file(CREATE_LINK "${CMAKE_BINARY_DIR}/compile_commands.json"
       "${CMAKE_SOURCE_DIR}/compile_commands.json" SYMBOLIC)
endif()
