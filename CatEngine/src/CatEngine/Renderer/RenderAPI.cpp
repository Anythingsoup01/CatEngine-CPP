#include "cepch.h" // IWYU pragma: keep

#include "RenderAPI.h"

#include "CatEngine/Platform/Null/NullRenderer.h"

#include "CatEngine/Platform/OpenGL/OpenGLRenderAPI.h"
#include "CatEngine/Platform/Vulkan/VulkanContext.h"
#include "CatEngine/Platform/Vulkan/VulkanRenderAPI.h"

namespace CatEngine {
Scope<RenderAPI> RenderAPI::Create() {
  CE_PROFILE_FUNCTION();
  switch (s_API) {
  case API::OpenGL:
    return CreateScope<OpenGLRenderAPI>();
  case API::Vulkan:
    return CreateScope<VulkanRenderAPI>();
  default: // (no screen: a dedicated server)
    return CreateScope<NullRenderAPI>();
  }
}
const char *RenderAPI::GetName(API api) {
  switch (api) {
  case API::OpenGL: return "OpenGL";
  case API::Vulkan: return "Vulkan";
  default: return "None";
  }
}

RenderAPI::API RenderAPI::FromName(std::string_view value) {
  std::string name(value);
  for (char &ch : name)
    ch = (char)std::tolower((unsigned char)ch);
  if (name == "opengl" || name == "gl")
    return API::OpenGL;
  if (name == "vulkan" || name == "vk")
    return API::Vulkan;
  return API::None;
}

bool RenderAPI::IsAvailable(API api, std::string *why) {
  CE_PROFILE_FUNCTION();
  if (api != API::Vulkan)
    return api == API::OpenGL;
  // Probing creates a Vulkan instance: once per run is plenty.
  static std::string s_Why;
  static const bool s_Supported = VulkanContext::IsSupported(&s_Why);
  if (!s_Supported && why)
    *why = s_Why;
  return s_Supported;
}

RenderAPI::API RenderAPI::Resolve() {
  CE_PROFILE_FUNCTION();
  if (s_Preferred == API::Vulkan) {
    std::string why;
    if (IsAvailable(API::Vulkan, &why))
      return API::Vulkan;
    CE_API_WARN("Vulkan renderer unavailable ({}); using OpenGL", why);
  }
  return API::OpenGL;
}

void RenderAPI::ParseCommandLine(std::vector<char *> &args) {
  CE_PROFILE_FUNCTION();
  for (size_t i = 1; i < args.size();) {
    std::string_view arg = args[i];
    std::string_view value;
    size_t consumed = 0;
    if (arg.starts_with("--renderer=")) {
      value = arg.substr(11);
      consumed = 1;
    } else if (arg == "--renderer" && i + 1 < args.size()) {
      value = args[i + 1];
      consumed = 2;
    }
    if (!consumed) {
      ++i;
      continue;
    }
    if (const API api = FromName(value); api != API::None) {
      s_Preferred = api;
      s_CommandLineOverride = true;
    } else {
      CE_API_WARN("Unknown --renderer '{}' (vulkan or opengl)", value);
    }
    args.erase(args.begin() + (long)i, args.begin() + (long)(i + consumed));
  }
}

} // namespace CatEngine
