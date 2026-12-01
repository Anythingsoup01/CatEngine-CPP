#pragma once

#include <imgui.h>

struct GLFWwindow;

namespace CatEngine {

// ImGui's platform (GLFW) and renderer backends for the active render API: OpenGL 3 or Vulkan.
// The renderer calls work on the current ImGui context (the editor's or the loading screen's).
namespace ImGuiBackend {

void InitPlatform(GLFWwindow *window, bool installCallbacks);
void ShutdownPlatform();
void InitRenderer();
void ShutdownRenderer();
void NewFrame(); // the renderer's (the platform's is ImGui_ImplGlfw_NewFrame)
// Draws the current context's draw data over this frame's window image (presented at the swap).
void RenderDrawData(ImDrawData *drawData);
// Draws it to the window right away and presents it, in the middle of a frame (the loading screen).
void PresentNow(ImDrawData *drawData, const ImVec4 &clearColor, int framebufferWidth, int framebufferHeight);
// ImGui windows dragged out into windows of their own.
void RenderPlatformWindows();

} // namespace ImGuiBackend

} // namespace CatEngine
