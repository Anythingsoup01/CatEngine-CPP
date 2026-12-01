#include "cepch.h" // IWYU pragma: keep

#include "Shader.h"

#include "RenderAPI.h"

#include "CatEngine/Platform/OpenGL/OpenGLShader.h"
#include "CatEngine/Platform/Vulkan/VulkanShader.h"

namespace CatEngine {
Ref<Shader> Shader::Create(const std::string &name,
                           const std::filesystem::path &vertShaderPath,
                           const std::filesystem::path &fragShaderPath) {
  CE_PROFILE_FUNCTION();
  switch (RenderAPI::Get()) {
  case RenderAPI::API::OpenGL:
    return CreateRef<OpenGLShader>(name, vertShaderPath, fragShaderPath);
  case RenderAPI::API::Vulkan:
    return CreateRef<VulkanShader>(name, vertShaderPath, fragShaderPath);
  default:
    CE_API_ASSERT(false, "CatEngine Headless not supported!");
    return nullptr;
  }
}

Ref<Shader> Shader::CreateFromSource(const std::string &name, const std::string &vertexSource,
                                     const std::string &fragmentSource) {
  CE_PROFILE_FUNCTION();
  switch (RenderAPI::Get()) {
  case RenderAPI::API::OpenGL:
    return CreateRef<OpenGLShader>(name, vertexSource, fragmentSource, OpenGLShader::FromSource{});
  case RenderAPI::API::Vulkan:
    return CreateRef<VulkanShader>(name, vertexSource, fragmentSource, VulkanShader::FromSource{});
  default:
    CE_API_ASSERT(false, "CatEngine Headless not supported!");
    return nullptr;
  }
}

void ShaderLibrary::Add(const Ref<Shader> &shader) {
  CE_PROFILE_FUNCTION();
  Add(shader->GetName(), shader);
}

void ShaderLibrary::Add(const std::string &name, const Ref<Shader> &shader) {
  CE_PROFILE_FUNCTION();
  if (Exists(name)) {
    CE_API_ERROR("Shader already exists in shader library!");
    return;
  }

  m_Shaders.emplace(std::pair<std::string, Ref<Shader>>(name, shader));
}

Ref<Shader> ShaderLibrary::Load(const std::string &name,
                                const std::filesystem::path &vertPath,
                                const std::filesystem::path &fragPath) {
  CE_PROFILE_FUNCTION();
  Ref<Shader> shader = Shader::Create(name, vertPath, fragPath);
  Add(name, shader);
  return shader;
}

Ref<Shader> ShaderLibrary::Get(const std::string &name) {
  CE_PROFILE_FUNCTION();
  return Exists(name) ? m_Shaders.at(name) : nullptr;
}
} // namespace CatEngine
