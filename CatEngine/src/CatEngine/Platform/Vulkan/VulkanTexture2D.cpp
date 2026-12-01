#include "cepch.h" // IWYU pragma: keep

#include "VulkanTexture2D.h"

#include "VulkanContext.h"

#include <cstring>

namespace CatEngine {

namespace {

uint32_t s_NextID = 1;

VkFormat ToVulkan(ImageFormat format) {
  switch (format) {
  case ImageFormat::R8: return VK_FORMAT_R8_UNORM;
  case ImageFormat::RGB8: // (no 3-byte formats on most GPUs: stored as RGBA)
  case ImageFormat::RGBA8: return VK_FORMAT_R8G8B8A8_UNORM;
  default: return VK_FORMAT_UNDEFINED;
  }
}

uint32_t SourceBytesPerPixel(ImageFormat format) {
  switch (format) {
  case ImageFormat::R8: return 1;
  case ImageFormat::RGB8: return 3;
  default: return 4;
  }
}

VkFilter ToVulkan(TextureParameter filter) { return filter == TextureParameter::Nearest ? VK_FILTER_NEAREST : VK_FILTER_LINEAR; }

VkSamplerAddressMode ToVulkan(TextureWrapParameter wrap) {
  switch (wrap) {
  case TextureWrapParameter::Repeat: return VK_SAMPLER_ADDRESS_MODE_REPEAT;
  case TextureWrapParameter::MirroredRepeat: return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
  case TextureWrapParameter::ClampToBorders: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
  default: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  }
}

} // namespace

VulkanTexture2D::VulkanTexture2D(const TextureSpecification &specification, Buffer data)
    : m_Specification(specification), m_ID(s_NextID++) {
  CE_PROFILE_FUNCTION();
  Create();
  if (data)
    SetData(data);
}

VulkanTexture2D::~VulkanTexture2D() {
  CE_PROFILE_FUNCTION();
  Destroy();
}

void VulkanTexture2D::Create() {
  CE_PROFILE_FUNCTION();
  VulkanContext &ctx = VulkanContext::Get();
  const VkFormat format = ToVulkan(m_Specification.Format);
  CE_API_CHECK(format != VK_FORMAT_UNDEFINED, "Image Format Not Supported!");
  const uint32_t w = std::max(1u, m_Specification.Width), h = std::max(1u, m_Specification.Height);
  m_Image = VulkanUtils::CreateImage(w, h, format == VK_FORMAT_UNDEFINED ? VK_FORMAT_R8G8B8A8_UNORM : format,
                                     VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
  // Readable from the start (OpenGL samples a texture without data, too).
  ctx.RecordOutsideRendering(
      [&](VkCommandBuffer cmd) { VulkanUtils::Transition(cmd, m_Image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL); });

  VkSamplerCreateInfo sampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
  sampler.magFilter = ToVulkan(m_Specification.MagFilter);
  sampler.minFilter = ToVulkan(m_Specification.MinFilter);
  sampler.addressModeU = sampler.addressModeV = sampler.addressModeW = ToVulkan(m_Specification.WrapOption);
  sampler.borderColor = VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK; // (OpenGL's default border)
  sampler.maxLod = VK_LOD_CLAMP_NONE;
  CE_VK_CHECK(vkCreateSampler(ctx.GetDevice(), &sampler, nullptr, &m_Sampler));
  ctx.Track((uint64_t)m_Sampler, [device = ctx.GetDevice(), s = m_Sampler] { vkDestroySampler(device, s, nullptr); });
}

void VulkanTexture2D::Destroy() {
  CE_PROFILE_FUNCTION();
  if (!VulkanContext::IsAlive())
    return;
  VulkanContext &ctx = VulkanContext::Get();
  ctx.FreeImGuiTexture(m_ImGuiSet);
  m_ImGuiSet = VK_NULL_HANDLE;
  ctx.UnbindTexture(m_Image.View);
  VulkanUtils::DestroyImageDeferred(m_Image);
  ctx.Untrack((uint64_t)m_Sampler);
  if (m_Sampler)
    ctx.Defer([device = ctx.GetDevice(), sampler = m_Sampler] { vkDestroySampler(device, sampler, nullptr); });
  m_Sampler = VK_NULL_HANDLE;
}

void VulkanTexture2D::SetData(Buffer data) {
  CE_PROFILE_FUNCTION();
  const uint32_t bpp = SourceBytesPerPixel(m_Specification.Format);
  const uint64_t pixels = (uint64_t)m_Specification.Width * m_Specification.Height;
  const uint64_t expected = pixels * bpp;
  CE_API_CHECK(data.Size == expected, "Texture data is {} bytes, expected {} ({}x{}); upload skipped", data.Size,
               expected, m_Specification.Width, m_Specification.Height);
  if (data.Size != expected || !m_Image.IsValid())
    return;

  VulkanContext &ctx = VulkanContext::Get();
  const VkDeviceSize uploadSize = m_Specification.Format == ImageFormat::RGB8 ? pixels * 4 : expected;
  VulkanContext::Transient staging = ctx.AllocateTransient(uploadSize);
  if (m_Specification.Format == ImageFormat::RGB8) {
    const uint8_t *src = (const uint8_t *)data.Data;
    uint8_t *dst = (uint8_t *)staging.Mapped;
    for (uint64_t i = 0; i < pixels; ++i, src += 3, dst += 4) {
      dst[0] = src[0];
      dst[1] = src[1];
      dst[2] = src[2];
      dst[3] = 255;
    }
  } else {
    std::memcpy(staging.Mapped, data.Data, expected);
  }
  ctx.RecordOutsideRendering([&](VkCommandBuffer cmd) {
    VulkanUtils::Transition(cmd, m_Image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkBufferImageCopy copy{};
    copy.bufferOffset = staging.Offset;
    copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.imageExtent = {m_Specification.Width, m_Specification.Height, 1};
    vkCmdCopyBufferToImage(cmd, staging.Buffer, m_Image.Image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
    VulkanUtils::Transition(cmd, m_Image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  });
}

void VulkanTexture2D::Bind(uint32_t slot) const {
  CE_PROFILE_FUNCTION();
  VulkanContext::Get().BindTexture(slot, m_Image.View, m_Sampler);
}

uint64_t VulkanTexture2D::GetImGuiTextureID() const {
  CE_PROFILE_FUNCTION();
  if (!m_ImGuiSet && m_Image.IsValid())
    m_ImGuiSet = VulkanContext::Get().CreateImGuiTexture(m_Image.View, m_Sampler);
  return (uint64_t)m_ImGuiSet;
}

void VulkanTexture2D::RecreateTextureWithNewSpecification(const TextureSpecification &spec, Buffer data) {
  CE_PROFILE_FUNCTION();
  Destroy();
  m_Specification = spec;
  Create();
  if (data)
    SetData(data);
}

} // namespace CatEngine
