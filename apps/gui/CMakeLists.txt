add_executable(karkas-gui main.cpp worker.cpp ui.cpp png.cpp i18n.cpp settings.cpp script.cpp picker.cpp
                          theme.cpp icons.cpp widgets.cpp ui_shell.cpp ui_models.cpp cleared.cpp chat.cpp
                          ui_panels.cpp ui_chat.cpp feed.cpp cursors.cpp selectable.cpp canvas_fit.cpp
                          viewports.cpp ui_prototype.cpp run.cpp ui_run.cpp ui_notes.cpp markdown_view.cpp
                          markdown_lang.cpp ksl_lang.cpp images.cpp image_decode.cpp drop.cpp anim.cpp brand.cpp chat_view.cpp wrapped_text.cpp wrap_input.cpp
                          settings_pages.cpp start_page.cpp palette.cpp ui_header.cpp
                          settings_ui.cpp ui_settings.cpp corners.cpp keys.cpp pty.cpp terminal.cpp ui_terminal.cpp project_info.cpp ui_project.cpp)
target_link_libraries(karkas-gui PRIVATE kk_core kk_index kk_code kk_agents kk_layout kk_metrics
                      kk_imgui kk_imgui_node_editor kk_imgui_text_edit kk_stb_image kk_vterm spdlog::spdlog Threads::Threads
                      nlohmann_json::nlohmann_json)
target_compile_definitions(karkas-gui PRIVATE KARKAS_VERSION="${KARKAS_VERSION}")
kk_set_warnings(karkas-gui)

# The application icon in the window's title and task bar (ADR 0046): PNGs embedded, set through GLFW.
set(_kk_icons "")
foreach(s 16 32 48 64 128 256)
  list(APPEND _kk_icons "${PROJECT_SOURCE_DIR}/packaging/icons/karkas-${s}.png")
endforeach()
set(_kk_icon_src "${CMAKE_CURRENT_BINARY_DIR}/app_icon_data.cpp")
set(_kk_icon_list "${CMAKE_CURRENT_BINARY_DIR}/app_icon.list")
string(REPLACE ";" "\n" _kk_icons_text "${_kk_icons}")
file(CONFIGURE OUTPUT "${_kk_icon_list}" CONTENT "${_kk_icons_text}\n")
add_custom_command(OUTPUT "${_kk_icon_src}"
  COMMAND "${CMAKE_COMMAND}" "-DOUT=${_kk_icon_src}" -DNAME=app_icon_pngs "-DLIST=${_kk_icon_list}"
          -P "${PROJECT_SOURCE_DIR}/cmake/EmbedBinary.cmake"
  DEPENDS ${_kk_icons} "${_kk_icon_list}" "${PROJECT_SOURCE_DIR}/cmake/EmbedBinary.cmake"
  COMMENT "Embedding the Karkas icon")
target_sources(karkas-gui PRIVATE "${_kk_icon_src}")

# Inter and JetBrains Mono (ADR 0071): embedded, so the interface looks the same on every system.
set(_kk_fonts "${PROJECT_SOURCE_DIR}/assets/fonts/Inter-Regular.ttf" "${PROJECT_SOURCE_DIR}/assets/fonts/Inter-Medium.ttf"
              "${PROJECT_SOURCE_DIR}/assets/fonts/Inter-SemiBold.ttf" "${PROJECT_SOURCE_DIR}/assets/fonts/JetBrainsMono-Regular.ttf")
