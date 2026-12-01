#pragma once

#include "CatEngine/Renderer/Framebuffer.h"
#include "VulkanCommon.h"

#include <vector>

namespace CatEngine {

class VulkanFramebuffer : public Framebuffer {
public:
  explicit VulkanFramebuffer(const FramebufferSpecification &spec);
  ~VulkanFramebuffer() override;

  void Bind() override;
  void Unbind() override;
  void Resize(uint32_t width, uint32_t height) override;
  int ReadPixel(uint32_t attachmentIndex, int x, int y) override;
  void ReadColorPixels(uint32_t attachmentIndex, std::vector<uint8_t> &rgba) override;
  void ClearAttachment(uint32_t attachmentIndex, int value) override;
  uint32_t GetColorAttachmentRendererID(uint32_t index = 0) const override { return index; }
  uint64_t GetColorAttachmentImGuiID(uint32_t index = 0) const override;
  const FramebufferSpecification &GetSpecification() const override { return m_Specification; }
  void BindColorAttachmentTexture(uint32_t index, uint32_t slot) override;

  // For the context
  std::vector<VulkanImage> &GetColorImages() { return m_Colors; }
  VulkanImage *GetDepthImage() { return m_Depth.IsValid() ? &m_Depth : nullptr; }
  VkExtent2D GetExtent() const { return {m_Specification.Width, m_Specification.Height}; }
  // Colour attachments ready to be shown (sampled) by ImGui.
  void PrepareForSampling(VkCommandBuffer cmd);

private:
  void Create();
  void Destroy();

  FramebufferSpecification m_Specification;
  std::vector<VulkanImage> m_Colors;
  VulkanImage m_Depth;
  mutable std::vector<VkDescriptorSet> m_ImGuiSets; // per colour attachment, made when first shown
};

} // namespace CatEngine
