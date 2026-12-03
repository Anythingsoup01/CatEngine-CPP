#include "cepch.h" // IWYU pragma: keep

#include "CatEngine/Platform/Null/NullRenderer.h"
#include "VertexArray.h"

#include "RenderAPI.h"

#include "CatEngine/Platform/OpenGL/OpenGLVertexArray.h"
#include "CatEngine/Platform/Vulkan/VulkanBuffer.h"

namespace CatEngine {
Ref<VertexArray> VertexArray::Create() {
  CE_PROFILE_FUNCTION();
  switch (RenderAPI::Get()) {
  case RenderAPI::API::OpenGL:
    return CreateRef<OpenGLVertexArray>();
  case RenderAPI::API::Vulkan:
    return CreateRef<VulkanVertexArray>();
  default: // (no screen: RenderAPI::API::None)
    return CreateRef<NullVertexArray>();
  }
}
} // namespace CatEngine
