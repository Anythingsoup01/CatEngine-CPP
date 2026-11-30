#include "cepch.h" // IWYU pragma: keep

#include "OpenGLShader.h"

#include <glad/glad.h>

#include <glm/gtc/type_ptr.hpp>

namespace CatEngine {
OpenGLShader::OpenGLShader(const std::string &name,
                           const std::filesystem::path &vertShaderPath,
                           const std::filesystem::path &fragShaderPath)
    : m_Name(name) {
  CE_PROFILE_FUNCTION();
  Build(Utils::ReadFile(vertShaderPath), Utils::ReadFile(fragShaderPath), /*report*/ true);
}

OpenGLShader::OpenGLShader(const std::string &name, const std::string &vertexSource,
                           const std::string &fragmentSource, FromSource)
    : m_Name(name) {
  CE_PROFILE_FUNCTION();
  Build(vertexSource, fragmentSource, /*report*/ false);
}

void OpenGLShader::Build(const std::string &vertexSource, const std::string &fragmentSource, bool report) {
  m_Valid = true;
  m_CompileLog.clear();

  auto compile = [&](GLenum stage, const std::string &source, const char *stageName) -> uint32_t {
    const char *code = source.c_str();
    uint32_t shader = glCreateShader(stage);
    glShaderSource(shader, 1, &code, NULL);
    glCompileShader(shader);

    GLint success = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &success);
    if (success == GL_FALSE) {
      GLint logLength = 0;
      glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &logLength);
      std::vector<GLchar> infoLog(std::max(logLength, 1), '\0');
      glGetShaderInfoLog(shader, logLength, NULL, infoLog.data());
      m_CompileLog += std::string(stageName) + ": " + infoLog.data();
      m_Valid = false;
      if (report)
        CE_API_CRITICAL("{} SHADER COMPILE ERROR: {}", stageName, infoLog.data());
    }
    return shader;
  };

  const uint32_t vertShader = compile(GL_VERTEX_SHADER, vertexSource, "VERTEX");
  const uint32_t fragShader = compile(GL_FRAGMENT_SHADER, fragmentSource, "FRAGMENT");

  m_RendererID = glCreateProgram();
  glAttachShader(m_RendererID, vertShader);
  glAttachShader(m_RendererID, fragShader);
  glLinkProgram(m_RendererID);

  GLint linked = GL_FALSE;
  glGetProgramiv(m_RendererID, GL_LINK_STATUS, &linked);
  if (linked == GL_FALSE && m_Valid) { // (a failed compile already says why)
    GLint logLength = 0;
    glGetProgramiv(m_RendererID, GL_INFO_LOG_LENGTH, &logLength);
    std::vector<GLchar> infoLog(std::max(logLength, 1), '\0');
    glGetProgramInfoLog(m_RendererID, logLength, NULL, infoLog.data());
    m_CompileLog += std::string("LINK: ") + infoLog.data();
    if (report)
      CE_API_CRITICAL("SHADER LINK ERROR: {}", infoLog.data());
  }
  if (linked == GL_FALSE)
    m_Valid = false;

  glDeleteShader(vertShader);
  glDeleteShader(fragShader);
}

OpenGLShader::~OpenGLShader() {
  CE_PROFILE_FUNCTION();
  glDeleteProgram(m_RendererID);
}

void OpenGLShader::Bind() const {
  CE_PROFILE_FUNCTION();
  glUseProgram(m_RendererID);
}

void OpenGLShader::Unbind() const {
  CE_PROFILE_FUNCTION();
  glUseProgram(0);
}

void OpenGLShader::SetMat4(const std::string &name, const glm::mat4 &matrix) {
  CE_PROFILE_FUNCTION();
  glUseProgram(m_RendererID);
  glUniformMatrix4fv(CacheUniformLocation(name), 1, GL_FALSE,
                     glm::value_ptr(matrix));
}

void OpenGLShader::SetMat3(const std::string &name, const glm::mat3 &matrix) {
  CE_PROFILE_FUNCTION();
  glUseProgram(m_RendererID);
  glUniformMatrix3fv(CacheUniformLocation(name), 1, GL_FALSE,
                     glm::value_ptr(matrix));
}

void OpenGLShader::SetMat2(const std::string &name, const glm::mat2 &matrix) {
  CE_PROFILE_FUNCTION();
  glUseProgram(m_RendererID);
  glUniformMatrix2fv(CacheUniformLocation(name), 1, GL_FALSE,
                     glm::value_ptr(matrix));
}

void OpenGLShader::SetIntArray(const std::string &name, int *values,
                               uint32_t count) {
  CE_PROFILE_FUNCTION();
  glUseProgram(m_RendererID);
  glUniform1iv(CacheUniformLocation(name), count, values);
}

void OpenGLShader::SetInt(const std::string &name, int value) {
  CE_PROFILE_FUNCTION();
  glUseProgram(m_RendererID);
  glUniform1i(CacheUniformLocation(name), value);
}

void OpenGLShader::SetVec4(const std::string &name, const glm::vec4 &value) {
  CE_PROFILE_FUNCTION();
  glUseProgram(m_RendererID);
  glUniform4fv(CacheUniformLocation(name), 1, glm::value_ptr(value));
}

void OpenGLShader::SetVec3(const std::string &name, const glm::vec3 &value) {
  CE_PROFILE_FUNCTION();
  glUseProgram(m_RendererID);
  glUniform3fv(CacheUniformLocation(name), 1, glm::value_ptr(value));
}

void OpenGLShader::SetVec2(const std::string &name, const glm::vec2 &value) {
  CE_PROFILE_FUNCTION();
  glUseProgram(m_RendererID);
  glUniform2fv(CacheUniformLocation(name), 1, glm::value_ptr(value));
}

void OpenGLShader::SetFloat(const std::string &name, float value) {
  CE_PROFILE_FUNCTION();
  glUseProgram(m_RendererID);
  glUniform1f(CacheUniformLocation(name), value);
}

uint32_t OpenGLShader::CacheUniformLocation(const std::string &name) {
  CE_PROFILE_FUNCTION();
  auto it = m_UniformCache.find(name);
  if (it != m_UniformCache.end() && !m_UniformCache.empty())
    return it->second;

  uint32_t location = glGetUniformLocation(m_RendererID, name.c_str());
  m_UniformCache.emplace(std::pair<std::string, uint32_t>(name, location));
  return location;
}
} // namespace CatEngine
