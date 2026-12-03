#include "cepch.h" // IWYU pragma: keep

#include "VulkanFramebuffer.h"

#include "CatEngine/Renderer/RenderCommand.h"

#include "VulkanContext.h"

#include <cstring>

namespace CatEngine {

namespace {

constexpr uint32_t kMaxFramebufferSize = 8192;

// A host-readable buffer for read-backs, freed by the caller once the GPU has written it.
struct Readback {
  VkBuffer Buffer = VK_NULL_HANDLE;
  VmaAllocation Allocation = VK_NULL_HANDLE;
  void *Mapped = nullptr;
};

Readback CreateReadback(VkDeviceSize size) {
  VulkanContext &ctx = VulkanContext::Get();
  Readback r;
  VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
  info.size = size;
  info.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
  VmaAllocationCreateInfo alloc{};
  alloc.usage = VMA_MEMORY_USAGE_AUTO;
  alloc.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
  VmaAllocationInfo allocInfo;
  CE_VK_CHECK(vmaCreateBuffer(ctx.GetAllocator(), &info, &alloc, &r.Buffer, &r.Allocation, &allocInfo));
  r.Mapped = allocInfo.pMappedData;
  return r;
}

// Copies a region of `image` into a new read-back buffer and waits for it.
Readback ReadRegion(VulkanImage &image, int x, int y, uint32_t w, uint32_t h, uint32_t bytesPerPixel) {
  VulkanContext &ctx = VulkanContext::Get();
  Readback r = CreateReadback((VkDeviceSize)w * h * bytesPerPixel);
  ctx.RecordOutsideRendering([&](VkCommandBuffer cmd) {
    VulkanUtils::Transition(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    VkBufferImageCopy copy{};
    copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.imageOffset = {x, y, 0};
    copy.imageExtent = {w, h, 1};
    vkCmdCopyImageToBuffer(cmd, image.Image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, r.Buffer, 1, &copy);
  });
  ctx.Flush(true); // (as glReadPixels: the reader waits for the GPU)
  vmaInvalidateAllocation(ctx.GetAllocator(), r.Allocation, 0, VK_WHOLE_SIZE);
  return r;
}

void FreeReadback(Readback &r) { vmaDestroyBuffer(VulkanContext::Get().GetAllocator(), r.Buffer, r.Allocation); }

VkFormat ToVulkan(FramebufferTextureFormat format) {
  switch (format) {
  case FramebufferTextureFormat::RGBA8: return VK_FORMAT_R8G8B8A8_UNORM;
  case FramebufferTextureFormat::RED_INTEGER: return VK_FORMAT_R32_SINT;
  default: return VK_FORMAT_UNDEFINED;
  }
}

} // namespace

VulkanFramebuffer::VulkanFramebuffer(const FramebufferSpecification &spec) : m_Specification(spec) {
  CE_PROFILE_FUNCTION();
  m_Specification.Width = std::max(1u, m_Specification.Width);
  m_Specification.Height = std::max(1u, m_Specification.Height);
  Create();
  VulkanContext::Get().RegisterFramebuffer(this);
}

VulkanFramebuffer::~VulkanFramebuffer() {
  CE_PROFILE_FUNCTION();
  if (!VulkanContext::IsAlive())
    return; // (the device went first: its memory went with it)
  VulkanContext::Get().UnregisterFramebuffer(this);
  Destroy();
  for (PixelSlot &slot : m_PixelSlots)
    if (slot.Buffer) {
      Readback r{slot.Buffer, slot.Allocation, slot.Mapped};
      VulkanContext::Get().Defer([r]() mutable { FreeReadback(r); }); // (a copy may still be on its way)
    }
}

void VulkanFramebuffer::Create() {
  CE_PROFILE_FUNCTION();
  VulkanContext &ctx = VulkanContext::Get();
  const uint32_t w = m_Specification.Width, h = m_Specification.Height;
  // The most samples asked for that the GPU takes for every kind of attachment here.
  const VkPhysicalDeviceLimits &limits = ctx.GetProperties().limits;
  const VkSampleCountFlags allowed = limits.framebufferColorSampleCounts & limits.framebufferDepthSampleCounts;
  uint32_t samples = 1;
  while (samples * 2 <= std::min(m_Specification.Samples, 8u) && (allowed & (samples * 2)))
    samples *= 2;
  m_Specification.Samples = samples;
  m_SampleCount = (VkSampleCountFlagBits)samples;
  for (const auto &attachment : m_Specification.Attachments.Attachments) {
    if (attachment.TextureFormat == FramebufferTextureFormat::DEPTH24STENCIL8) {
      const VkFormat depth = ctx.GetDepthFormat();
      VkImageAspectFlags aspect = VK_IMAGE_ASPECT_DEPTH_BIT;
      if (depth != VK_FORMAT_D32_SFLOAT)
        aspect |= VK_IMAGE_ASPECT_STENCIL_BIT;
      m_Depth = VulkanUtils::CreateImage(w, h, depth, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, aspect, m_SampleCount);
      continue;
    }
    const VkFormat format = ToVulkan(attachment.TextureFormat);
    CE_API_CHECK(format != VK_FORMAT_UNDEFINED, "Framebuffer attachment format not supported");
    if (format == VK_FORMAT_UNDEFINED)
      continue;
    m_Colors.push_back(VulkanUtils::CreateImage(w, h, format,
                                                VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                                                    VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                                                VK_IMAGE_ASPECT_COLOR_BIT));
    if (samples > 1)
      m_Multisampled.push_back(VulkanUtils::CreateImage(w, h, format,
                                                        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                                                        VK_IMAGE_ASPECT_COLOR_BIT, m_SampleCount));
  }
  CE_ASSERT(m_Colors.size() <= 4);
  m_ImGuiSets.assign(m_Colors.size(), VK_NULL_HANDLE);
}

void VulkanFramebuffer::Destroy() {
  CE_PROFILE_FUNCTION();
  VulkanContext &ctx = VulkanContext::Get();
  for (VkDescriptorSet set : m_ImGuiSets)
    ctx.FreeImGuiTexture(set);
  m_ImGuiSets.clear();
  // ImGui may still show this frame's images (drawn before a resize): readable until they go.
  ctx.RecordOutsideRendering([&](VkCommandBuffer cmd) {
    for (VulkanImage &img : m_Colors)
      if (!VulkanUtils::IsIntegerFormat(img.Format))
        VulkanUtils::Transition(cmd, img, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  });
  for (VulkanImage &img : m_Colors) {
    ctx.UnbindTexture(img.View);
    VulkanUtils::DestroyImageDeferred(img);
  }
  m_Colors.clear();
  for (VulkanImage &img : m_Multisampled)
    VulkanUtils::DestroyImageDeferred(img);
  m_Multisampled.clear();
  VulkanUtils::DestroyImageDeferred(m_Depth);
}

void VulkanFramebuffer::Bind() {
  CE_PROFILE_FUNCTION();
  VulkanContext::Get().BindFramebuffer(this);
  s_Bound = this;
  RenderCommand::NoteViewport(0, 0, m_Specification.Width, m_Specification.Height);
}

void VulkanFramebuffer::BindColorAttachmentTexture(uint32_t index, uint32_t slot) {
  CE_PROFILE_FUNCTION();
  if (index >= m_Colors.size() || VulkanUtils::IsIntegerFormat(m_Colors[index].Format))
    return;
  VulkanContext &ctx = VulkanContext::Get();
  VulkanImage &image = m_Colors[index];
  if (image.Layout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
    ctx.RecordOutsideRendering([&](VkCommandBuffer cmd) {
      VulkanUtils::Transition(cmd, image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    });
  ctx.BindTexture(slot, image.View, ctx.GetDefaultSampler());
}

void VulkanFramebuffer::Unbind() {
  CE_PROFILE_FUNCTION();
  VulkanContext::Get().BindFramebuffer(nullptr);
  if (s_Bound == this)
    s_Bound = nullptr;
}

void VulkanFramebuffer::Resize(uint32_t width, uint32_t height) {
  CE_PROFILE_FUNCTION();
  if (width == 0 || height == 0 || width > kMaxFramebufferSize || height > kMaxFramebufferSize) {
    CE_API_WARN("Attempted to rezize framebuffer to {0}, {1}", width, height);
    return;
  }
  if (width == m_Specification.Width && height == m_Specification.Height && !m_Colors.empty())
    return;
  VulkanContext &ctx = VulkanContext::Get();
  ctx.OnFramebufferInvalidated(this); // (OpenGL's resize leaves no framebuffer bound, too)
  m_Specification.Width = width;
  m_Specification.Height = height;
  Destroy();
  Create();
}

void VulkanFramebuffer::SetSamples(uint32_t samples) {
  CE_PROFILE_FUNCTION();
  samples = std::max(1u, samples);
  if (samples == m_Specification.Samples)
    return;
  VulkanContext::Get().OnFramebufferInvalidated(this);
  m_Specification.Samples = samples;
  Destroy();
  Create();
}

int VulkanFramebuffer::ReadPixel(uint32_t attachmentIndex, int x, int y) {
  CE_PROFILE_FUNCTION();
  CE_ASSERT(attachmentIndex < m_Colors.size());
  if (attachmentIndex >= m_Colors.size() || x < 0 || y < 0 || (uint32_t)x >= m_Specification.Width ||
      (uint32_t)y >= m_Specification.Height)
    return 0;
  VulkanImage &image = m_Colors[attachmentIndex];
  if (image.Layout == VK_IMAGE_LAYOUT_UNDEFINED)
    return 0; // nothing drawn yet
  Readback r = ReadRegion(image, x, y, 1, 1, 4);
  int value = 0;
  std::memcpy(&value, r.Mapped, 4);
  FreeReadback(r);
  return value;
}

int VulkanFramebuffer::ReadPixelLatest(uint32_t attachmentIndex, int x, int y) {
  CE_PROFILE_FUNCTION();
  VulkanContext &ctx = VulkanContext::Get();
  const uint64_t now = ctx.GetFrameSerial();
  // Copies recorded kFramesInFlight frames ago have finished (that frame's fence was waited on
  // when this one began): the newest of them is the answer.
  uint64_t newest = 0;
  for (PixelSlot &slot : m_PixelSlots)
    if (slot.Serial != 0 && now >= slot.Serial + VulkanContext::kFramesInFlight) {
      if (slot.Serial > newest) {
        newest = slot.Serial;
        vmaInvalidateAllocation(ctx.GetAllocator(), slot.Allocation, 0, VK_WHOLE_SIZE);
        std::memcpy(&m_LatestPixel, slot.Mapped, 4);
      }
      slot.Serial = 0;
    }
  if (attachmentIndex >= m_Colors.size() || x < 0 || y < 0 || (uint32_t)x >= m_Specification.Width ||
      (uint32_t)y >= m_Specification.Height)
    return m_LatestPixel;
  VulkanImage &image = m_Colors[attachmentIndex];
  if (image.Layout == VK_IMAGE_LAYOUT_UNDEFINED)
    return m_LatestPixel;
  // This frame's request, into a slot that isn't waiting (one per frame is enough).
  PixelSlot *slot = nullptr;
  for (uint32_t i = 0; i < m_PixelSlots.size() && !slot; ++i) {
    PixelSlot &s = m_PixelSlots[(m_NextPixelSlot + i) % m_PixelSlots.size()];
    if (s.Serial == 0 || s.Serial == now)
      slot = &s;
  }
  if (!slot)
    return m_LatestPixel;
  m_NextPixelSlot = (uint32_t)((slot - m_PixelSlots.data() + 1) % m_PixelSlots.size());
  if (!slot->Buffer) {
    Readback r = CreateReadback(4);
    slot->Buffer = r.Buffer;
    slot->Allocation = r.Allocation;
    slot->Mapped = r.Mapped;
  }
  ctx.RecordOutsideRendering([&](VkCommandBuffer cmd) {
    VulkanUtils::Transition(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    VkBufferImageCopy copy{};
    copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.imageOffset = {x, y, 0};
    copy.imageExtent = {1, 1, 1};
    vkCmdCopyImageToBuffer(cmd, image.Image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, slot->Buffer, 1, &copy);
  });
  slot->Serial = now;
  return m_LatestPixel;
}

void VulkanFramebuffer::ReadColorPixels(uint32_t attachmentIndex, std::vector<uint8_t> &rgba) {
  CE_PROFILE_FUNCTION();
  CE_API_CHECK(attachmentIndex < m_Colors.size(), "No colour attachment {}", attachmentIndex);
  if (attachmentIndex >= m_Colors.size())
    return;
  const uint32_t w = m_Specification.Width, h = m_Specification.Height;
  rgba.assign((size_t)w * h * 4, 0);
  VulkanImage &image = m_Colors[attachmentIndex];
  if (image.Layout == VK_IMAGE_LAYOUT_UNDEFINED || image.Format != VK_FORMAT_R8G8B8A8_UNORM)
    return;
  Readback r = ReadRegion(image, 0, 0, w, h, 4);
  std::memcpy(rgba.data(), r.Mapped, rgba.size());
  FreeReadback(r);
}

void VulkanFramebuffer::ClearAttachment(uint32_t attachmentIndex, int value) {
  CE_PROFILE_FUNCTION();
  CE_ASSERT(attachmentIndex < m_Colors.size());
  VulkanContext::Get().ClearColorAttachment(this, attachmentIndex, value);
}

uint64_t VulkanFramebuffer::GetColorAttachmentImGuiID(uint32_t index) const {
  CE_PROFILE_FUNCTION();
  if (index >= m_Colors.size())
    return 0;
  if (!m_ImGuiSets[index])
    m_ImGuiSets[index] = VulkanContext::Get().CreateImGuiTexture(m_Colors[index].View, VulkanContext::Get().GetDefaultSampler());
  return (uint64_t)m_ImGuiSets[index];
}

void VulkanFramebuffer::PrepareForSampling(VkCommandBuffer cmd) {
  CE_PROFILE_FUNCTION();
  for (VulkanImage &img : m_Colors)
    if (!VulkanUtils::IsIntegerFormat(img.Format))
      VulkanUtils::Transition(cmd, img, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

} // namespace CatEngine
