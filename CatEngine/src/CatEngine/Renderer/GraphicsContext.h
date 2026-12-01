#pragma once

#include <GLFW/glfw3.h>

namespace CatEngine {

class GraphicsContext {
public:
  virtual ~GraphicsContext() = default; // (owned through a Scope<GraphicsContext>)

  virtual void MakeContextCurrent(GLFWwindow *window) = 0;
  virtual void Init() = 0;
  virtual void SwapBuffers() = 0;
  // Swap interval / present mode; the window's new size (Vulkan rebuilds its swapchain).
  virtual void SetVSync(bool enabled) {}
  virtual void OnResize(uint32_t width, uint32_t height) {}

  static Scope<GraphicsContext> Create();
};

} // namespace CatEngine
