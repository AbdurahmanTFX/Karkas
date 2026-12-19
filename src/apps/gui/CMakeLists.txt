kk_program(karkas-gui LIBS kk_imgui kk_imgui_node_editor kk_imgui_text_edit kk_stb_image kk_vterm spdlog::spdlog Threads::Threads
                      nlohmann_json::nlohmann_json)
target_compile_definitions(karkas-gui PRIVATE KARKAS_VERSION="${KARKAS_VERSION}")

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

# What needs no window.
if(KARKAS_TESTS)
  file(GLOB tests CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/*/*.cpp")
  set(tested "")
  foreach(f i18n settings anim corners keys cleared chat chat_view wrapped_text palette feed cursors run image_decode png pty terminal project_info)
    list(APPEND tested "${CMAKE_CURRENT_SOURCE_DIR}/src/${f}.cpp")
  endforeach()
  kk_block_links(links)
  kk_tests(apps.gui SOURCES ${tests} ${tested} LIBS ${links} nlohmann_json::nlohmann_json kk_imgui kk_stb_image kk_vterm Threads::Threads)
  target_include_directories(kk_apps_gui_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_compile_definitions(kk_apps_gui_tests PRIVATE KK_GUI_SRC="${CMAKE_CURRENT_SOURCE_DIR}/src")
endif()
