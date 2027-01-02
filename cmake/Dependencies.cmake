# Third-party dependencies (section 18).
# Rule: system package first (find_package / pkg-config), otherwise FetchContent
# with a pinned version and hash. KARKAS_SYSTEM_DEPS=OFF forces FetchContent.

include(FetchContent)
set(FETCHCONTENT_QUIET ON)
if(NOT KARKAS_SYSTEM_DEPS)
  set(FETCHCONTENT_TRY_FIND_PACKAGE_MODE NEVER)
endif()
cmake_policy(SET CMP0135 NEW)

# pkg-config only finds system packages: a build of pinned sources does without it (ADR 0074).
if(KARKAS_SYSTEM_DEPS OR KARKAS_GRAPHVIZ)
  find_package(PkgConfig REQUIRED)
endif()

# --- header-only / small libraries ------------------------------------------
FetchContent_Declare(nlohmann_json
  URL https://github.com/nlohmann/json/releases/download/v3.12.0/json.tar.xz
  URL_HASH SHA256=42f6e95cad6ec532fd372391373363b62a14af6d771056dbfc86160e6dfff7aa
  FIND_PACKAGE_ARGS 3.11 CONFIG)

FetchContent_Declare(doctest
  URL https://github.com/doctest/doctest/archive/refs/tags/v2.4.12.tar.gz
  URL_HASH SHA256=73381c7aa4dee704bd935609668cf41880ea7f19fa0504a200e13b74999c2d70
  FIND_PACKAGE_ARGS CONFIG)

FetchContent_Declare(CLI11
  URL https://github.com/CLIUtils/CLI11/archive/refs/tags/v2.5.0.tar.gz
  URL_HASH SHA256=17e02b4cddc2fa348e5dbdbb582c59a3486fa2b2433e70a0c3bacb871334fd55
  FIND_PACKAGE_ARGS 2.4 CONFIG)

FetchContent_Declare(tomlplusplus
  URL https://github.com/marzer/tomlplusplus/archive/refs/tags/v3.4.0.tar.gz
  URL_HASH SHA256=8517f65938a4faae9ccf8ebb36631a38c1cadfb5efa85d9a72e15b9e97d25155
  FIND_PACKAGE_ARGS 3.4 CONFIG)

FetchContent_Declare(fmt
  URL https://github.com/fmtlib/fmt/archive/refs/tags/11.2.0.tar.gz
  URL_HASH SHA256=bc23066d87ab3168f27cef3e97d545fa63314f5c79df5ea444d41d56f962c6af
  FIND_PACKAGE_ARGS CONFIG)

set(SPDLOG_FMT_EXTERNAL ON CACHE BOOL "" FORCE)
FetchContent_Declare(spdlog
  URL https://github.com/gabime/spdlog/archive/refs/tags/v1.15.3.tar.gz
  URL_HASH SHA256=15a04e69c222eb6c01094b5c7ff8a249b36bb22788d72519646fb85feb267e67
  FIND_PACKAGE_ARGS CONFIG)

