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
  void SetSamples(uint32_t samples) override;
  int ReadPixel(uint32_t attachmentIndex, int x, int y) override;
  int ReadPixelLatest(uint32_t attachmentIndex, int x, int y) override;
  void ReadColorPixels(uint32_t attachmentIndex, std::vector<uint8_t> &rgba) override;
  void ClearAttachment(uint32_t attachmentIndex, int value) override;
  uint32_t GetColorAttachmentRendererID(uint32_t index = 0) const override { return index; }
  uint64_t GetColorAttachmentImGuiID(uint32_t index = 0) const override;
  const FramebufferSpecification &GetSpecification() const override { return m_Specification; }
  void BindColorAttachmentTexture(uint32_t index, uint32_t slot) override;

  // For the context
  // The colour attachments as read, sampled and shown (multisampled: resolved).
  std::vector<VulkanImage> &GetColorImages() { return m_Colors; }
  // What drawing goes to: the multisampled images, or the ones above without samples.
  std::vector<VulkanImage> &GetRenderImages() { return m_Multisampled.empty() ? m_Colors : m_Multisampled; }
  VkSampleCountFlagBits GetSamples() const { return m_SampleCount; }
  VulkanImage *GetDepthImage() { return m_Depth.IsValid() ? &m_Depth : nullptr; }
  VkExtent2D GetExtent() const { return {m_Specification.Width, m_Specification.Height}; }
  // Colour attachments ready to be shown (sampled) by ImGui.
  void PrepareForSampling(VkCommandBuffer cmd);

private:
  void Create();
  void Destroy();

  FramebufferSpecification m_Specification;
  std::vector<VulkanImage> m_Colors;
  std::vector<VulkanImage> m_Multisampled; // (empty: no multisampling)
  VulkanImage m_Depth;                     // (as many samples as the colours drawn into)
  VkSampleCountFlagBits m_SampleCount = VK_SAMPLE_COUNT_1_BIT;
  mutable std::vector<VkDescriptorSet> m_ImGuiSets; // per colour attachment, made when first shown
  // ReadPixelLatest: one 4-byte buffer per frame that may still be on the GPU, plus the one being
  // recorded; each read is taken once its frame is done.
  struct PixelSlot {
    VkBuffer Buffer = VK_NULL_HANDLE;
    VmaAllocation Allocation = VK_NULL_HANDLE;
    void *Mapped = nullptr;
    uint64_t Serial = 0; // the frame its copy was recorded in (0: none waiting)
  };
  std::array<PixelSlot, 3> m_PixelSlots{};
  uint32_t m_NextPixelSlot = 0;
  int m_LatestPixel = -1;
};

} // namespace CatEngine
