kk_block(PUBLIC_LIBS kk_imgui LIBS fmt::fmt Threads::Threads)
target_compile_definitions(kk_apps_gui_pages PRIVATE KARKAS_VERSION="${KARKAS_VERSION}")

# The reference of the window (docs/gui.md, ADR 0071): what the interface does not explain by itself.
kk_embed_binary(kk_apps_gui_pages gui_guides "${PROJECT_SOURCE_DIR}/docs/gui.md" "${PROJECT_SOURCE_DIR}/docs/gui.ru.md")