set(REPROC++ ON CACHE BOOL "" FORCE)
set(REPROC_TEST OFF CACHE BOOL "" FORCE)
set(REPROC_EXAMPLES OFF CACHE BOOL "" FORCE)
set(REPROC_INSTALL OFF CACHE BOOL "" FORCE)
set(REPROC_WARNINGS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(reproc
  URL https://github.com/DaanDeMeyer/reproc/archive/refs/tags/v14.2.5.tar.gz
  URL_HASH SHA256=69467be0cfc80734b821c54ada263c8f1439f964314063f76b7cf256c3dc7ee8
  FIND_PACKAGE_ARGS NAMES reproc++ CONFIG)

FetchContent_MakeAvailable(nlohmann_json doctest CLI11 tomlplusplus fmt spdlog reproc)

foreach(_t reproc reproc++)
  if(TARGET ${_t})
    get_target_property(_aliased ${_t} ALIASED_TARGET)
    if(NOT _aliased)
      set_target_properties(${_t} PROPERTIES SYSTEM TRUE)
    endif()
  endif()
endforeach()
if(TARGET reproc++ AND NOT TARGET reproc++::reproc++)
  add_library(reproc++::reproc++ ALIAS reproc++)
endif()
if(NOT TARGET reproc++::reproc++ AND TARGET reproc++)
  add_library(reproc++::reproc++ ALIAS reproc++)
endif()

# doctest.cmake (doctest_discover_tests) and the header directory that Karkas
# hands to generated target projects (so they build offline).
if(doctest_SOURCE_DIR)
  list(APPEND CMAKE_MODULE_PATH "${doctest_SOURCE_DIR}/scripts/cmake")
  set(KK_DOCTEST_INCLUDE_DIR "${doctest_SOURCE_DIR}")
else()
  list(APPEND CMAKE_MODULE_PATH "${doctest_DIR}")
  find_path(KK_DOCTEST_INCLUDE_DIR doctest/doctest.h)
endif()
include(doctest)

# --- system libraries ---------------------------------------------------------
# Windows has neither SQLite nor libcurl: both are built from pinned sources there (docs/adr/0046) —
# SQLite's amalgamation with FTS5, libcurl static with Schannel (the TLS of Windows), HTTP(S) only.
if(WIN32)
  FetchContent_Declare(sqlite_amalgamation
    URL https://www.sqlite.org/2025/sqlite-amalgamation-3500400.zip
    URL_HASH SHA256=1d3049dd0f830a025a53105fc79fd2ab9431aea99e137809d064d8ee8356b032
    SOURCE_SUBDIR kk-populate-only)
  FetchContent_MakeAvailable(sqlite_amalgamation)
  add_library(kk_sqlite3 STATIC "${sqlite_amalgamation_SOURCE_DIR}/sqlite3.c")
  target_include_directories(kk_sqlite3 SYSTEM PUBLIC "${sqlite_amalgamation_SOURCE_DIR}")
  target_compile_definitions(kk_sqlite3 PRIVATE SQLITE_ENABLE_FTS5 SQLITE_THREADSAFE=1)
  target_compile_options(kk_sqlite3 PRIVATE -w)
  set(KK_SQLITE_TARGET kk_sqlite3)

  set(BUILD_CURL_EXE OFF CACHE BOOL "" FORCE)
  set(BUILD_STATIC_LIBS ON CACHE BOOL "" FORCE)
  set(BUILD_LIBCURL_DOCS OFF CACHE BOOL "" FORCE)
  set(BUILD_MISC_DOCS OFF CACHE BOOL "" FORCE)
  set(ENABLE_CURL_MANUAL OFF CACHE BOOL "" FORCE)
  set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(CURL_DISABLE_INSTALL ON CACHE BOOL "" FORCE)
  set(CURL_USE_SCHANNEL ON CACHE BOOL "" FORCE)
  set(CURL_USE_OPENSSL OFF CACHE BOOL "" FORCE)
  set(CURL_USE_LIBPSL OFF CACHE BOOL "" FORCE)
  set(CURL_USE_LIBSSH2 OFF CACHE BOOL "" FORCE)
  set(CURL_ZLIB OFF CACHE STRING "" FORCE)
  set(CURL_BROTLI OFF CACHE STRING "" FORCE)
  set(CURL_ZSTD OFF CACHE STRING "" FORCE)
  set(USE_NGHTTP2 OFF CACHE BOOL "" FORCE)
  set(USE_LIBIDN2 OFF CACHE BOOL "" FORCE)
  set(USE_WIN32_IDN ON CACHE BOOL "" FORCE)
  set(HTTP_ONLY ON CACHE BOOL "" FORCE)
  set(CURL_DISABLE_LDAP ON CACHE BOOL "" FORCE)
  set(ENABLE_UNICODE ON CACHE BOOL "" FORCE)
  set(CURL_WERROR OFF CACHE BOOL "" FORCE)
  set(PICKY_COMPILER OFF CACHE BOOL "" FORCE)
  set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(curl
    URL https://github.com/curl/curl/releases/download/curl-8_15_0/curl-8.15.0.tar.xz
    URL_HASH SHA256=6cd0a8a5b126ddfda61c94dc2c3fc53481ba7a35461cf7c5ab66aa9d6775b609)
  set(_kk_shared ${BUILD_SHARED_LIBS})
  set(BUILD_SHARED_LIBS OFF)
  FetchContent_MakeAvailable(curl)
  set(BUILD_SHARED_LIBS ${_kk_shared})
else()
  find_package(SQLite3 REQUIRED)
  if(TARGET SQLite3::SQLite3)
    set(KK_SQLITE_TARGET SQLite3::SQLite3)
  else()
    set(KK_SQLITE_TARGET SQLite::SQLite3)
  endif()
  find_package(CURL REQUIRED)
endif()
find_package(Threads REQUIRED)

# xxHash (xxh3) ---------------------------------------------------------------
add_library(kk_xxhash INTERFACE)
if(KARKAS_SYSTEM_DEPS)
  pkg_check_modules(XXHASH IMPORTED_TARGET libxxhash)
endif()
if(XXHASH_FOUND AND KARKAS_SYSTEM_DEPS)
  target_link_libraries(kk_xxhash INTERFACE PkgConfig::XXHASH)
else()
  FetchContent_Declare(xxhash
    URL https://github.com/Cyan4973/xxHash/archive/refs/tags/v0.8.3.tar.gz
    URL_HASH SHA256=aae608dfe8213dfd05d909a57718ef82f30722c392344583d3f39050c7f29a80
    SOURCE_SUBDIR kk-populate-only)
  FetchContent_MakeAvailable(xxhash)
  target_include_directories(kk_xxhash SYSTEM INTERFACE "${xxhash_SOURCE_DIR}")
  target_compile_definitions(kk_xxhash INTERFACE XXH_INLINE_ALL)
endif()

# Monocypher (Ed25519: the signature of the library of blocks, docs/adr/0105) -----
# Taken from its source everywhere: two C files, and the same ones for whoever builds Karkas.
FetchContent_Declare(monocypher
  URL https://github.com/LoupVaillant/Monocypher/releases/download/4.0.2/monocypher-4.0.2.tar.gz
  URL_HASH SHA256=38d07179738c0c90677dba3ceb7a7b8496bcfea758ba1a53e803fed30ae0879c
  SOURCE_SUBDIR kk-populate-only)
FetchContent_MakeAvailable(monocypher)

# tree-sitter runtime -----------------------------------------------------------
add_library(kk_tree_sitter INTERFACE)
if(KARKAS_SYSTEM_DEPS)
  pkg_check_modules(TREE_SITTER IMPORTED_TARGET tree-sitter)
endif()
if(TREE_SITTER_FOUND AND KARKAS_SYSTEM_DEPS)
  target_link_libraries(kk_tree_sitter INTERFACE PkgConfig::TREE_SITTER)
else()
  FetchContent_Declare(tree_sitter
    URL https://github.com/tree-sitter/tree-sitter/archive/refs/tags/v0.25.10.tar.gz
    URL_HASH SHA256=ad5040537537012b16ef6e1210a572b927c7cdc2b99d1ee88d44a7dcdc3ff44c
    SOURCE_SUBDIR kk-populate-only)
  FetchContent_MakeAvailable(tree_sitter)
  add_library(kk_tree_sitter_rt STATIC "${tree_sitter_SOURCE_DIR}/lib/src/lib.c")
  target_include_directories(kk_tree_sitter_rt SYSTEM PUBLIC "${tree_sitter_SOURCE_DIR}/lib/include"
                                               PRIVATE "${tree_sitter_SOURCE_DIR}/lib/src")
  set_target_properties(kk_tree_sitter_rt PROPERTIES C_STANDARD 11 POSITION_INDEPENDENT_CODE ON)
  target_compile_options(kk_tree_sitter_rt PRIVATE -w)
  target_link_libraries(kk_tree_sitter INTERFACE kk_tree_sitter_rt)
endif()

# tree-sitter-cpp grammar: always our own target (ThirdPartyTargets.cmake).
FetchContent_Declare(tree_sitter_cpp
  URL https://github.com/tree-sitter/tree-sitter-cpp/archive/refs/tags/v0.23.4.tar.gz
  URL_HASH SHA256=7a2c55afe3028f4105f25762ea58cc16537d1f5a1dcd9cca90410b3cd5d46051
    SOURCE_SUBDIR kk-populate-only)
FetchContent_MakeAvailable(tree_sitter_cpp)

# Grammars of TypeScript (and TSX), Rust and Java for their facts (docs/adr/0067): MIT, pinned by hash.
FetchContent_Declare(tree_sitter_typescript
  URL https://github.com/tree-sitter/tree-sitter-typescript/archive/refs/tags/v0.23.2.tar.gz
  URL_HASH SHA256=2c4ce711ae8d1218a3b2f899189298159d672870b5b34dff5d937bed2f3e8983
  SOURCE_SUBDIR kk-populate-only)
FetchContent_Declare(tree_sitter_rust
  URL https://github.com/tree-sitter/tree-sitter-rust/archive/refs/tags/v0.24.2.tar.gz
  URL_HASH SHA256=061e90a539a55a6aa65dceb0ad6425c50ab1a6e3e6d4ba430e2795ed4550f10e
  SOURCE_SUBDIR kk-populate-only)
FetchContent_Declare(tree_sitter_java
  URL https://github.com/tree-sitter/tree-sitter-java/archive/refs/tags/v0.23.5.tar.gz
  URL_HASH SHA256=cb199e0faae4b2c08425f88cbb51c1a9319612e7b96315a174a624db9bf3d9f0
  SOURCE_SUBDIR kk-populate-only)
FetchContent_MakeAvailable(tree_sitter_typescript tree_sitter_rust tree_sitter_java)

# Graphviz (cgraph, gvc) via pkg-config: optional. Without it kk_layout uses
# its built-in Sugiyama engine (see docs/adr/0002-layout-engine-fallback.md).
if(KARKAS_GRAPHVIZ)
  pkg_check_modules(GRAPHVIZ IMPORTED_TARGET libgvc libcgraph)
endif()
if(GRAPHVIZ_FOUND)
  message(STATUS "karkas: Graphviz found (${GRAPHVIZ_VERSION}), dot layout enabled")
else()
  message(STATUS "karkas: Graphviz not found, using the built-in Sugiyama layout")
endif()

# --- GUI ------------------------------------------------------------------------
# Pictures of Markdown notes (docs/adr/0041) and of a program that is looked at (docs/adr/0123): stb_image, one public-domain header. The system's
# (Arch: stb) when it is there, else a pinned commit.
find_path(KK_STB_INCLUDE_DIR stb_image.h PATH_SUFFIXES stb)
if(NOT KK_STB_INCLUDE_DIR)
  FetchContent_Declare(stb
    URL https://github.com/nothings/stb/archive/1da9ade1e66195252114f5da497f244704a6c58d.tar.gz
    URL_HASH SHA256=a7a4ea23658cf7ea7b2e7f7f499cb01bbd39d36b17eb4c08f988131405e5032a
    SOURCE_SUBDIR kk-populate-only)
  FetchContent_MakeAvailable(stb)
  set(KK_STB_INCLUDE_DIR "${stb_SOURCE_DIR}" CACHE PATH "stb headers" FORCE)
endif()

if(KARKAS_GUI)
  find_package(OpenGL REQUIRED)
  FetchContent_Declare(glfw3
    URL https://github.com/glfw/glfw/archive/refs/tags/3.4.tar.gz
    URL_HASH SHA256=c038d34200234d071fae9345bc455e4a8f2f544ab60150765d7704e08f3dac01
    FIND_PACKAGE_ARGS 3.4 CONFIG)
  set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
  set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
  FetchContent_MakeAvailable(glfw3)
  if(glfw3_SOURCE_DIR)
    include("${CMAKE_CURRENT_LIST_DIR}/PatchGlfwWayland.cmake")
    kk_patch_glfw_wayland("${glfw3_SOURCE_DIR}")
  endif()

  # Pinned compatible trio (14.1): ImGui docking 1.91.9b + imgui-node-editor
  # develop@27bcace + ImGuiColorTextEdit master@ca2f9f1.
  FetchContent_Declare(imgui
    URL https://github.com/ocornut/imgui/archive/refs/tags/v1.91.9b-docking.tar.gz
    URL_HASH SHA256=466fdef9b18de15f0bb6e288e3d00ffa3d82200ec458ce5e4f724a161d9528a5
    SOURCE_SUBDIR kk-populate-only)
  FetchContent_Declare(imgui_node_editor
    URL https://github.com/thedmd/imgui-node-editor/archive/27bcacec350a37db43e3afb8d37223237912577c.tar.gz
    URL_HASH SHA256=293cb219c0993e0c1ba0845875ce070a92c0652c24ee29bce40d3e56a214fced
    SOURCE_SUBDIR kk-populate-only)
  FetchContent_Declare(imgui_color_text_edit
    URL https://github.com/BalazsJako/ImGuiColorTextEdit/archive/ca2f9f1462e3b60e56351bc466acda448c5ea50d.tar.gz
    URL_HASH SHA256=ebfef53e45a6f58ab54060b056b3b3f59ff7b5c8305b5c50f79ade94d4c4efbd
    SOURCE_SUBDIR kk-populate-only)
  FetchContent_MakeAvailable(imgui)
  include("${CMAKE_CURRENT_LIST_DIR}/PatchImguiViewports.cmake")
  kk_patch_imgui_viewports("${imgui_SOURCE_DIR}")
  FetchContent_MakeAvailable(imgui_node_editor)
  FetchContent_MakeAvailable(imgui_color_text_edit)

  # The terminal of the bottom panel (docs/adr/0077): libvterm emulates the VT terminal. The system's when it is
  # there, else the pinned release built from its C files (the tarball has the generated encoding tables).
  add_library(kk_vterm INTERFACE)
  if(KARKAS_SYSTEM_DEPS)
    pkg_check_modules(VTERM IMPORTED_TARGET vterm>=0.3)
  endif()
  if(VTERM_FOUND AND KARKAS_SYSTEM_DEPS)
    target_link_libraries(kk_vterm INTERFACE PkgConfig::VTERM)
  else()
    FetchContent_Declare(libvterm
      URL https://launchpad.net/libvterm/trunk/v0.3/+download/libvterm-0.3.3.tar.gz
      URL_HASH SHA256=09156f43dd2128bd347cbeebe50d9a571d32c64e0cf18d211197946aff7226e0
      SOURCE_SUBDIR kk-populate-only)
    FetchContent_MakeAvailable(libvterm)
    add_library(kk_vterm_lib STATIC
      "${libvterm_SOURCE_DIR}/src/encoding.c" "${libvterm_SOURCE_DIR}/src/keyboard.c" "${libvterm_SOURCE_DIR}/src/mouse.c"
      "${libvterm_SOURCE_DIR}/src/parser.c" "${libvterm_SOURCE_DIR}/src/pen.c" "${libvterm_SOURCE_DIR}/src/screen.c"
      "${libvterm_SOURCE_DIR}/src/state.c" "${libvterm_SOURCE_DIR}/src/unicode.c" "${libvterm_SOURCE_DIR}/src/vterm.c")
    target_include_directories(kk_vterm_lib SYSTEM PUBLIC "${libvterm_SOURCE_DIR}/include")
    set_target_properties(kk_vterm_lib PROPERTIES C_STANDARD 99 POSITION_INDEPENDENT_CODE ON)
    target_compile_options(kk_vterm_lib PRIVATE -w)
    target_link_libraries(kk_vterm INTERFACE kk_vterm_lib)
  endif()
endif()
