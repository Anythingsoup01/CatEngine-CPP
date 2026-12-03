#include "cepch.h" // IWYU pragma: keep

#include "CatEngine/Platform/Null/NullRenderer.h"
#include "UniformBuffer.h"

#include "RenderAPI.h"

#include "CatEngine/Platform/OpenGL/OpenGLUniformBuffer.h"
#include "CatEngine/Platform/Vulkan/VulkanBuffer.h"

namespace CatEngine {
Ref<UniformBuffer> UniformBuffer::Create(uint32_t size, uint32_t binding) {
  CE_PROFILE_FUNCTION();

  switch (RenderAPI::Get()) {
  case RenderAPI::API::OpenGL:
    return CreateRef<OpenGLUniformBuffer>(size, binding);
  case RenderAPI::API::Vulkan:
    return CreateRef<VulkanUniformBuffer>(size, binding);
  default: // (no screen: RenderAPI::API::None)
    return CreateRef<NullUniformBuffer>();
  }
}
} // namespace CatEngine
