# Patches Dear ImGui 1.91.9b docking (docs/adr/0080). On Wayland every window of the desktop is placed by the
# compositor and Karkas gives ImGui positions of its own (viewports.cpp, ADR 0032). ImGui gives a popup, menu,
# combo list or tooltip that leaves the window it was opened in a window of the desktop of its own, and one in a
# window other than the main one never merges back: a tiling compositor (Hyprland, sway) showed every such menu
# as a new tile. With kk_imgui_stay_in_their_window set (viewports::init on Wayland) nothing leaves its window:
# 1. a popup or tooltip is placed inside the window that opened it, not on the monitor under the mouse;
# 2. its auto-fit size is no larger than that window (ImGui took the main window's size);
# 3. no window gets a window of the desktop of its own because it does not fit its host ("late create").
function(kk_patch_imgui_viewports imgui_source_dir)
  set(_file "${imgui_source_dir}/imgui.cpp")
  if(NOT EXISTS "${_file}")
    return()
  endif()
  file(READ "${_file}" _content)
  if(_content MATCHES "KARKAS_IMGUI_STAY_IN_THEIR_WINDOW")
    return()
  endif()

  set(_orig_decl
"// [SECTION] FORWARD DECLARATIONS
//-------------------------------------------------------------------------
")
  set(_new_decl
"// [SECTION] FORWARD DECLARATIONS
//-------------------------------------------------------------------------

// KARKAS_IMGUI_STAY_IN_THEIR_WINDOW (cmake/PatchImguiViewports.cmake, Karkas ADR 0080)
bool kk_imgui_stay_in_their_window = false;
")

  set(_orig_extend
"            else
                window->ViewportAllowPlatformMonitorExtend = window->Viewport->PlatformMonitor;
        }")
  set(_new_extend
"            else
                window->ViewportAllowPlatformMonitorExtend = window->Viewport->PlatformMonitor;
            if (kk_imgui_stay_in_their_window)
                window->ViewportAllowPlatformMonitorExtend = -1;
        }")

  set(_orig_fit
"            if (!window->ViewportOwned)
                size_max = ImGui::GetMainViewport()->WorkSize - style.DisplaySafeAreaPadding * 2.0f;")
  set(_new_fit
"            if (!window->ViewportOwned)
                size_max = (kk_imgui_stay_in_their_window && window->Viewport ? (ImGuiViewport*)window->Viewport : ImGui::GetMainViewport())->WorkSize - style.DisplaySafeAreaPadding * 2.0f;")

  set(_orig_late
"        if (window->ViewportAllowPlatformMonitorExtend >= 0 && !window->ViewportOwned && !(window->Viewport->Flags & ImGuiViewportFlags_IsMinimized))")
  set(_new_late
"        if (!kk_imgui_stay_in_their_window && window->ViewportAllowPlatformMonitorExtend >= 0 && !window->ViewportOwned && !(window->Viewport->Flags & ImGuiViewportFlags_IsMinimized))")

  foreach(_needle IN ITEMS _orig_decl _orig_extend _orig_fit _orig_late)
    string(FIND "${_content}" "${${_needle}}" _pos)
    if(_pos EQUAL -1)
      message(FATAL_ERROR "karkas: failed to locate ${_needle} while patching ${_file}")
    endif()
  endforeach()

  string(REPLACE "${_orig_decl}" "${_new_decl}" _content "${_content}")
  string(REPLACE "${_orig_extend}" "${_new_extend}" _content "${_content}")
  string(REPLACE "${_orig_fit}" "${_new_fit}" _content "${_content}")
  string(REPLACE "${_orig_late}" "${_new_late}" _content "${_content}")
  file(WRITE "${_file}" "${_content}")
endfunction()