set(_kk_font_src "${CMAKE_CURRENT_BINARY_DIR}/ui_font_data.cpp")
set(_kk_font_list "${CMAKE_CURRENT_BINARY_DIR}/ui_fonts.list")
string(REPLACE ";" "\n" _kk_fonts_text "${_kk_fonts}")
file(CONFIGURE OUTPUT "${_kk_font_list}" CONTENT "${_kk_fonts_text}\n")
add_custom_command(OUTPUT "${_kk_font_src}"
  COMMAND "${CMAKE_COMMAND}" "-DOUT=${_kk_font_src}" -DNAME=ui_fonts "-DLIST=${_kk_font_list}"
          -P "${PROJECT_SOURCE_DIR}/cmake/EmbedBinary.cmake"
  DEPENDS ${_kk_fonts} "${_kk_font_list}" "${PROJECT_SOURCE_DIR}/cmake/EmbedBinary.cmake"
  COMMENT "Embedding the fonts of the interface")
target_sources(karkas-gui PRIVATE "${_kk_font_src}")

# The reference of the window (docs/gui.md, ADR 0071): what the interface does not explain by itself.
set(_kk_guides "${PROJECT_SOURCE_DIR}/docs/gui.md" "${PROJECT_SOURCE_DIR}/docs/gui.ru.md")
set(_kk_guide_src "${CMAKE_CURRENT_BINARY_DIR}/gui_guide_data.cpp")
set(_kk_guide_list "${CMAKE_CURRENT_BINARY_DIR}/gui_guides.list")
string(REPLACE ";" "\n" _kk_guides_text "${_kk_guides}")
file(CONFIGURE OUTPUT "${_kk_guide_list}" CONTENT "${_kk_guides_text}\n")
add_custom_command(OUTPUT "${_kk_guide_src}"
  COMMAND "${CMAKE_COMMAND}" "-DOUT=${_kk_guide_src}" -DNAME=gui_guides "-DLIST=${_kk_guide_list}"
          -P "${PROJECT_SOURCE_DIR}/cmake/EmbedBinary.cmake"
  DEPENDS ${_kk_guides} "${_kk_guide_list}" "${PROJECT_SOURCE_DIR}/cmake/EmbedBinary.cmake"
  COMMENT "Embedding the reference of the interface")
target_sources(karkas-gui PRIVATE "${_kk_guide_src}")

# Translations and settings (no window needed).
if(KARKAS_TESTS)
  add_executable(kk_gui_tests tests/i18n_test.cpp tests/dialog_fit_test.cpp tests/history_test.cpp tests/free_spot_test.cpp tests/dashes_test.cpp tests/terminal_test.cpp tests/cleared_test.cpp tests/chat_test.cpp tests/feed_test.cpp tests/cursors_test.cpp tests/run_test.cpp tests/image_test.cpp tests/anim_test.cpp tests/palette_test.cpp tests/chat_view_test.cpp tests/palette_search_test.cpp tests/corners_test.cpp tests/keys_test.cpp tests/popups_test.cpp tests/pace_test.cpp tests/project_info_test.cpp tests/markdown_view_test.cpp tests/schema_text_test.cpp tests/canvas_fit_test.cpp i18n.cpp settings.cpp anim.cpp corners.cpp keys.cpp
                            cleared.cpp chat.cpp chat_view.cpp wrapped_text.cpp palette.cpp feed.cpp cursors.cpp run.cpp image_decode.cpp png.cpp pty.cpp terminal.cpp project_info.cpp
                            markdown_view.cpp theme.cpp icons.cpp canvas_fit.cpp "${_kk_font_src}")
  target_include_directories(kk_gui_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(kk_gui_tests PRIVATE kk_core kk_index kk_code kk_llm kk_test_support nlohmann_json::nlohmann_json
                      kk_imgui kk_imgui_node_editor kk_stb_image kk_vterm Threads::Threads)
  target_compile_definitions(kk_gui_tests PRIVATE KK_GUI_SRC="${CMAKE_CURRENT_SOURCE_DIR}")
  kk_set_warnings(kk_gui_tests)
  kk_test_manifest(kk_gui_tests)
  doctest_discover_tests(kk_gui_tests TEST_PREFIX "gui/"
    PROPERTIES LABELS gui FAIL_REGULAR_EXPRESSION "test cases: *0 " WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
endif()
