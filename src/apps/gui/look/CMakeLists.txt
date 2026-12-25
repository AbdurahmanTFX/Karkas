kk_block(PUBLIC_LIBS kk_imgui LIBS fmt::fmt nlohmann_json::nlohmann_json)

# Inter and JetBrains Mono (ADR 0071): embedded, so the interface looks the same on every system.
set(fonts "${PROJECT_SOURCE_DIR}/assets/fonts")
kk_embed_binary(kk_apps_gui_look ui_fonts "${fonts}/Inter-Regular.ttf" "${fonts}/Inter-Medium.ttf" "${fonts}/Inter-SemiBold.ttf"
                "${fonts}/JetBrainsMono-Regular.ttf")
