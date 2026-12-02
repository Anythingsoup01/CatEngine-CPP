#pragma once

#include <glm/glm.hpp>

namespace CatEngine {
class Shader {
public:
  virtual ~Shader() = default;

  virtual void Bind() const = 0;
  virtual void Unbind() const = 0;

  virtual void SetMat4(const std::string &name, const glm::mat4 &matrix) = 0;
  virtual void SetMat3(const std::string &name, const glm::mat3 &matrix) = 0;
  virtual void SetMat2(const std::string &name, const glm::mat2 &matrix) = 0;

  virtual void SetIntArray(const std::string &name, int *values,
                           uint32_t count) = 0;
  virtual void SetInt(const std::string &name, int value) = 0;

  virtual void SetVec4(const std::string &name, const glm::vec4 &value) = 0;
  virtual void SetVec3(const std::string &name, const glm::vec3 &value) = 0;
  virtual void SetVec2(const std::string &name, const glm::vec2 &value) = 0;

  virtual void SetFloat(const std::string &name, float value) = 0;

  virtual std::string GetName() const = 0;

  // False when compiling or linking failed; GetCompileLog() then says why.
  virtual bool IsValid() const { return true; }
  virtual const std::string &GetCompileLog() const {
    static const std::string s_Empty;
    return s_Empty;
  }

  static Ref<Shader> Create(const std::string &name,
                            const std::filesystem::path &vertShaderPath,
                            const std::filesystem::path &fragShaderPath);
  // From GLSL text (generated or typed in an editor). Errors are kept, not logged as critical:
  // check IsValid() / GetCompileLog().
  static Ref<Shader> CreateFromSource(const std::string &name, const std::string &vertexSource,
                                      const std::string &fragmentSource);

  // ---- Shaders built into a game (CatEngine/Build/ShaderPack.h) ----
  // A built game carries its shaders compiled, at the end of its executable; the editor has none.
  // A shader file's text: from the game's executable when it's there, else from disk.
  static std::string ReadSourceFile(const std::filesystem::path &path);
  // A stage ('v' vertex, 'f' fragment) compiled ahead of time from exactly this GLSL. False:
  // it wasn't, compile it.
  static bool FindPrecompiled(char stage, const std::string &glsl, std::vector<uint32_t> &spirv);
};

class ShaderLibrary {
public:
  void Add(const Ref<Shader> &shader);
  void Add(const std::string &name, const Ref<Shader> &shader);

  Ref<Shader> Load(const std::string &name,
                   const std::filesystem::path &vertShaderPath,
                   const std::filesystem::path &fragShaderPath);
  Ref<Shader> Get(const std::string &name);

  bool Exists(const std::string &name) const {
    return m_Shaders.find(name) != m_Shaders.end();
  }

private:
  std::unordered_map<std::string, Ref<Shader>> m_Shaders;
};
} // namespace CatEngine
