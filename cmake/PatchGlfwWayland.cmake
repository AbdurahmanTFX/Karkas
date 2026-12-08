# Patches pinned GLFW 3.4 Wayland backend bugs when built from source (package-linux):
# 1. _glfwDestroyWindowWayland forgot to destroy window->wl.fractionalScale and
#    window->wl.scalingViewport (and clear dragFocus). When Dear ImGui multi-viewports
#    destroys a secondary popup/floating window, a queued wp_fractional_scale_v1.preferred_scale
#    event fires fractionalScaleHandlePreferredScale(freed_window), causing either SIGSEGV in
#    setContentAreaOpaque(NULL wl_surface) or glibc heap corruption ("chunks in smallbin corrupted").
# 2. _glfwPostEmptyEventWayland leaked the wl_callback proxy returned by wl_display_sync().

function(kk_patch_glfw_wayland glfw_source_dir)
  set(_wl_file "${glfw_source_dir}/src/wl_window.c")
  if(NOT EXISTS "${_wl_file}")
    return()
  endif()

  file(READ "${_wl_file}" _content)
  if(_content MATCHES "KARKAS_GLFW_WAYLAND_UAF_FIX")
    return()
  endif()

  set(_orig_opaque
"static void setContentAreaOpaque(_GLFWwindow* window)
{
    struct wl_region* region;")
  set(_new_opaque
"/* KARKAS_GLFW_WAYLAND_UAF_FIX */
static void setContentAreaOpaque(_GLFWwindow* window)
{
    struct wl_region* region;

    if (!window || !window->wl.surface)
        return;")

  set(_orig_fscale
"void fractionalScaleHandlePreferredScale(void* userData,
                                         struct wp_fractional_scale_v1* fractionalScale,
                                         uint32_t numerator)
{
    _GLFWwindow* window = userData;")
  set(_new_fscale
"void fractionalScaleHandlePreferredScale(void* userData,
                                         struct wp_fractional_scale_v1* fractionalScale,
                                         uint32_t numerator)
{
    _GLFWwindow* window = userData;

    if (!window || !window->wl.surface)
        return;")

  set(_orig_destroy_focus
"    if (window == _glfw.wl.keyboardFocus)
        _glfw.wl.keyboardFocus = NULL;")
  set(_new_destroy_focus
"    if (window == _glfw.wl.keyboardFocus)
        _glfw.wl.keyboardFocus = NULL;

    if (window == _glfw.wl.dragFocus)
        _glfw.wl.dragFocus = NULL;")

  set(_orig_destroy_surface
"    if (window->wl.surface)
        wl_surface_destroy(window->wl.surface);")
  set(_new_destroy_surface
"    if (window->wl.fractionalScale)
    {
        wp_fractional_scale_v1_destroy(window->wl.fractionalScale);
        window->wl.fractionalScale = NULL;
    }

    if (window->wl.scalingViewport)
    {
        wp_viewport_destroy(window->wl.scalingViewport);
        window->wl.scalingViewport = NULL;
    }

    if (window->wl.surface)
    {
        wl_surface_destroy(window->wl.surface);
        window->wl.surface = NULL;
    }")

  set(_orig_empty_ev
"void _glfwPostEmptyEventWayland(void)
{
    wl_display_sync(_glfw.wl.display);
    flushDisplay();
}")
  set(_new_empty_ev
"static void emptyEventCallbackDone(void* userData,
                                   struct wl_callback* callback,
                                   uint32_t time)
{
    (void) userData;
    (void) time;
    wl_callback_destroy(callback);
}

static const struct wl_callback_listener emptyEventCallbackListener =
{
    emptyEventCallbackDone,
};

void _glfwPostEmptyEventWayland(void)
{
    struct wl_callback* callback = wl_display_sync(_glfw.wl.display);
    if (callback)
        wl_callback_add_listener(callback, &emptyEventCallbackListener, NULL);
    flushDisplay();
}")

  foreach(_needle IN ITEMS _orig_opaque _orig_fscale _orig_destroy_focus _orig_destroy_surface _orig_empty_ev)
    string(FIND "${_content}" "${${_needle}}" _pos)
    if(_pos EQUAL -1)
      message(FATAL_ERROR "karkas: failed to locate ${_needle} while patching ${_wl_file}")
    endif()
  endforeach()

  string(REPLACE "${_orig_opaque}" "${_new_opaque}" _content "${_content}")
  string(REPLACE "${_orig_fscale}" "${_new_fscale}" _content "${_content}")
  string(REPLACE "${_orig_destroy_focus}" "${_new_destroy_focus}" _content "${_content}")
  string(REPLACE "${_orig_destroy_surface}" "${_new_destroy_surface}" _content "${_content}")
  string(REPLACE "${_orig_empty_ev}" "${_new_empty_ev}" _content "${_content}")

  file(WRITE "${_wl_file}" "${_content}")
  message(STATUS "karkas: patched GLFW 3.4 Wayland fractional-scale lifetime in ${_wl_file}")
endfunction()
