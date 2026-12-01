#include "cepch.h" // IWYU pragma: keep

#include "GraphicsContext.h"

#include "RenderAPI.h"

#include "CatEngine/Platform/OpenGL/OpenGLGraphicsContext.h"
#include "CatEngine/Platform/Vulkan/VulkanContext.h"

namespace CatEngine
{
    Scope<GraphicsContext> GraphicsContext::Create()
    {
        CE_PROFILE_FUNCTION();
        switch (RenderAPI::Get()) 
        {
            case RenderAPI::API::OpenGL:  return CreateScope<OpenGLGraphicsContext>();
            case RenderAPI::API::Vulkan:  return CreateScope<VulkanContext>();
            default: CE_API_ASSERT(false, "CatEngine Headless not supported!"); return nullptr;
        }
    }
}
