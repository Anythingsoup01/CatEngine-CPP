#pragma once

#include "RenderAPI.h"
#include "VertexArray.h"

namespace CatEngine {

class RenderCommand {
public:
  static void Init();

  struct Viewport {
    uint32_t X, Y, Width, Height;
  };
  // The viewport last set (here, or by binding a framebuffer), to put back after a detour.
  static Viewport GetViewport() { return s_Viewport; }
  static void NoteViewport(uint32_t x, uint32_t y, uint32_t w, uint32_t h) { s_Viewport = {x, y, w, h}; }

  static void SetViewport(uint32_t width, uint32_t height) {
    s_Viewport = {0, 0, width, height};
    s_RenderAPI->SetViewport(width, height);
  }

  static void SetViewport(uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    s_Viewport = {x, y, w, h};
    s_RenderAPI->SetViewport(x, y, w, h);
  }

  static inline void DrawIndexed(const Ref<VertexArray> &vertexArray) {
    vertexArray->Bind();
    s_RenderAPI->DrawIndexed(vertexArray);
  }

  static inline void DrawIndexed(const Ref<VertexArray> &vertexArray,
                                 const uint32_t &indexCount) {
    vertexArray->Bind();
    s_RenderAPI->DrawIndexed(vertexArray, indexCount);
  }

  static inline void DrawLines(const Ref<VertexArray> &vertexArray,
                               const uint32_t vertexCount) {
    vertexArray->Bind();
    s_RenderAPI->DrawLines(vertexArray, vertexCount);
  }

  static inline void ClearDepth() { s_RenderAPI->ClearDepth(); }
  static inline void Clear(const glm::vec4 &clearColor) {
    s_RenderAPI->Clear(clearColor);
  }

  static inline void ClearRegion(int x, int y, int w, int h, const glm::vec4 &clearColor) {
    s_RenderAPI->ClearRegion(x, y, w, h, clearColor);
  }

  static inline void SetLineThickness(float thickness) {
    s_RenderAPI->SetLineThickness(thickness);
  }

  static inline void SetDepthTest(bool enabled) { s_RenderAPI->SetDepthTest(enabled); }
  static inline void SetDepthWrite(bool enabled) { s_RenderAPI->SetDepthWrite(enabled); }
  static inline void SetFaceCulling(bool enabled) { s_RenderAPI->SetFaceCulling(enabled); }

private:
  static inline Scope<RenderAPI> s_RenderAPI = nullptr;
  static inline Viewport s_Viewport = {0, 0, 0, 0};
};

} // namespace CatEngine
