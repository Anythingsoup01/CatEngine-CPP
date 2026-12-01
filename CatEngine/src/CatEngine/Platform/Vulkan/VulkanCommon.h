#pragma once

#include <vulkan/vulkan.h>

// VMA leak checks at shutdown: statics (icons, cached textures) can outlive the device; their
// memory goes with the process.
#ifndef VMA_ASSERT_LEAK
#define VMA_ASSERT_LEAK(expr)
#endif
#include <vk_mem_alloc.h>

#include <string>

namespace CatEngine {

const char *VulkanResultString(VkResult result);

// Fatal for setup calls, reported for the rest.
#define CE_VK_CHECK(expr)                                                                                              \
  do {                                                                                                                 \
    const VkResult ceVkResult = (expr);                                                                                \
    if (ceVkResult != VK_SUCCESS)                                                                                      \
      CE_API_ERROR("Vulkan: {} failed: {}", #expr, ::CatEngine::VulkanResultString(ceVkResult));                       \
  } while (0)

// An image and its view, with the layout it was last transitioned to (by the commands recorded
// so far: Vulkan's queue runs them in that order).
struct VulkanImage {
  VkImage Image = VK_NULL_HANDLE;
  VmaAllocation Allocation = VK_NULL_HANDLE;
  VkImageView View = VK_NULL_HANDLE;
  VkFormat Format = VK_FORMAT_UNDEFINED;
  VkExtent2D Extent{0, 0};
  VkImageAspectFlags Aspect = VK_IMAGE_ASPECT_COLOR_BIT;
  VkImageLayout Layout = VK_IMAGE_LAYOUT_UNDEFINED;
  VkSampleCountFlagBits Samples = VK_SAMPLE_COUNT_1_BIT;

  bool IsValid() const { return Image != VK_NULL_HANDLE; }
};

namespace VulkanUtils {

VulkanImage CreateImage(uint32_t width, uint32_t height, VkFormat format, VkImageUsageFlags usage,
                        VkImageAspectFlags aspect, VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT);
// Destroyed once the frames using it are done.
void DestroyImageDeferred(VulkanImage &image);
// Records a barrier moving `image` to `layout` (nothing if it's already there).
void Transition(VkCommandBuffer cmd, VulkanImage &image, VkImageLayout layout);
bool IsDepthFormat(VkFormat format);
bool IsIntegerFormat(VkFormat format);

} // namespace VulkanUtils

} // namespace CatEngine
