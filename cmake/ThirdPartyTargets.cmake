# Own CMake targets for third-party sources whose CMakeLists are not used (18):
# tree-sitter-cpp grammar, Dear ImGui (docking), imgui-node-editor, ImGuiColorTextEdit.
# They are built once as static libraries without Karkas warnings.

add_library(kk_ts_cpp STATIC
  "${tree_sitter_cpp_SOURCE_DIR}/src/parser.c"
  "${tree_sitter_cpp_SOURCE_DIR}/src/scanner.c")
target_include_directories(kk_ts_cpp PRIVATE "${tree_sitter_cpp_SOURCE_DIR}/src")
set_target_properties(kk_ts_cpp PROPERTIES C_STANDARD 11 POSITION_INDEPENDENT_CODE ON)
target_compile_options(kk_ts_cpp PRIVATE -w -O2)
target_link_libraries(kk_ts_cpp PUBLIC kk_tree_sitter)

add_library(kk_monocypher STATIC
  "${monocypher_SOURCE_DIR}/src/monocypher.c"
  "${monocypher_SOURCE_DIR}/src/optional/monocypher-ed25519.c")
target_include_directories(kk_monocypher SYSTEM PUBLIC "${monocypher_SOURCE_DIR}/src" "${monocypher_SOURCE_DIR}/src/optional")
set_target_properties(kk_monocypher PROPERTIES C_STANDARD 99 POSITION_INDEPENDENT_CODE ON)
target_compile_options(kk_monocypher PRIVATE -w -O2)

# The grammars of TypeScript, TSX, Rust and Java (docs/adr/0067), one library for the four.
add_library(kk_ts_more STATIC
  "${tree_sitter_typescript_SOURCE_DIR}/typescript/src/parser.c"
  "${tree_sitter_typescript_SOURCE_DIR}/typescript/src/scanner.c"
  "${tree_sitter_typescript_SOURCE_DIR}/tsx/src/parser.c"
  "${tree_sitter_typescript_SOURCE_DIR}/tsx/src/scanner.c"
  "${tree_sitter_rust_SOURCE_DIR}/src/parser.c"
  "${tree_sitter_rust_SOURCE_DIR}/src/scanner.c"
  "${tree_sitter_java_SOURCE_DIR}/src/parser.c")
# Each parser.c includes "tree_sitter/parser.h" from its own src folder: per file include paths.
foreach(_g typescript/src tsx/src)
  set_source_files_properties("${tree_sitter_typescript_SOURCE_DIR}/${_g}/parser.c" "${tree_sitter_typescript_SOURCE_DIR}/${_g}/scanner.c"
    PROPERTIES INCLUDE_DIRECTORIES "${tree_sitter_typescript_SOURCE_DIR}/${_g}")
endforeach()
set_source_files_properties("${tree_sitter_rust_SOURCE_DIR}/src/parser.c" "${tree_sitter_rust_SOURCE_DIR}/src/scanner.c"
  PROPERTIES INCLUDE_DIRECTORIES "${tree_sitter_rust_SOURCE_DIR}/src")
set_source_files_properties("${tree_sitter_java_SOURCE_DIR}/src/parser.c" PROPERTIES INCLUDE_DIRECTORIES "${tree_sitter_java_SOURCE_DIR}/src")
set_target_properties(kk_ts_more PROPERTIES C_STANDARD 11 POSITION_INDEPENDENT_CODE ON)
target_compile_options(kk_ts_more PRIVATE -w -O2)
target_link_libraries(kk_ts_more PUBLIC kk_tree_sitter)

if(KARKAS_GUI)
  set(_imgui "${imgui_SOURCE_DIR}")
  add_library(kk_imgui STATIC
    "${_imgui}/imgui.cpp" "${_imgui}/imgui_draw.cpp" "${_imgui}/imgui_tables.cpp"
    "${_imgui}/imgui_widgets.cpp" "${_imgui}/imgui_demo.cpp"
    "${_imgui}/misc/cpp/imgui_stdlib.cpp"
    "${_imgui}/backends/imgui_impl_glfw.cpp" "${_imgui}/backends/imgui_impl_opengl3.cpp")
  target_include_directories(kk_imgui SYSTEM PUBLIC "${_imgui}" "${_imgui}/backends" "${_imgui}/misc/cpp")
  target_link_libraries(kk_imgui PUBLIC glfw OpenGL::GL)
  target_compile_options(kk_imgui PRIVATE -w)

  set(_ned "${imgui_node_editor_SOURCE_DIR}")
  add_library(kk_imgui_node_editor STATIC
    "${_ned}/imgui_node_editor.cpp" "${_ned}/imgui_node_editor_api.cpp"
    "${_ned}/imgui_canvas.cpp" "${_ned}/crude_json.cpp")
  target_include_directories(kk_imgui_node_editor SYSTEM PUBLIC "${_ned}")
  target_link_libraries(kk_imgui_node_editor PUBLIC kk_imgui)
  target_compile_options(kk_imgui_node_editor PRIVATE -w)

  set(_cte "${imgui_color_text_edit_SOURCE_DIR}")
  add_library(kk_imgui_text_edit STATIC "${_cte}/TextEditor.cpp")
  target_include_directories(kk_imgui_text_edit SYSTEM PUBLIC "${_cte}")
  target_link_libraries(kk_imgui_text_edit PUBLIC kk_imgui)
  target_compile_options(kk_imgui_text_edit PRIVATE -w)

  # stb_image (docs/adr/0041): PNG, JPEG, GIF and BMP from memory.
  add_library(kk_stb_image STATIC "${CMAKE_SOURCE_DIR}/cmake/kk_stb_image.c")
  target_include_directories(kk_stb_image SYSTEM PUBLIC "${KK_STB_INCLUDE_DIR}")
  target_compile_options(kk_stb_image PRIVATE -w)
endif()
