#pragma once

#include "CatEngine/Renderer/RenderAPI.h"

namespace CatEngine {

class VulkanRenderAPI : public RenderAPI {
public:
  void Init() override {}
  void SetViewport(uint32_t width, uint32_t height) override;
  void SetViewport(uint32_t x, uint32_t y, uint32_t w, uint32_t h) override;
  void Clear(const glm::vec4 &clearColor) override;
  void ClearRegion(int x, int y, int w, int h, const glm::vec4 &clearColor) override;
  void DrawIndexed(const Ref<VertexArray> &vertexArray) override;
  void DrawIndexed(const Ref<VertexArray> &vertexArray, const uint32_t &indexCount) override;
  void DrawLines(const Ref<VertexArray> &vertexArray, const uint32_t vertexCount) override;
  void SetLineThickness(float thickness) override;
  void SetDepthTest(bool enabled) override;
  void ClearDepth() override;
  void SetDepthWrite(bool enabled) override;
  void SetFaceCulling(bool enabled) override;
};

} // namespace CatEngine
