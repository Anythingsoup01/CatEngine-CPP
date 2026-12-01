#include "cepch.h" // IWYU pragma: keep

#include "OpenGLUniformBuffer.h"

#include <glad/glad.h>

namespace CatEngine {
OpenGLUniformBuffer::OpenGLUniformBuffer(uint32_t size, uint32_t binding) : m_Binding(binding) {
  CE_PROFILE_FUNCTION();
  glCreateBuffers(1, &m_RendererID);
  glNamedBufferData(m_RendererID, size, nullptr,
                    GL_DYNAMIC_DRAW); // TODO: investigate usage hint
  glBindBufferBase(GL_UNIFORM_BUFFER, binding, m_RendererID);
}

OpenGLUniformBuffer::~OpenGLUniformBuffer() {
  CE_PROFILE_FUNCTION();
  glDeleteBuffers(1, &m_RendererID);
}

void OpenGLUniformBuffer::SetData(const void *data, uint32_t size,
                                  uint32_t offset) {
  CE_PROFILE_FUNCTION();
  glNamedBufferSubData(m_RendererID, offset, size, data);
  // The last one set is the one draws use (as on Vulkan): two renderers can share a binding,
  // like 2D and 3D both setting the camera.
  glBindBufferBase(GL_UNIFORM_BUFFER, m_Binding, m_RendererID);
}

} // namespace CatEngine
