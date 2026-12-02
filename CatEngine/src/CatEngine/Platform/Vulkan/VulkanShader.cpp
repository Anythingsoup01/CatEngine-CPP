#include "cepch.h" // IWYU pragma: keep

#include "VulkanShader.h"

#include "VulkanContext.h"

#ifndef CE_NO_SHADERC
#include <shaderc/shaderc.hpp>
#endif

namespace CatEngine {

namespace {

// Colour outputs (by location) a fragment module writes, read from its SPIR-V.
uint32_t FragmentOutputMask(const std::vector<uint32_t> &spirv) {
  constexpr uint32_t OpDecorate = 71, OpVariable = 59, DecorationLocation = 30, StorageOutput = 3;
  std::unordered_map<uint32_t, uint32_t> locations; // id -> location
  std::vector<uint32_t> outputs;
  for (size_t i = 5; i < spirv.size();) {
    const uint32_t words = spirv[i] >> 16, op = spirv[i] & 0xFFFF;
    if (words == 0 || i + words > spirv.size())
      break;
    if (op == OpDecorate && words >= 4 && spirv[i + 2] == DecorationLocation)
      locations[spirv[i + 1]] = spirv[i + 3];
    else if (op == OpVariable && words >= 4 && spirv[i + 3] == StorageOutput)
      outputs.push_back(spirv[i + 2]);
    i += words;
  }
  uint32_t mask = 0;
  for (uint32_t id : outputs)
    if (auto it = locations.find(id); it != locations.end() && it->second < 32)
      mask |= 1u << it->second;
  return mask;
}

VkShaderModule CreateModule(const std::vector<uint32_t> &spirv) {
  VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
  info.codeSize = spirv.size() * sizeof(uint32_t);
  info.pCode = spirv.data();
  VkShaderModule module = VK_NULL_HANDLE;
  CE_VK_CHECK(vkCreateShaderModule(VulkanContext::Get().GetDevice(), &info, nullptr, &module));
  return module;
}

} // namespace

VulkanShader::VulkanShader(const std::string &name, const std::filesystem::path &vertexPath,
                           const std::filesystem::path &fragmentPath)
    : m_Name(name) {
  CE_PROFILE_FUNCTION();
  const std::string vertex = ReadSourceFile(vertexPath), fragment = ReadSourceFile(fragmentPath);
  if (vertex.empty() || fragment.empty()) {
    m_Log = "Couldn't read " + (vertex.empty() ? vertexPath : fragmentPath).string();
    CE_API_ERROR("Shader '{}': {}", m_Name, m_Log);
    return;
  }
  Build(vertex, fragment);
  if (!IsValid())
    CE_API_ERROR("Shader '{}' failed to compile:\n{}", m_Name, m_Log);
}

VulkanShader::VulkanShader(const std::string &name, const std::string &vertexSource, const std::string &fragmentSource,
                           FromSource)
    : m_Name(name) {
  CE_PROFILE_FUNCTION();
  Build(vertexSource, fragmentSource);
}

VulkanShader::~VulkanShader() {
  CE_PROFILE_FUNCTION();
  if (!VulkanContext::IsAlive())
    return;
  VulkanContext &ctx = VulkanContext::Get();
  ctx.ForgetShader(this);
  ctx.Untrack((uint64_t)m_Vertex);
  ctx.Defer([device = ctx.GetDevice(), v = m_Vertex, f = m_Fragment] {
    vkDestroyShaderModule(device, v, nullptr);
    vkDestroyShaderModule(device, f, nullptr);
  });
}

void VulkanShader::Build(const std::string &vertexSource, const std::string &fragmentSource) {
  CE_PROFILE_FUNCTION();
#ifdef CE_NO_SHADERC
  // No shader compiler here (Android): only what the game's build compiled.
  std::vector<uint32_t> spirv[2];
  const std::string *sources[2] = {&vertexSource, &fragmentSource};
  for (int s = 0; s < 2; ++s)
    if (!FindPrecompiled(s == 0 ? 'v' : 'f', *sources[s], spirv[s]))
      m_Log += std::string("the ") + (s == 0 ? "vertex" : "fragment") +
               " stage wasn't compiled when the game was built (this platform has no shader compiler)\n";
#else
  shaderc::Compiler compiler;
  shaderc::CompileOptions options;
  options.SetTargetEnvironment(shaderc_target_env_vulkan, shaderc_env_version_vulkan_1_3);
  options.SetSourceLanguage(shaderc_source_language_glsl);
#ifndef CE_DEBUG
  options.SetOptimizationLevel(shaderc_optimization_level_performance);
#endif

  std::vector<uint32_t> spirv[2];
  const std::pair<const std::string *, shaderc_shader_kind> stages[2] = {{&vertexSource, shaderc_vertex_shader},
                                                                         {&fragmentSource, shaderc_fragment_shader}};
  for (int s = 0; s < 2; ++s) {
    // Compiled already when the game was built (the same GLSL).
    if (FindPrecompiled(s == 0 ? 'v' : 'f', *stages[s].first, spirv[s]))
      continue;
    const char *stageName = s == 0 ? "vertex" : "fragment";
    shaderc::SpvCompilationResult result =
        compiler.CompileGlslToSpv(*stages[s].first, stages[s].second, (m_Name + "." + stageName).c_str(), options);
    if (result.GetCompilationStatus() != shaderc_compilation_status_success) {
      m_Log += result.GetErrorMessage();
      continue;
    }
    spirv[s].assign(result.cbegin(), result.cend());
  }
#endif
  if (spirv[0].empty() || spirv[1].empty())
    return;
  m_Vertex = CreateModule(spirv[0]);
  m_Fragment = CreateModule(spirv[1]);
  m_FragmentOutputs = FragmentOutputMask(spirv[1]);
  VulkanContext &ctx = VulkanContext::Get();
  ctx.Track((uint64_t)m_Vertex, [device = ctx.GetDevice(), v = m_Vertex, f = m_Fragment] {
    vkDestroyShaderModule(device, v, nullptr);
    vkDestroyShaderModule(device, f, nullptr);
  });
}

void VulkanShader::Bind() const {
  CE_PROFILE_FUNCTION();
  VulkanContext::Get().BindShader(const_cast<VulkanShader *>(this));
}

} // namespace CatEngine
