#pragma once
#include "CatEngine/Renderer/RenderAPI.h"

namespace CatEngine {
class OpenGLRenderAPI : public RenderAPI {
public:
  virtual void Init() override;

  virtual void SetViewport(uint32_t width, uint32_t height) override;
  virtual void SetViewport(uint32_t x, uint32_t y, uint32_t w, uint32_t h) override;
  virtual void Clear(const glm::vec4 &clearColor) override;
  virtual void ClearRegion(int x, int y, int w, int h, const glm::vec4 &clearColor) override;

  virtual void DrawIndexed(const Ref<VertexArray> &vertexArray) override;
  virtual void DrawIndexed(const Ref<VertexArray> &vertexArray,
                           const uint32_t &indexCount) override;

  virtual void DrawLines(const Ref<VertexArray> &vertexArray,
                         const uint32_t vertexCount) override;
  virtual void SetLineThickness(float thickness) override;
  virtual void SetDepthTest(bool enabled) override;
  virtual void ClearDepth() override;
  virtual void SetDepthWrite(bool enabled) override;
  virtual void SetFaceCulling(bool enabled) override;
};
} // namespace CatEngine
