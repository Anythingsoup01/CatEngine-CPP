#include "cepch.h" // IWYU pragma: keep

#include <glad/glad.h>
#include <vulkan/vulkan.h> // (before the GLFW backend, which otherwise declares Vulkan's types itself)

#ifdef CE_PLATFORM_ANDROID
// Android runs Vulkan only, and the OpenGL backend there would be GL ES (its own headers, which
// clash with glad's): these are never reached.
#include <backends/imgui_impl_opengl3.h>
bool ImGui_ImplOpenGL3_Init(const char *) { return false; }
void ImGui_ImplOpenGL3_Shutdown() {}
void ImGui_ImplOpenGL3_NewFrame() {}
void ImGui_ImplOpenGL3_RenderDrawData(ImDrawData *) {}
#else
#define IMGUI_IMPL_OPENGL_LOADER_CUSTOM
#include <backends/imgui_impl_opengl3.cpp>
#endif
#include <backends/imgui_impl_vulkan.cpp>
#ifdef CE_PLATFORM_ANDROID
// (Its __linux__ means X11 or Wayland: Android's GLFW is the engine's, with neither.)
#pragma push_macro("__linux__")
#undef __linux__
#include <backends/imgui_impl_glfw.cpp>
#pragma pop_macro("__linux__")
#else
#include <backends/imgui_impl_glfw.cpp>
#endif
