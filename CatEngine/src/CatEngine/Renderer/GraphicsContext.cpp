#include "cepch.h" // IWYU pragma: keep

#include "CatEngine/Platform/Null/NullRenderer.h"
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
            default: // (no screen: RenderAPI::API::None)
    return CreateScope<NullGraphicsContext>();
        }
    }
}
