#include "cepch.h" // IWYU pragma: keep

#include "OpenGLGraphicsContext.h"

#include <GLFW/glfw3.h>
#include <glad/glad.h>

namespace CatEngine {
void OpenGLGraphicsContext::MakeContextCurrent(GLFWwindow *window) {
  CE_PROFILE_FUNCTION();
  CE_API_ASSERT(window, "Window Handle is null!");
  glfwMakeContextCurrent(window);

  m_CurrentWindow = window;
}

void OpenGLGraphicsContext::Init() {
  CE_PROFILE_FUNCTION();
  int status = gladLoadGL();
  CE_API_ASSERT(status, "Failed to load Glad!");
}

void OpenGLGraphicsContext::SwapBuffers() {
  CE_PROFILE_FUNCTION();
  // CE_CAPTURE_FRAME=<file.ppm>: the window's 120th frame saved there (as the Vulkan renderer does).
  static const char *s_Capture = std::getenv("CE_CAPTURE_FRAME");
  static uint64_t s_Frames = 0;
  if (s_Capture && ++s_Frames == 120) {
    int w = 0, h = 0;
    glfwGetFramebufferSize(m_CurrentWindow, &w, &h);
    std::vector<uint8_t> rgb((size_t)w * h * 3);
    GLint framebuffer = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &framebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glReadBuffer(GL_BACK);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, rgb.data());
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    std::ofstream out(s_Capture, std::ios::binary);
    out << "P6\n" << w << " " << h << "\n255\n";
    for (int y = h - 1; y >= 0; --y) // (OpenGL's rows are bottom-up)
      out.write((const char *)rgb.data() + (size_t)y * w * 3, (std::streamsize)w * 3);
    CE_API_INFO("Captured the window to {}", s_Capture);
  }
  glfwSwapBuffers(m_CurrentWindow);
}
} // namespace CatEngine
