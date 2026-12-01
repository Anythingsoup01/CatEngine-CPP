#pragma once

#include "CatEngine/Renderer/Shader.h"
#include "VulkanCommon.h"

namespace CatEngine {

// GLSL compiled to SPIR-V at load (shaderc). Uniform values are set through uniform blocks
// (UniformBuffer), so the Set* calls by name do nothing here.
class VulkanShader : public Shader {
public:
  VulkanShader(const std::string &name, const std::filesystem::path &vertexPath, const std::filesystem::path &fragmentPath);
  struct FromSource {};
  VulkanShader(const std::string &name, const std::string &vertexSource, const std::string &fragmentSource, FromSource);
  ~VulkanShader();

  void Bind() const override;
  void Unbind() const override {}
  void SetMat4(const std::string &, const glm::mat4 &) override {}
  void SetMat3(const std::string &, const glm::mat3 &) override {}
  void SetMat2(const std::string &, const glm::mat2 &) override {}
  void SetIntArray(const std::string &, int *, uint32_t) override {}
  void SetInt(const std::string &, int) override {}
  void SetVec4(const std::string &, const glm::vec4 &) override {}
  void SetVec3(const std::string &, const glm::vec3 &) override {}
  void SetVec2(const std::string &, const glm::vec2 &) override {}
  void SetFloat(const std::string &, float) override {}
  std::string GetName() const override { return m_Name; }
  bool IsValid() const override { return m_Vertex && m_Fragment; }
  const std::string &GetCompileLog() const override { return m_Log; }

  VkShaderModule GetVertexModule() const { return m_Vertex; }
  VkShaderModule GetFragmentModule() const { return m_Fragment; }
  // Which colour outputs (locations) the fragment stage writes.
  uint32_t GetFragmentOutputMask() const { return m_FragmentOutputs; }

private:
  void Build(const std::string &vertexSource, const std::string &fragmentSource);

  std::string m_Name;
  std::string m_Log;
  VkShaderModule m_Vertex = VK_NULL_HANDLE, m_Fragment = VK_NULL_HANDLE;
  uint32_t m_FragmentOutputs = 1;
};

} // namespace CatEngine
