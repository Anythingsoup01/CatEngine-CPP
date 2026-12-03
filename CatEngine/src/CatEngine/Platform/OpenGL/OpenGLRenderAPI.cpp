#include "cepch.h" // IWYU pragma: keep

#include "OpenGLRenderAPI.h"

#include <glad/glad.h>

namespace CatEngine {
void OpenGLMessageCallback(unsigned source, unsigned type, unsigned id,
                           unsigned severity, int length, const char *message,
                           const void *userParam) {
  CE_PROFILE_FUNCTION();
  switch (severity) {
  case GL_DEBUG_SEVERITY_HIGH:
    CE_API_CRITICAL(message);
    return;
  case GL_DEBUG_SEVERITY_MEDIUM:
    CE_API_ERROR(message);
    return;
  case GL_DEBUG_SEVERITY_LOW:
    CE_API_WARN(message);
    return;
  case GL_DEBUG_SEVERITY_NOTIFICATION:
    CE_API_TRACE(message);
    return;
  }

  CE_API_CHECK(false, "Unknown severity level!");
}

void OpenGLRenderAPI::Init() {
  CE_PROFILE_FUNCTION();

#ifdef CE_DEBUG
  glEnable(GL_DEBUG_OUTPUT);
  glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
  glDebugMessageCallback(OpenGLMessageCallback, nullptr);

  glDebugMessageControl(GL_DONT_CARE, GL_DONT_CARE,
                        GL_DEBUG_SEVERITY_NOTIFICATION, 0, NULL, GL_FALSE);
#endif

  glEnable(GL_BLEND);
  glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

  glEnable(GL_CULL_FACE);
  glFrontFace(GL_CCW);
}

void OpenGLRenderAPI::SetViewport(uint32_t width, uint32_t height) {
  CE_PROFILE_FUNCTION();
  glViewport(0, 0, width, height);
}
void OpenGLRenderAPI::SetViewport(uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
  CE_PROFILE_FUNCTION();
  glViewport(x, y, w, h);
}

void OpenGLRenderAPI::Clear(const glm::vec4 &clearColor) {
  CE_PROFILE_FUNCTION();
  glClearColor(clearColor.r, clearColor.g, clearColor.b, clearColor.a);
  // Depth too (as on Vulkan). OpenGL only clears depth while it may be written.
  GLboolean depthWrite = GL_TRUE;
  glGetBooleanv(GL_DEPTH_WRITEMASK, &depthWrite);
  glDepthMask(GL_TRUE);
  glClearDepth(1.0);
  glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
  glDepthMask(depthWrite);
}

void OpenGLRenderAPI::ClearDepth() {
  CE_PROFILE_FUNCTION();
  GLboolean depthWrite = GL_TRUE;
  glGetBooleanv(GL_DEPTH_WRITEMASK, &depthWrite);
  glDepthMask(GL_TRUE);
  glClearDepth(1.0);
  glClear(GL_DEPTH_BUFFER_BIT);
  glDepthMask(depthWrite);
}

void OpenGLRenderAPI::ClearRegion(int x, int y, int w, int h, const glm::vec4 &clearColor) {
  CE_PROFILE_FUNCTION();
  glEnable(GL_SCISSOR_TEST);
  glScissor(x, y, w, h);
  Clear(clearColor);
  glDisable(GL_SCISSOR_TEST);
}

void OpenGLRenderAPI::DrawIndexed(const Ref<VertexArray> &vertexArray) {
  CE_PROFILE_FUNCTION();
  glDrawElements(GL_TRIANGLES, vertexArray->GetIndexBuffer()->GetCount(),
                 GL_UNSIGNED_INT, nullptr);
}

void OpenGLRenderAPI::DrawIndexed(const Ref<VertexArray> &vertexArray,
                                  const uint32_t &indexCount) {
  CE_PROFILE_FUNCTION();
  glDrawElements(GL_TRIANGLES, indexCount, GL_UNSIGNED_INT, nullptr);
}

void OpenGLRenderAPI::DrawLines(const Ref<VertexArray> &vertexArray,
                                const uint32_t vertexCount) {
  CE_PROFILE_FUNCTION();
  glDrawArrays(GL_LINES, 0, vertexCount);
}

void OpenGLRenderAPI::SetLineThickness(float thickness) {
  CE_PROFILE_FUNCTION();
  glLineWidth(thickness);
}

void OpenGLRenderAPI::SetDepthTest(bool enabled) {
  CE_PROFILE_FUNCTION();
  enabled ? glEnable(GL_DEPTH_TEST) : glDisable(GL_DEPTH_TEST);
}

void OpenGLRenderAPI::SetDepthWrite(bool enabled) {
  CE_PROFILE_FUNCTION();
  glDepthMask(enabled ? GL_TRUE : GL_FALSE);
}

void OpenGLRenderAPI::SetFaceCulling(bool enabled) {
  CE_PROFILE_FUNCTION();
  enabled ? glEnable(GL_CULL_FACE) : glDisable(GL_CULL_FACE);
}
} // namespace CatEngine
