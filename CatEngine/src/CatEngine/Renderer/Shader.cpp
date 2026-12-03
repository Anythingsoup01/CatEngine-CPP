#include "cepch.h" // IWYU pragma: keep

#include "CatEngine/Platform/Null/NullRenderer.h"
#include "Shader.h"

#include "RenderAPI.h"

#include "CatEngine/Build/ShaderPack.h"
#include "CatEngine/Platform/OpenGL/OpenGLShader.h"
#include "CatEngine/Platform/Vulkan/VulkanShader.h"

#if defined(_WIN32)
#include <windows.h>
#endif

#ifdef CE_PLATFORM_ANDROID
#include <dlfcn.h>
#endif

namespace CatEngine {

namespace {

std::filesystem::path OwnExecutable() {
#if defined(_WIN32)
  wchar_t path[32768];
  const DWORD length = GetModuleFileNameW(nullptr, path, 32768);
  return length ? std::filesystem::path(std::wstring(path, length)) : std::filesystem::path();
#elif defined(CE_PLATFORM_ANDROID)
  // The app is the system's (app_process): the shaders are in the library the engine is in,
  // libCatRuntime.so.
  Dl_info info{};
  if (dladdr((void *)&OwnExecutable, &info) && info.dli_fname)
    return info.dli_fname;
  return {};
#else
  std::error_code ec;
  return std::filesystem::read_symlink("/proc/self/exe", ec);
#endif
}

// The executable's shaders (read once; empty when it carries none).
const ShaderPack::Pack &Precompiled() {
  static const ShaderPack::Pack s_Pack = [] {
    ShaderPack::Pack pack;
    if (const auto exe = OwnExecutable(); !exe.empty() && ShaderPack::ReadFrom(exe, pack))
      CE_API_INFO("Shaders: {} stages and {} files built into the game", pack.Spirv.size(), pack.Files.size());
    return pack;
  }();
  return s_Pack;
}

} // namespace

std::string Shader::ReadSourceFile(const std::filesystem::path &path) {
  if (const ShaderPack::Entry *file = Precompiled().FindFile(path))
    return file->Data;
  std::ifstream in(path, std::ios::binary);
  if (!in)
    return {};
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

bool Shader::FindPrecompiled(char stage, const std::string &glsl, std::vector<uint32_t> &spirv) {
  const ShaderPack::Entry *entry = Precompiled().FindSpirv((ShaderPack::Stage)stage, glsl);
  if (!entry || entry->Data.size() % 4 != 0 || entry->Data.empty())
    return false;
  spirv.resize(entry->Data.size() / 4);
  std::memcpy(spirv.data(), entry->Data.data(), entry->Data.size());
  return true;
}
Ref<Shader> Shader::Create(const std::string &name,
                           const std::filesystem::path &vertShaderPath,
                           const std::filesystem::path &fragShaderPath) {
  CE_PROFILE_FUNCTION();
  switch (RenderAPI::Get()) {
  case RenderAPI::API::OpenGL:
    return CreateRef<OpenGLShader>(name, vertShaderPath, fragShaderPath);
  case RenderAPI::API::Vulkan:
    return CreateRef<VulkanShader>(name, vertShaderPath, fragShaderPath);
  default: // (no screen: RenderAPI::API::None)
    return CreateRef<NullShader>(name);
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
  default: // (no screen: RenderAPI::API::None)
    return CreateRef<NullShader>(name);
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
