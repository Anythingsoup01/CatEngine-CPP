#pragma once

#include "CatEngine/Renderer/Texture.h"
#include "VulkanCommon.h"

namespace CatEngine {

class VulkanTexture2D : public Texture2D {
public:
  VulkanTexture2D(const TextureSpecification &specification, Buffer data);
  ~VulkanTexture2D() override;

  const TextureSpecification &GetSpecification() const override { return m_Specification; }
  uint32_t GetWidth() const override { return m_Specification.Width; }
  uint32_t GetHeight() const override { return m_Specification.Height; }
  uint32_t GetRendererID() const override { return m_ID; }
  uint64_t GetImGuiTextureID() const override;
  void SetData(Buffer data) override;
  void Bind(uint32_t slot = 0) const override;
  bool IsLoaded() const override { return m_Image.IsValid(); }
  bool operator==(const Texture &other) const override { return m_ID == other.GetRendererID(); }
  void RecreateTextureWithNewSpecification(const TextureSpecification &spec, Buffer data) override;

private:
  void Create();
  void Destroy();

  TextureSpecification m_Specification;
  VulkanImage m_Image;
  VkSampler m_Sampler = VK_NULL_HANDLE;
  mutable VkDescriptorSet m_ImGuiSet = VK_NULL_HANDLE;
  uint32_t m_ID = 0; // unique, for operator== and debugging
};

} // namespace CatEngine
