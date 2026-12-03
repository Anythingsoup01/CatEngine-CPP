#include "cepch.h" // IWYU pragma: keep

#include "VulkanRenderAPI.h"

#include "VulkanBuffer.h"
#include "VulkanContext.h"

namespace CatEngine {

void VulkanRenderAPI::SetViewport(uint32_t width, uint32_t height) {
  CE_PROFILE_FUNCTION();
  VulkanContext::Get().SetViewport(0, 0, width, height);
}

void VulkanRenderAPI::SetViewport(uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
  CE_PROFILE_FUNCTION();
  VulkanContext::Get().SetViewport((int)x, (int)y, w, h);
}

void VulkanRenderAPI::Clear(const glm::vec4 &clearColor) {
  CE_PROFILE_FUNCTION();
  VulkanContext::Get().Clear(clearColor);
}

void VulkanRenderAPI::ClearRegion(int x, int y, int w, int h, const glm::vec4 &clearColor) {
  CE_PROFILE_FUNCTION();
  if (w <= 0 || h <= 0)
    return;
  const VkRect2D rect{{x, y}, {(uint32_t)w, (uint32_t)h}};
  VulkanContext::Get().Clear(clearColor, &rect);
}

void VulkanRenderAPI::DrawIndexed(const Ref<VertexArray> &vertexArray) {
  CE_PROFILE_FUNCTION();
  DrawIndexed(vertexArray, vertexArray->GetIndexBuffer()->GetCount());
}

void VulkanRenderAPI::DrawIndexed(const Ref<VertexArray> &vertexArray, const uint32_t &indexCount) {
  CE_PROFILE_FUNCTION();
  VulkanContext &ctx = VulkanContext::Get();
  ctx.BindVertexArray(static_cast<VulkanVertexArray *>(vertexArray.get()));
  ctx.DrawIndexed(indexCount);
}

void VulkanRenderAPI::DrawLines(const Ref<VertexArray> &vertexArray, const uint32_t vertexCount) {
  CE_PROFILE_FUNCTION();
  VulkanContext &ctx = VulkanContext::Get();
  ctx.BindVertexArray(static_cast<VulkanVertexArray *>(vertexArray.get()));
  ctx.DrawLines(vertexCount);
}

void VulkanRenderAPI::SetLineThickness(float thickness) {
  CE_PROFILE_FUNCTION();
  VulkanContext::Get().SetLineWidth(thickness);
}

void VulkanRenderAPI::SetDepthTest(bool enabled) {
  CE_PROFILE_FUNCTION();
  VulkanContext::Get().SetDepthTest(enabled);
}

void VulkanRenderAPI::ClearDepth() {
  CE_PROFILE_FUNCTION();
  VulkanContext::Get().ClearDepth();
}

void VulkanRenderAPI::SetDepthWrite(bool enabled) {
  CE_PROFILE_FUNCTION();
  VulkanContext::Get().SetDepthWrite(enabled);
}

void VulkanRenderAPI::SetFaceCulling(bool enabled) {
  CE_PROFILE_FUNCTION();
  VulkanContext::Get().SetFaceCulling(enabled);
}

} // namespace CatEngine
