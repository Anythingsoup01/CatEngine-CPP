#pragma once

#include "CatEngine/Renderer/Buffer.h"
#include "CatEngine/Renderer/Framebuffer.h"
#include "CatEngine/Renderer/GraphicsContext.h"
#include "CatEngine/Renderer/RenderAPI.h"
#include "CatEngine/Renderer/Shader.h"
#include "CatEngine/Renderer/Texture.h"
#include "CatEngine/Renderer/UniformBuffer.h"
#include "CatEngine/Renderer/VertexArray.h"

namespace CatEngine {

// ---------------------------------------------------------------------------------------------
// The renderer of a player with no screen (RenderAPI::API::None: a dedicated server, --headless).
// Everything the engine draws with exists and keeps what it's given (sizes, layouts, counts), so
// scenes, assets and scripts work as they do anywhere else; nothing reaches a GPU.
// ---------------------------------------------------------------------------------------------

class NullRenderAPI final : public RenderAPI {
public:
  void Init() override {}
  void SetViewport(uint32_t, uint32_t) override {}
  void SetViewport(uint32_t, uint32_t, uint32_t, uint32_t) override {}
  void Clear(const glm::vec4 &) override {}
  void ClearRegion(int, int, int, int, const glm::vec4 &) override {}
  void ClearDepth() override {}
  void DrawIndexed(const Ref<VertexArray> &) override {}
  void DrawIndexed(const Ref<VertexArray> &, const uint32_t &) override {}
  void DrawLines(const Ref<VertexArray> &, const uint32_t) override {}
  void SetLineThickness(float) override {}
  void SetDepthTest(bool) override {}
  void SetDepthWrite(bool) override {}
  void SetFaceCulling(bool) override {}
};

class NullGraphicsContext final : public GraphicsContext {
public:
  void MakeContextCurrent(GLFWwindow *) override {}
  void Init() override {}
  void SwapBuffers() override {}
};

class NullTexture2D final : public Texture2D {
public:
  NullTexture2D(const TextureSpecification &spec, Buffer data) : m_Spec(spec), m_Loaded((bool)data) {}

  const TextureSpecification &GetSpecification() const override { return m_Spec; }
  uint32_t GetWidth() const override { return m_Spec.Width; }
  uint32_t GetHeight() const override { return m_Spec.Height; }
  uint32_t GetRendererID() const override { return 0; }
  uint64_t GetImGuiTextureID() const override { return 0; }
  void SetData(Buffer data) override { m_Loaded = m_Loaded || (bool)data; }
  void Bind(uint32_t) const override {}
  bool IsLoaded() const override { return m_Loaded; }
  bool operator==(const Texture &other) const override { return this == &other; }
  void RecreateTextureWithNewSpecification(const TextureSpecification &spec, Buffer data) override {
    m_Spec = spec;
    m_Loaded = (bool)data;
  }

private:
  TextureSpecification m_Spec;
  bool m_Loaded = false;
};

class NullFramebuffer final : public Framebuffer {
public:
  explicit NullFramebuffer(const FramebufferSpecification &spec) : m_Spec(spec) {}

  void Bind() override {}
  void Unbind() override {}
  void Resize(uint32_t width, uint32_t height) override {
    m_Spec.Width = width;
    m_Spec.Height = height;
  }
  void SetSamples(uint32_t samples) override { m_Spec.Samples = samples; }
  int ReadPixel(uint32_t, int, int) override { return -1; }
  void ReadColorPixels(uint32_t, std::vector<uint8_t> &rgba) override {
    rgba.assign((size_t)m_Spec.Width * m_Spec.Height * 4, 0);
  }
  void ClearAttachment(uint32_t, int) override {}
  uint32_t GetColorAttachmentRendererID(uint32_t) const override { return 0; }
  uint64_t GetColorAttachmentImGuiID(uint32_t) const override { return 0; }
  const FramebufferSpecification &GetSpecification() const override { return m_Spec; }
  void BindColorAttachmentTexture(uint32_t, uint32_t) override {}

private:
  FramebufferSpecification m_Spec;
};

class NullShader final : public Shader {
public:
  explicit NullShader(std::string name) : m_Name(std::move(name)) {}

  void Bind() const override {}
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

private:
  std::string m_Name;
};

class NullVertexBuffer final : public VertexBuffer {
public:
  void Bind() const override {}
  void Unbind() const override {}
  const BufferLayout &GetLayout() const override { return m_Layout; }
  void SetLayout(const BufferLayout &layout) override { m_Layout = layout; }
  void SetData(const void *, uint32_t) override {}

private:
  BufferLayout m_Layout;
};

class NullIndexBuffer final : public IndexBuffer {
public:
  explicit NullIndexBuffer(uint32_t count) : m_Count(count) {}
  void Bind() const override {}
  void Unbind() const override {}
  uint32_t GetCount() const override { return m_Count; }

private:
  uint32_t m_Count;
};

class NullVertexArray final : public VertexArray {
public:
  void Bind() const override {}
  void Unbind() const override {}
  void AddVertexBuffer(const Ref<VertexBuffer> &vertexBuffer) override { m_VertexBuffers.push_back(vertexBuffer); }
  void SetIndexBuffer(const Ref<IndexBuffer> &indexBuffer) override { m_IndexBuffer = indexBuffer; }
  const std::vector<Ref<VertexBuffer>> &GetVertexBuffers() const override { return m_VertexBuffers; }
  const Ref<IndexBuffer> &GetIndexBuffer() const override { return m_IndexBuffer; }

private:
  std::vector<Ref<VertexBuffer>> m_VertexBuffers;
  Ref<IndexBuffer> m_IndexBuffer;
};

class NullUniformBuffer final : public UniformBuffer {
public:
  void SetData(const void *, uint32_t, uint32_t) override {}
};

} // namespace CatEngine
