#include "cepch.h" // IWYU pragma: keep

#include "CatEngine/Platform/Null/NullRenderer.h"
#include "Framebuffer.h"

#include "RenderAPI.h"

#include "CatEngine/Platform/OpenGL/OpenGLFramebuffer.h"
#include "CatEngine/Platform/Vulkan/VulkanFramebuffer.h"

namespace CatEngine {

Ref<Framebuffer> Framebuffer::Create(const FramebufferSpecification &spec) {
  CE_PROFILE_FUNCTION();

  switch (RenderAPI::Get()) {
  case RenderAPI::API::OpenGL:
    return CreateRef<OpenGLFramebuffer>(spec);
  case RenderAPI::API::Vulkan:
    return CreateRef<VulkanFramebuffer>(spec);
  default: // (no screen: RenderAPI::API::None)
    return CreateRef<NullFramebuffer>(spec);
  }

  CE_API_ASSERT(false, "Unknown RendererAPI!");
  return nullptr;
}

} // namespace CatEngine
