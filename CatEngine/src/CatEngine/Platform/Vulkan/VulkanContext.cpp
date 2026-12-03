#include "cepch.h" // IWYU pragma: keep

#include "VulkanContext.h"

#include "VulkanBuffer.h"
#include "VulkanFramebuffer.h"
#include "VulkanShader.h"

#include <GLFW/glfw3.h>

// (glfw3.h declares this only when vulkan.h came first; here it may already have been included.)
extern "C" VkResult glfwCreateWindowSurface(VkInstance instance, GLFWwindow *window, const VkAllocationCallbacks *allocator,
                                           VkSurfaceKHR *surface);

#include <cstring>

namespace CatEngine {

VulkanContext *VulkanContext::s_Instance = nullptr;

namespace {

constexpr VkDeviceSize kChunkSize = 4ull * 1024 * 1024; // per-frame ring memory, grown in these

// The validation layer checks every Vulkan call, which costs a lot of CPU time: on in a Debug
// build, otherwise only with CE_VULKAN_VALIDATION=1 (and CE_VULKAN_VALIDATION=0 turns it off).
bool WantValidation() {
  if (const char *env = std::getenv("CE_VULKAN_VALIDATION"); env && *env)
    return env[0] == '1';
#ifdef CE_DEBUG
  return true;
#else
  return false;
#endif
}

VKAPI_ATTR VkBool32 VKAPI_CALL DebugCallback(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                             VkDebugUtilsMessageTypeFlagsEXT, const VkDebugUtilsMessengerCallbackDataEXT *data,
                                             void *) {
  // OpenGL's habit, kept: shaders write the entity ID even to targets without that attachment.
  if (data->pMessage && std::strstr(data->pMessage, "this write is unused"))
    return VK_FALSE;
  if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT)
    CE_API_ERROR("Vulkan: {}", data->pMessage);
  else if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT)
    CE_API_WARN("Vulkan: {}", data->pMessage);
  return VK_FALSE;
}

bool HasLayer(const char *name) {
  uint32_t count = 0;
  vkEnumerateInstanceLayerProperties(&count, nullptr);
  std::vector<VkLayerProperties> layers(count);
  vkEnumerateInstanceLayerProperties(&count, layers.data());
  for (const auto &l : layers)
    if (std::strcmp(l.layerName, name) == 0)
      return true;
  return false;
}

bool HasDeviceExtension(VkPhysicalDevice device, const char *name) {
  uint32_t count = 0;
  vkEnumerateDeviceExtensionProperties(device, nullptr, &count, nullptr);
  std::vector<VkExtensionProperties> extensions(count);
  vkEnumerateDeviceExtensionProperties(device, nullptr, &count, extensions.data());
  for (const auto &e : extensions)
    if (std::strcmp(e.extensionName, name) == 0)
      return true;
  return false;
}

// A Vulkan 1.3 device with a graphics queue and swapchains; score: discrete GPUs first.
int ScoreDevice(VkPhysicalDevice device, uint32_t &family) {
  VkPhysicalDeviceProperties props;
  vkGetPhysicalDeviceProperties(device, &props);
  if (props.apiVersion < VK_API_VERSION_1_3 || !HasDeviceExtension(device, VK_KHR_SWAPCHAIN_EXTENSION_NAME))
    return -1;
  uint32_t count = 0;
  vkGetPhysicalDeviceQueueFamilyProperties(device, &count, nullptr);
  std::vector<VkQueueFamilyProperties> families(count);
  vkGetPhysicalDeviceQueueFamilyProperties(device, &count, families.data());
  for (uint32_t i = 0; i < count; ++i)
    if (families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
      family = i;
      return props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 2 : 1;
    }
  return -1;
}

} // namespace

const char *VulkanResultString(VkResult result) {
  switch (result) {
  case VK_SUCCESS: return "VK_SUCCESS";
  case VK_NOT_READY: return "VK_NOT_READY";
  case VK_TIMEOUT: return "VK_TIMEOUT";
  case VK_SUBOPTIMAL_KHR: return "VK_SUBOPTIMAL_KHR";
  case VK_ERROR_OUT_OF_HOST_MEMORY: return "VK_ERROR_OUT_OF_HOST_MEMORY";
  case VK_ERROR_OUT_OF_DEVICE_MEMORY: return "VK_ERROR_OUT_OF_DEVICE_MEMORY";
  case VK_ERROR_INITIALIZATION_FAILED: return "VK_ERROR_INITIALIZATION_FAILED";
  case VK_ERROR_DEVICE_LOST: return "VK_ERROR_DEVICE_LOST";
  case VK_ERROR_LAYER_NOT_PRESENT: return "VK_ERROR_LAYER_NOT_PRESENT";
  case VK_ERROR_EXTENSION_NOT_PRESENT: return "VK_ERROR_EXTENSION_NOT_PRESENT";
  case VK_ERROR_FEATURE_NOT_PRESENT: return "VK_ERROR_FEATURE_NOT_PRESENT";
  case VK_ERROR_INCOMPATIBLE_DRIVER: return "VK_ERROR_INCOMPATIBLE_DRIVER";
  case VK_ERROR_OUT_OF_DATE_KHR: return "VK_ERROR_OUT_OF_DATE_KHR";
  case VK_ERROR_SURFACE_LOST_KHR: return "VK_ERROR_SURFACE_LOST_KHR";
  case VK_ERROR_OUT_OF_POOL_MEMORY: return "VK_ERROR_OUT_OF_POOL_MEMORY";
  case VK_ERROR_FRAGMENTED_POOL: return "VK_ERROR_FRAGMENTED_POOL";
  default: return "VkResult error";
  }
}

// ---- Support check ---------------------------------------------------------------------------

bool VulkanContext::IsSupported(std::string *why) {
  VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
  app.apiVersion = VK_API_VERSION_1_3;
  VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
  info.pApplicationInfo = &app;
  VkInstance instance = VK_NULL_HANDLE;
  if (vkCreateInstance(&info, nullptr, &instance) != VK_SUCCESS) {
    if (why)
      *why = "no Vulkan driver (vkCreateInstance failed)";
    return false;
  }
  uint32_t count = 0;
  vkEnumeratePhysicalDevices(instance, &count, nullptr);
  std::vector<VkPhysicalDevice> devices(count);
  vkEnumeratePhysicalDevices(instance, &count, devices.data());
  bool found = false;
  for (VkPhysicalDevice d : devices) {
    uint32_t family;
    found |= ScoreDevice(d, family) >= 0;
  }
  vkDestroyInstance(instance, nullptr);
  if (!found && why)
    *why = "no GPU supports Vulkan 1.3 with a graphics queue";
  return found;
}

// ---- Setup -----------------------------------------------------------------------------------

VulkanContext::VulkanContext() { s_Instance = this; }

void VulkanContext::MakeContextCurrent(GLFWwindow *window) { m_Window = window; }

void VulkanContext::Init() {
  CreateInstance();
  CE_VK_CHECK(glfwCreateWindowSurface(m_Instance, m_Window, nullptr, &m_Surface));
  PickDevice();
  CreateDevice();
  CreateSwapchain(WindowSize());
  m_WindowFormat = m_SwapchainFormat;
  CreateFrameResources();
  m_PresentThread = std::thread([this] { PresentThread(); });
  BeginFrame(); // (recording is always open: resources made from here on can record uploads)
  CreateSharedObjects();
  CE_API_INFO("Vulkan renderer: {} (Vulkan {}.{})", m_Properties.deviceName, VK_API_VERSION_MAJOR(m_Properties.apiVersion),
              VK_API_VERSION_MINOR(m_Properties.apiVersion));
}

void VulkanContext::CreateInstance() {
  VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
  app.pApplicationName = "CatEngine";
  app.pEngineName = "CatEngine";
  app.apiVersion = VK_API_VERSION_1_3;

  uint32_t glfwCount = 0;
  const char **glfwExtensions = glfwGetRequiredInstanceExtensions(&glfwCount);
  std::vector<const char *> extensions(glfwExtensions, glfwExtensions + glfwCount);
  // Sharing images with other programs' code (OpenXR runtimes, capture tools): what they check is
  // enabled by name, though Vulkan 1.1 made it core. Only those the driver lists.
  {
    uint32_t count = 0;
    vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr);
    std::vector<VkExtensionProperties> available(count);
    vkEnumerateInstanceExtensionProperties(nullptr, &count, available.data());
    for (const char *interop : {"VK_KHR_external_memory_capabilities", "VK_KHR_external_semaphore_capabilities",
                                "VK_KHR_external_fence_capabilities", "VK_KHR_get_physical_device_properties2"})
      if (std::any_of(available.begin(), available.end(), [&](const auto &e) { return std::strcmp(e.extensionName, interop) == 0; }) &&
          std::none_of(extensions.begin(), extensions.end(), [&](const char *e) { return std::strcmp(e, interop) == 0; }))
        extensions.push_back(interop);
  }
  std::vector<const char *> layers;
  const bool validation = WantValidation() && HasLayer("VK_LAYER_KHRONOS_validation");
  if (validation) {
    layers.push_back("VK_LAYER_KHRONOS_validation");
    extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
  }

  VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
  info.pApplicationInfo = &app;
  info.enabledExtensionCount = (uint32_t)extensions.size();
  info.ppEnabledExtensionNames = extensions.data();
  info.enabledLayerCount = (uint32_t)layers.size();
  info.ppEnabledLayerNames = layers.data();
  CE_VK_CHECK(vkCreateInstance(&info, nullptr, &m_Instance));

  if (validation) {
    VkDebugUtilsMessengerCreateInfoEXT messenger{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
    messenger.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    messenger.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                            VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    messenger.pfnUserCallback = DebugCallback;
    auto create = (PFN_vkCreateDebugUtilsMessengerEXT)vkGetInstanceProcAddr(m_Instance, "vkCreateDebugUtilsMessengerEXT");
    if (create)
      create(m_Instance, &messenger, nullptr, &m_Messenger);
  }
}

void VulkanContext::PickDevice() {
  uint32_t count = 0;
  vkEnumeratePhysicalDevices(m_Instance, &count, nullptr);
  std::vector<VkPhysicalDevice> devices(count);
  vkEnumeratePhysicalDevices(m_Instance, &count, devices.data());
  int best = -1;
  for (VkPhysicalDevice d : devices) {
    uint32_t family = 0;
    const int score = ScoreDevice(d, family);
    VkBool32 present = VK_FALSE;
    if (score >= 0)
      vkGetPhysicalDeviceSurfaceSupportKHR(d, family, m_Surface, &present);
    if (score > best && present) {
      best = score;
      m_PhysicalDevice = d;
      m_QueueFamily = family;
    }
  }
  CE_API_ASSERT(m_PhysicalDevice, "No GPU can run the Vulkan renderer (Vulkan 1.3, presenting to the window)");
  vkGetPhysicalDeviceProperties(m_PhysicalDevice, &m_Properties);

  // Depth: D24S8 where the GPU has it, D32S8 otherwise (AMD).
  for (VkFormat f : {VK_FORMAT_D24_UNORM_S8_UINT, VK_FORMAT_D32_SFLOAT_S8_UINT, VK_FORMAT_D32_SFLOAT}) {
    VkFormatProperties props;
    vkGetPhysicalDeviceFormatProperties(m_PhysicalDevice, f, &props);
    if (props.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) {
      m_DepthFormat = f;
      break;
    }
  }
}

void VulkanContext::CreateDevice() {
  VkPhysicalDeviceFeatures supported;
  vkGetPhysicalDeviceFeatures(m_PhysicalDevice, &supported);
  m_WideLines = supported.wideLines;
  m_IndependentBlend = supported.independentBlend;

  VkPhysicalDeviceDepthClipControlFeaturesEXT clipQuery{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEPTH_CLIP_CONTROL_FEATURES_EXT};
  VkPhysicalDeviceFeatures2 query{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
  const bool clipExtension = HasDeviceExtension(m_PhysicalDevice, VK_EXT_DEPTH_CLIP_CONTROL_EXTENSION_NAME);
  if (clipExtension)
    query.pNext = &clipQuery;
  vkGetPhysicalDeviceFeatures2(m_PhysicalDevice, &query);
  m_DepthClipControl = clipExtension && clipQuery.depthClipControl;

  std::vector<const char *> extensions = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
  if (HasDeviceExtension(m_PhysicalDevice, VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME))
    extensions.push_back(VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME); // (ImGui's backend asks for it by name)
  // Sharing images with other programs' code on this device (OpenXR runtimes, capture tools): what
  // they ask for beyond Vulkan 1.3's core, when the driver has it.
  // (as they ask for them: by name, core in 1.3 or not; SteamVR refuses a session otherwise)
  for (const char *interop : {VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME, VK_KHR_EXTERNAL_SEMAPHORE_FD_EXTENSION_NAME,
                              VK_KHR_EXTERNAL_FENCE_FD_EXTENSION_NAME, "VK_KHR_external_memory", "VK_KHR_external_semaphore",
                              "VK_KHR_external_fence", "VK_KHR_timeline_semaphore", "VK_KHR_dedicated_allocation",
                              "VK_KHR_get_memory_requirements2", "VK_KHR_image_format_list"})
    if (HasDeviceExtension(m_PhysicalDevice, interop))
      extensions.push_back(interop);
  if (m_DepthClipControl)
    extensions.push_back(VK_EXT_DEPTH_CLIP_CONTROL_EXTENSION_NAME);

  VkPhysicalDeviceDepthClipControlFeaturesEXT clip{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEPTH_CLIP_CONTROL_FEATURES_EXT};
  clip.depthClipControl = VK_TRUE;
  // Timeline semaphores: OpenXR runtimes sync with them on our device.
  VkPhysicalDeviceVulkan12Features have12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
  VkPhysicalDeviceFeatures2 query12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
  query12.pNext = &have12;
  vkGetPhysicalDeviceFeatures2(m_PhysicalDevice, &query12);
  VkPhysicalDeviceVulkan12Features v12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
  v12.timelineSemaphore = have12.timelineSemaphore;
  // An OpenXR runtime's own shaders on our device (SteamVR's) write the layer and viewport index
  // from vertex shaders: allowed only with these on.
  v12.shaderOutputLayer = have12.shaderOutputLayer;
  v12.shaderOutputViewportIndex = have12.shaderOutputViewportIndex;
  VkPhysicalDeviceVulkan13Features v13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
  v13.pNext = &v12;
  v13.dynamicRendering = VK_TRUE;
  v13.synchronization2 = VK_TRUE;
  v13.shaderDemoteToHelperInvocation = VK_TRUE; // (shaderc compiles `discard` to it; core in 1.3)
  if (m_DepthClipControl)
    v12.pNext = &clip;
  VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
  features.pNext = &v13;
  features.features.wideLines = m_WideLines;
  features.features.independentBlend = m_IndependentBlend;
  features.features.samplerAnisotropy = supported.samplerAnisotropy;
  // (OpenXR runtimes' own shaders on this device use these: SteamVR's compositor declares
  // the Geometry capability, so a device without the feature on fails its validation)
  features.features.geometryShader = supported.geometryShader;
  features.features.multiViewport = supported.multiViewport;

  const float priority = 1.0f;
  VkDeviceQueueCreateInfo queue{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
  queue.queueFamilyIndex = m_QueueFamily;
  queue.queueCount = 1;
  queue.pQueuePriorities = &priority;

  VkDeviceCreateInfo info{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
  info.pNext = &features;
  info.queueCreateInfoCount = 1;
  info.pQueueCreateInfos = &queue;
  info.enabledExtensionCount = (uint32_t)extensions.size();
  info.ppEnabledExtensionNames = extensions.data();
  CE_VK_CHECK(vkCreateDevice(m_PhysicalDevice, &info, nullptr, &m_Device));
  vkGetDeviceQueue(m_Device, m_QueueFamily, 0, &m_Queue);

  VmaAllocatorCreateInfo allocator{};
  allocator.vulkanApiVersion = VK_API_VERSION_1_3;
  allocator.instance = m_Instance;
  allocator.physicalDevice = m_PhysicalDevice;
  allocator.device = m_Device;
  CE_VK_CHECK(vmaCreateAllocator(&allocator, &m_Allocator));
}

// (On the present thread once running, which has the queue to itself here, idle: nothing in
// flight uses the old images.)
void VulkanContext::CreateSwapchain(VkExtent2D windowSize) {
  VkSurfaceCapabilitiesKHR caps;
  vkGetPhysicalDeviceSurfaceCapabilitiesKHR(m_PhysicalDevice, m_Surface, &caps);
  VkExtent2D extent = caps.currentExtent;
  if (extent.width == UINT32_MAX) // the window decides (Wayland)
    extent = {std::clamp(windowSize.width, caps.minImageExtent.width, caps.maxImageExtent.width),
              std::clamp(windowSize.height, caps.minImageExtent.height, caps.maxImageExtent.height)};
  m_SwapchainExtent = extent;
  m_SwapchainDirty = false;
  if (extent.width == 0 || extent.height == 0)
    return; // minimized: no swapchain until it has a size

  uint32_t count = 0;
  vkGetPhysicalDeviceSurfaceFormatsKHR(m_PhysicalDevice, m_Surface, &count, nullptr);
  std::vector<VkSurfaceFormatKHR> formats(count);
  vkGetPhysicalDeviceSurfaceFormatsKHR(m_PhysicalDevice, m_Surface, &count, formats.data());
  VkSurfaceFormatKHR format = formats.front();
  for (const auto &f : formats) // UNORM, as OpenGL's default framebuffer (the editor's colours are picked for it)
    if ((f.format == VK_FORMAT_B8G8R8A8_UNORM || f.format == VK_FORMAT_R8G8B8A8_UNORM) &&
        f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
      format = f;
      break;
    }
  m_SwapchainFormat = format.format;

  vkGetPhysicalDeviceSurfacePresentModesKHR(m_PhysicalDevice, m_Surface, &count, nullptr);
  std::vector<VkPresentModeKHR> modes(count);
  vkGetPhysicalDeviceSurfacePresentModesKHR(m_PhysicalDevice, m_Surface, &count, modes.data());
  VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR; // vsync, always there
  if (!m_VSync)
    for (VkPresentModeKHR m : {VK_PRESENT_MODE_MAILBOX_KHR, VK_PRESENT_MODE_IMMEDIATE_KHR})
      if (std::find(modes.begin(), modes.end(), m) != modes.end()) {
        mode = m;
        break;
      }

  m_SwapchainMinImageCount = std::max(2u, caps.minImageCount);
  uint32_t images = caps.minImageCount + 1;
  if (caps.maxImageCount > 0)
    images = std::min(images, caps.maxImageCount);

  VkSwapchainCreateInfoKHR info{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
  info.surface = m_Surface;
  info.minImageCount = images;
  info.imageFormat = format.format;
  info.imageColorSpace = format.colorSpace;
  info.imageExtent = extent;
  info.imageArrayLayers = 1;
  info.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
  info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
  info.preTransform = caps.currentTransform;
#ifdef CE_PLATFORM_ANDROID
  // Unrotated: the compositor turns it to the screen (the game draws as if the screen were
  // never turned).
  if (caps.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR)
    info.preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
#endif
  // Opaque where the platform offers it (Android's often offer only "inherit").
  info.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
  for (VkCompositeAlphaFlagBitsKHR alpha : {VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR, VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR,
                                            VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR, VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR})
    if (caps.supportedCompositeAlpha & alpha) {
      info.compositeAlpha = alpha;
      break;
    }
  info.presentMode = mode;
  info.clipped = VK_TRUE;
  info.oldSwapchain = m_Swapchain;
  VkSwapchainKHR swapchain = VK_NULL_HANDLE;
  CE_VK_CHECK(vkCreateSwapchainKHR(m_Device, &info, nullptr, &swapchain));
  DestroySwapchain(); // (the old one, now retired)
  m_Swapchain = swapchain;

  vkGetSwapchainImagesKHR(m_Device, m_Swapchain, &count, nullptr);
  std::vector<VkImage> handles(count);
  vkGetSwapchainImagesKHR(m_Device, m_Swapchain, &count, handles.data());
  for (VkImage image : handles) {
    VulkanImage img;
    img.Image = image;
    img.Format = format.format;
    img.Extent = extent;
    VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    view.image = image;
    view.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view.format = format.format;
    view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    CE_VK_CHECK(vkCreateImageView(m_Device, &view, nullptr, &img.View));
    m_SwapchainImages.push_back(img);
    VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    VkSemaphore finished;
    vkCreateSemaphore(m_Device, &semaphore, nullptr, &finished);
    m_RenderFinished.push_back(finished);
  }
  m_SwapchainImageCount = (uint32_t)m_SwapchainImages.size();
}

void VulkanContext::DestroySwapchain() {
  for (VulkanImage &img : m_SwapchainImages)
    vkDestroyImageView(m_Device, img.View, nullptr);
  for (VkSemaphore s : m_RenderFinished)
    vkDestroySemaphore(m_Device, s, nullptr);
  m_SwapchainImages.clear();
  m_RenderFinished.clear();
  if (m_Swapchain)
    vkDestroySwapchainKHR(m_Device, m_Swapchain, nullptr);
  m_Swapchain = VK_NULL_HANDLE;
}

void VulkanContext::CreateFrameResources() {
  for (Frame &f : m_Frames) {
    VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pool.queueFamilyIndex = m_QueueFamily;
    pool.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
    CE_VK_CHECK(vkCreateCommandPool(m_Device, &pool, nullptr, &f.Pool));
    VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    fence.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    CE_VK_CHECK(vkCreateFence(m_Device, &fence, nullptr, &f.Fence));
    VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    CE_VK_CHECK(vkCreateSemaphore(m_Device, &semaphore, nullptr, &f.ImageAvailable));
    CE_VK_CHECK(vkCreateCommandPool(m_Device, &pool, nullptr, &f.PresentPool));
    VkCommandBufferAllocateInfo alloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    alloc.commandPool = f.PresentPool;
    alloc.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    alloc.commandBufferCount = 1;
    CE_VK_CHECK(vkAllocateCommandBuffers(m_Device, &alloc, &f.PresentCmd));
  }
}

void VulkanContext::CreateSharedObjects() {
  // One set layout for every engine shader: uniform blocks (0 Camera, 1 Globals, 3 Object,
  // 4 Lighting) and 2 the textures.
  VkDescriptorSetLayoutBinding bindings[kBindingCount]{};
  for (uint32_t b = 0; b < kBindingCount; ++b)
    bindings[b] = IsUniformBinding(b)
                      ? VkDescriptorSetLayoutBinding{b, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1,
                                                     VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}
                      : VkDescriptorSetLayoutBinding{b, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kTextureSlots,
                                                     VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
  VkDescriptorSetLayoutCreateInfo setInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  setInfo.bindingCount = kBindingCount;
  setInfo.pBindings = bindings;
  CE_VK_CHECK(vkCreateDescriptorSetLayout(m_Device, &setInfo, nullptr, &m_SetLayout));
  VkPipelineLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  layoutInfo.setLayoutCount = 1;
  layoutInfo.pSetLayouts = &m_SetLayout;
  CE_VK_CHECK(vkCreatePipelineLayout(m_Device, &layoutInfo, nullptr, &m_PipelineLayout));

  VkSamplerCreateInfo sampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
  sampler.magFilter = sampler.minFilter = VK_FILTER_LINEAR;
  sampler.addressModeU = sampler.addressModeV = sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  sampler.maxLod = VK_LOD_CLAMP_NONE;
  CE_VK_CHECK(vkCreateSampler(m_Device, &sampler, nullptr, &m_DefaultSampler));

  // White, for texture slots nothing is bound to (as OpenGL samples an unbound unit).
  m_WhiteImage = VulkanUtils::CreateImage(1, 1, VK_FORMAT_R8G8B8A8_UNORM,
                                          VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
  Transient staging = AllocateTransient(4);
  const uint32_t white = 0xFFFFFFFF;
  std::memcpy(staging.Mapped, &white, 4);
  RecordOutsideRendering([&](VkCommandBuffer cmd) {
    VulkanUtils::Transition(cmd, m_WhiteImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkBufferImageCopy copy{};
    copy.bufferOffset = staging.Offset;
    copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.imageExtent = {1, 1, 1};
    vkCmdCopyBufferToImage(cmd, staging.Buffer, m_WhiteImage.Image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
    VulkanUtils::Transition(cmd, m_WhiteImage, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  });

  // Zeros, for uniform blocks nothing has set yet.
  VkBufferCreateInfo buffer{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
  buffer.size = kZeroBufferSize;
  buffer.usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
  VmaAllocationCreateInfo alloc{};
  alloc.usage = VMA_MEMORY_USAGE_AUTO;
  alloc.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
  VmaAllocationInfo info;
  CE_VK_CHECK(vmaCreateBuffer(m_Allocator, &buffer, &alloc, &m_ZeroBuffer, &m_ZeroAllocation, &info));
  std::memset(info.pMappedData, 0, kZeroBufferSize);
  for (auto &u : m_Uniforms)
    u = {m_ZeroBuffer, 0, kZeroBufferSize};

  // ImGui's texture layout (imgui_impl_vulkan): one combined image sampler, fragment stage.
  VkDescriptorSetLayoutBinding imguiBinding{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT,
                                            nullptr};
  VkDescriptorSetLayoutCreateInfo imguiInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  imguiInfo.bindingCount = 1;
  imguiInfo.pBindings = &imguiBinding;
  CE_VK_CHECK(vkCreateDescriptorSetLayout(m_Device, &imguiInfo, nullptr, &m_ImGuiSetLayout));
}

VkDescriptorSet VulkanContext::CreateImGuiTexture(VkImageView view, VkSampler sampler) {
  VkDescriptorSet set = VK_NULL_HANDLE;
  for (size_t attempt = 0; attempt <= m_ImGuiPools.size() && !set; ++attempt) {
    if (attempt == m_ImGuiPools.size()) {
      VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1024};
      VkDescriptorPoolCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
      info.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
      info.maxSets = 1024;
      info.poolSizeCount = 1;
      info.pPoolSizes = &size;
      VkDescriptorPool pool;
      CE_VK_CHECK(vkCreateDescriptorPool(m_Device, &info, nullptr, &pool));
      m_ImGuiPools.push_back(pool);
    }
    VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    alloc.descriptorPool = m_ImGuiPools[attempt];
    alloc.descriptorSetCount = 1;
    alloc.pSetLayouts = &m_ImGuiSetLayout;
    if (vkAllocateDescriptorSets(m_Device, &alloc, &set) == VK_SUCCESS)
      m_ImGuiSetPools[set] = m_ImGuiPools[attempt];
    else
      set = VK_NULL_HANDLE;
  }
  if (!set)
    return VK_NULL_HANDLE;
  VkDescriptorImageInfo image{sampler, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
  VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
  write.dstSet = set;
  write.descriptorCount = 1;
  write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
  write.pImageInfo = &image;
  vkUpdateDescriptorSets(m_Device, 1, &write, 0, nullptr);
  return set;
}

void VulkanContext::FreeImGuiTexture(VkDescriptorSet set) {
  if (!set)
    return;
  auto it = m_ImGuiSetPools.find(set);
  if (it == m_ImGuiSetPools.end())
    return;
  VkDescriptorPool pool = it->second;
  m_ImGuiSetPools.erase(it);
  Defer([device = m_Device, pool, set] { vkFreeDescriptorSets(device, pool, 1, &set); });
}

VulkanContext::~VulkanContext() {
  if (m_PresentThread.joinable()) {
    {
      std::lock_guard<std::mutex> lock(m_PresentMutex);
      m_PresentStop = true;
    }
    m_PresentWake.notify_all();
    m_PresentThread.join();
  }
  if (m_Device) {
    vkDeviceWaitIdle(m_Device);
    delete m_DefaultTarget;
    m_DefaultTarget = nullptr;
    VulkanUtils::DestroyImageDeferred(m_WhiteImage);
    for (auto &[key, pipeline] : m_Pipelines)
      vkDestroyPipeline(m_Device, pipeline, nullptr);
    m_Pipelines.clear();
    for (Frame &f : m_Frames) {
      for (auto &fn : f.Deletions)
        fn();
      f.Deletions.clear();
      for (VkDescriptorPool p : f.DescriptorPools)
        vkDestroyDescriptorPool(m_Device, p, nullptr);
      for (auto &chunk : f.Chunks)
        vmaDestroyBuffer(m_Allocator, chunk.Buffer, chunk.Allocation);
      vkDestroyCommandPool(m_Device, f.Pool, nullptr);
      vkDestroyFence(m_Device, f.Fence, nullptr);
      vkDestroySemaphore(m_Device, f.ImageAvailable, nullptr);
      vkDestroyCommandPool(m_Device, f.PresentPool, nullptr);
    }
    for (VkFence f : m_FlushFences)
      vkDestroyFence(m_Device, f, nullptr);
    for (auto &[handle, destroy] : m_Live)
      destroy();
    m_Live.clear();
    if (m_ZeroBuffer)
      vmaDestroyBuffer(m_Allocator, m_ZeroBuffer, m_ZeroAllocation);
    for (VkDescriptorPool p : m_ImGuiPools)
      vkDestroyDescriptorPool(m_Device, p, nullptr);
    vkDestroyDescriptorSetLayout(m_Device, m_ImGuiSetLayout, nullptr);
    vkDestroySampler(m_Device, m_DefaultSampler, nullptr);
    vkDestroyPipelineLayout(m_Device, m_PipelineLayout, nullptr);
    vkDestroyDescriptorSetLayout(m_Device, m_SetLayout, nullptr);
    DestroySwapchain();
    vmaDestroyAllocator(m_Allocator);
    vkDestroyDevice(m_Device, nullptr);
  }
  if (m_Surface)
    vkDestroySurfaceKHR(m_Instance, m_Surface, nullptr);
  if (m_Messenger) {
    auto destroy = (PFN_vkDestroyDebugUtilsMessengerEXT)vkGetInstanceProcAddr(m_Instance, "vkDestroyDebugUtilsMessengerEXT");
    if (destroy)
      destroy(m_Instance, m_Messenger, nullptr);
  }
  if (m_Instance)
    vkDestroyInstance(m_Instance, nullptr);
  s_Instance = nullptr; // (resources released after this leave their handles: the device is gone)
}

// ---- Frames ----------------------------------------------------------------------------------

void VulkanContext::BeginFrame() {
  Frame &f = m_Frames[m_FrameIndex];
  vkWaitForFences(m_Device, 1, &f.Fence, VK_TRUE, UINT64_MAX);
  vkResetFences(m_Device, 1, &f.Fence);
  std::vector<std::function<void()>> deletions;
  deletions.swap(f.Deletions);
  for (auto &fn : deletions)
    fn();
  for (size_t i = 0; i < f.DescriptorPoolUsed && i < f.DescriptorPools.size(); ++i)
    vkResetDescriptorPool(m_Device, f.DescriptorPools[i], 0);
  f.DescriptorPoolUsed = 0;
  for (auto &chunk : f.Chunks)
    chunk.Used = 0;
  vkResetCommandPool(m_Device, f.Pool, 0);
  f.Used = 0;
  m_DefaultTargetUsed = false;
  m_Rendering = false;
  ++m_FrameSerial; // (uniform blocks are copied into this frame's memory when next drawn with)
  BeginCommandBuffer();
}

void VulkanContext::BeginCommandBuffer() {
  Frame &f = m_Frames[m_FrameIndex];
  if (f.Used == f.Buffers.size()) {
    VkCommandBufferAllocateInfo alloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    alloc.commandPool = f.Pool;
    alloc.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    alloc.commandBufferCount = 1;
    VkCommandBuffer cmd;
    CE_VK_CHECK(vkAllocateCommandBuffers(m_Device, &alloc, &cmd));
    f.Buffers.push_back(cmd);
  }
  m_Cmd = f.Buffers[f.Used++];
  VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  CE_VK_CHECK(vkBeginCommandBuffer(m_Cmd, &begin));
  m_BoundPipeline = VK_NULL_HANDLE;
}

void VulkanContext::Submit(VkFence fence) {
  CE_VK_CHECK(vkEndCommandBuffer(m_Cmd));
  VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
  submit.commandBufferCount = 1;
  submit.pCommandBuffers = &m_Cmd;
  {
    auto queue = LockQueue();
    CE_VK_CHECK(vkQueueSubmit(m_Queue, 1, &submit, fence));
  }
  m_Cmd = VK_NULL_HANDLE;
}

void VulkanContext::Flush(bool wait) {
  EndRendering();
  VkFence fence = VK_NULL_HANDLE;
  if (wait) {
    if (m_FlushFences.empty()) {
      VkFenceCreateInfo info{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
      vkCreateFence(m_Device, &info, nullptr, &fence);
    } else {
      fence = m_FlushFences.back();
      m_FlushFences.pop_back();
    }
  }
  Submit(fence);
  if (fence) {
    vkWaitForFences(m_Device, 1, &fence, VK_TRUE, UINT64_MAX);
    vkResetFences(m_Device, 1, &fence);
    m_FlushFences.push_back(fence);
  }
  BeginCommandBuffer();
}

void VulkanContext::RecordOutsideRendering(const std::function<void(VkCommandBuffer)> &fn) {
  EndRendering();
  fn(m_Cmd);
}

void VulkanContext::SwapBuffers() {
  CE_PROFILE_FUNCTION();
  EndRendering();
  Frame &f = m_Frames[m_FrameIndex];
  // A new window (Android, back from the background): everything on the old one goes.
  if (m_SurfaceReplaced) {
    m_SurfaceReplaced = false;
    WaitForPresents();
    {
      auto queue = LockQueue();
      vkQueueWaitIdle(m_Queue);
      DestroySwapchain();
    }
    vkDestroySurfaceKHR(m_Instance, m_Surface, nullptr);
    m_Surface = VK_NULL_HANDLE;
    CE_VK_CHECK(glfwCreateWindowSurface(m_Instance, m_Window, nullptr, &m_Surface));
    m_SwapchainDirty = true;
  }
  const bool window = std::exchange(m_WindowDrawn, false);
  // Drawn for the window: the present thread submits the copy into the swapchain, and that
  // signals the frame's fence (it's done when both are). Otherwise this does.
  Submit(window ? VK_NULL_HANDLE : f.Fence);
  if (window) {
    WriteCapture();
    {
      std::lock_guard<std::mutex> lock(m_PresentMutex);
      m_PresentJobs.push_back({m_FrameIndex, WindowSize()});
    }
    m_PresentWake.notify_one();
    ++m_PresentedFrames;
  }
  m_FrameIndex = (m_FrameIndex + 1) % kFramesInFlight;
  BeginFrame(); // (waits for the frame kFramesInFlight back: the main thread stays that close)
}

// ---- The present thread ----------------------------------------------------------------------

void VulkanContext::PresentThread() {
  while (true) {
    PresentJob job;
    {
      std::unique_lock<std::mutex> lock(m_PresentMutex);
      m_PresentWake.wait(lock, [this] { return m_PresentStop || !m_PresentJobs.empty(); });
      if (m_PresentJobs.empty())
        return; // (stopping, with nothing left)
      job = m_PresentJobs.front();
      m_PresentJobs.pop_front();
      m_PresentBusy = true;
    }
    Present(job);
    {
      std::lock_guard<std::mutex> lock(m_PresentMutex);
      m_PresentBusy = false;
    }
    m_PresentDone.notify_all();
  }
}

void VulkanContext::WaitForPresents() {
  if (!m_PresentThread.joinable())
    return;
  std::unique_lock<std::mutex> lock(m_PresentMutex);
  m_PresentDone.wait(lock, [this] { return m_PresentJobs.empty() && !m_PresentBusy; });
}

void VulkanContext::WaitIdle() {
  WaitForPresents();
  auto queue = LockQueue();
  vkDeviceWaitIdle(m_Device);
}

void VulkanContext::Present(const PresentJob &job) {
  CE_PROFILE_FUNCTION();
  Frame &f = m_Frames[job.Frame];
  // The window's size changed (or the swapchain went out of date): a new swapchain.
  CheckSwapchainSize(job.WindowSize);
  auto recreate = [&] {
    auto queue = LockQueue();
    vkQueueWaitIdle(m_Queue); // (nothing in flight may use the old images)
    CreateSwapchain(job.WindowSize);
  };
  if (m_SwapchainDirty || !m_Swapchain)
    recreate();
  bool acquired = false;
  uint32_t index = 0;
  for (int attempt = 0; attempt < 2 && m_Swapchain && !acquired; ++attempt) {
    // (Waits here for the display: the main thread is already on the next frame.)
    const VkResult result = vkAcquireNextImageKHR(m_Device, m_Swapchain, UINT64_MAX, f.ImageAvailable, VK_NULL_HANDLE, &index);
    if (result == VK_SUCCESS || result == VK_SUBOPTIMAL_KHR) {
      if (result == VK_SUBOPTIMAL_KHR)
        m_SwapchainDirty = true;
      acquired = true;
    } else if (result == VK_ERROR_OUT_OF_DATE_KHR) {
      recreate();
    } else {
      CE_API_ERROR("Vulkan: vkAcquireNextImageKHR failed: {}", VulkanResultString(result));
      break;
    }
  }

  VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
  const VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
  if (acquired) {
    // The frame, scaled to the swapchain's image (they differ for a moment while resizing).
    const VulkanImage &source = f.WindowImage;
    VulkanImage &image = m_SwapchainImages[index];
    image.Layout = VK_IMAGE_LAYOUT_UNDEFINED; // (whatever the compositor left)
    vkResetCommandPool(m_Device, f.PresentPool, 0);
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    CE_VK_CHECK(vkBeginCommandBuffer(f.PresentCmd, &begin));
    // The frame's own commands (submitted before this) wrote the window image.
    VkMemoryBarrier2 written{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
    written.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    written.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
    written.dstStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
    written.dstAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT;
    VkDependencyInfo dependency{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    dependency.memoryBarrierCount = 1;
    dependency.pMemoryBarriers = &written;
    vkCmdPipelineBarrier2(f.PresentCmd, &dependency);
    VulkanUtils::Transition(f.PresentCmd, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkImageBlit blit{};
    blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    blit.srcOffsets[1] = {(int32_t)source.Extent.width, (int32_t)source.Extent.height, 1};
    blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    blit.dstOffsets[1] = {(int32_t)image.Extent.width, (int32_t)image.Extent.height, 1};
    vkCmdBlitImage(f.PresentCmd, source.Image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, image.Image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   1, &blit, VK_FILTER_LINEAR);
    VulkanUtils::Transition(f.PresentCmd, image, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
    CE_VK_CHECK(vkEndCommandBuffer(f.PresentCmd));
    submit.waitSemaphoreCount = 1;
    submit.pWaitSemaphores = &f.ImageAvailable;
    submit.pWaitDstStageMask = &waitStage;
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &f.PresentCmd;
    submit.signalSemaphoreCount = 1;
    submit.pSignalSemaphores = &m_RenderFinished[index];
  }
  auto queue = LockQueue();
  // (Nothing to show, minimized say: the fence is signalled all the same.)
  CE_VK_CHECK(vkQueueSubmit(m_Queue, 1, &submit, f.Fence));
  if (!acquired)
    return;
  VkPresentInfoKHR info{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
  info.waitSemaphoreCount = 1;
  info.pWaitSemaphores = &m_RenderFinished[index];
  info.swapchainCount = 1;
  info.pSwapchains = &m_Swapchain;
  info.pImageIndices = &index;
  const VkResult result = vkQueuePresentKHR(m_Queue, &info);
  if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR)
    m_SwapchainDirty = true;
}

void VulkanContext::SetVSync(bool enabled) {
  if (m_VSync != enabled) {
    m_VSync = enabled;
    m_SwapchainDirty = true;
  }
}

void VulkanContext::OnResize(uint32_t, uint32_t) { m_SwapchainDirty = true; }

// ---- Memory ----------------------------------------------------------------------------------

VulkanContext::Transient VulkanContext::AllocateTransient(VkDeviceSize size, VkDeviceSize alignment) {
  Frame &f = m_Frames[m_FrameIndex];
  alignment = std::max<VkDeviceSize>(alignment, 16);
  for (auto &chunk : f.Chunks) {
    const VkDeviceSize offset = (chunk.Used + alignment - 1) / alignment * alignment;
    if (offset + size <= chunk.Size) {
      chunk.Used = offset + size;
      return {chunk.Buffer, offset, (uint8_t *)chunk.Mapped + offset};
    }
  }
  Frame::Chunk chunk;
  chunk.Size = std::max(kChunkSize, size);
  VkBufferCreateInfo buffer{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
  buffer.size = chunk.Size;
  buffer.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT |
                 VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
  VmaAllocationCreateInfo alloc{};
  alloc.usage = VMA_MEMORY_USAGE_AUTO;
  alloc.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
  VmaAllocationInfo info;
  CE_VK_CHECK(vmaCreateBuffer(m_Allocator, &buffer, &alloc, &chunk.Buffer, &chunk.Allocation, &info));
  chunk.Mapped = info.pMappedData;
  chunk.Used = size;
  f.Chunks.push_back(chunk);
  return {chunk.Buffer, 0, chunk.Mapped};
}

void VulkanContext::Defer(std::function<void()> destroy) { m_Frames[m_FrameIndex].Deletions.push_back(std::move(destroy)); }

VkDescriptorSet VulkanContext::AllocateDescriptorSet() {
  Frame &f = m_Frames[m_FrameIndex];
  while (true) {
    if (f.DescriptorPoolUsed == f.DescriptorPools.size()) {
      VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 256 * (kBindingCount - 1)},
                                      {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 256 * kTextureSlots}};
      VkDescriptorPoolCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
      info.maxSets = 256;
      info.poolSizeCount = 2;
      info.pPoolSizes = sizes;
      VkDescriptorPool pool;
      CE_VK_CHECK(vkCreateDescriptorPool(m_Device, &info, nullptr, &pool));
      f.DescriptorPools.push_back(pool);
    }
    VkDescriptorSetAllocateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    info.descriptorPool = f.DescriptorPools[f.DescriptorPoolUsed];
    info.descriptorSetCount = 1;
    info.pSetLayouts = &m_SetLayout;
    VkDescriptorSet set;
    const VkResult result = vkAllocateDescriptorSets(m_Device, &info, &set);
    if (result == VK_SUCCESS)
      return set;
    ++f.DescriptorPoolUsed; // full: the next pool
  }
}

// ---- Render targets --------------------------------------------------------------------------

VulkanFramebuffer *VulkanContext::Target() {
  if (m_Bound)
    return m_Bound;
  // OpenGL's default framebuffer: a window-sized target, shown under ImGui by RenderToWindow.
  int w = 0, h = 0;
  glfwGetFramebufferSize(m_Window, &w, &h);
  w = std::max(w, 1);
  h = std::max(h, 1);
  if (!m_DefaultTarget) {
    FramebufferSpecification spec;
    spec.Width = (uint32_t)w;
    spec.Height = (uint32_t)h;
    spec.Attachments = {FramebufferTextureFormat::RGBA8, FramebufferTextureFormat::Depth};
    m_DefaultTarget = new VulkanFramebuffer(spec);
    UnregisterFramebuffer(m_DefaultTarget);
  } else if (m_DefaultTarget->GetExtent().width != (uint32_t)w || m_DefaultTarget->GetExtent().height != (uint32_t)h) {
    m_DefaultTarget->Resize((uint32_t)w, (uint32_t)h);
  }
  m_DefaultTargetUsed = true;
  return m_DefaultTarget;
}

void VulkanContext::BindFramebuffer(VulkanFramebuffer *framebuffer) {
  EndRendering();
  m_Bound = framebuffer;
  m_ViewportSet = false; // (OpenGL's Bind sets the viewport to the whole framebuffer)
}

void VulkanContext::UnregisterFramebuffer(VulkanFramebuffer *framebuffer) {
  OnFramebufferInvalidated(framebuffer);
  m_Framebuffers.erase(framebuffer);
}

void VulkanContext::OnFramebufferInvalidated(VulkanFramebuffer *framebuffer) {
  if (m_RenderingTarget == framebuffer)
    EndRendering();
  if (m_Bound == framebuffer) {
    m_Bound = nullptr;
    m_ViewportSet = false;
  }
}

void VulkanContext::EnsureRendering() {
  if (m_Rendering)
    return;
  VulkanFramebuffer *target = Target();
  std::vector<VkRenderingAttachmentInfo> colors;
  auto &drawn = target->GetRenderImages();
  auto &resolved = target->GetColorImages();
  const bool multisampled = &drawn != &resolved;
  for (size_t i = 0; i < drawn.size(); ++i) {
    VulkanImage &img = drawn[i];
    const bool fresh = img.Layout == VK_IMAGE_LAYOUT_UNDEFINED;
    VulkanUtils::Transition(m_Cmd, img, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    VkRenderingAttachmentInfo a{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    a.imageView = img.View;
    a.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    a.loadOp = fresh ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
    a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    if (multisampled) {
      // Resolved as the rendering ends (integer ones, the entity ids, take one sample).
      VulkanUtils::Transition(m_Cmd, resolved[i], VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
      a.resolveMode = VulkanUtils::IsIntegerFormat(img.Format) ? VK_RESOLVE_MODE_SAMPLE_ZERO_BIT : VK_RESOLVE_MODE_AVERAGE_BIT;
      a.resolveImageView = resolved[i].View;
      a.resolveImageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    }
    colors.push_back(a);
  }
  VkRenderingAttachmentInfo depth{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
  VulkanImage *depthImage = target->GetDepthImage();
  if (depthImage) {
    const bool fresh = depthImage->Layout == VK_IMAGE_LAYOUT_UNDEFINED;
    VulkanUtils::Transition(m_Cmd, *depthImage, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
    depth.imageView = depthImage->View;
    depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    depth.loadOp = fresh ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
    depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    depth.clearValue.depthStencil = {1.0f, 0};
  }
  const bool stencil = depthImage && depthImage->Format != VK_FORMAT_D32_SFLOAT;
  VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
  info.renderArea = {{0, 0}, target->GetExtent()};
  info.layerCount = 1;
  info.colorAttachmentCount = (uint32_t)colors.size();
  info.pColorAttachments = colors.data();
  info.pDepthAttachment = depthImage ? &depth : nullptr;
  info.pStencilAttachment = stencil ? &depth : nullptr;
  vkCmdBeginRendering(m_Cmd, &info);
  m_Rendering = true;
  m_RenderingTarget = target;
  m_BoundPipeline = VK_NULL_HANDLE;

  if (!m_ViewportSet) {
    m_Viewport = {0.0f, 0.0f, (float)target->GetExtent().width, (float)target->GetExtent().height, 0.0f, 1.0f};
    m_ViewportSet = true;
  }
  vkCmdSetViewport(m_Cmd, 0, 1, &m_Viewport);
  const VkRect2D scissor{{0, 0}, target->GetExtent()}; // (OpenGL's scissor test is off)
  vkCmdSetScissor(m_Cmd, 0, 1, &scissor);
}

void VulkanContext::EndRendering() {
  if (!m_Rendering)
    return;
  vkCmdEndRendering(m_Cmd);
  m_Rendering = false;
  m_RenderingTarget = nullptr;
}

void VulkanContext::SetViewport(int x, int y, uint32_t width, uint32_t height) {
  // OpenGL's lower-left origin is row 0 of the image here too (the same memory layout).
  m_Viewport = {(float)x, (float)y, (float)width, (float)height, 0.0f, 1.0f};
  m_ViewportSet = true;
  if (m_Rendering && width > 0 && height > 0)
    vkCmdSetViewport(m_Cmd, 0, 1, &m_Viewport);
}

void VulkanContext::Clear(const glm::vec4 &color, const VkRect2D *rect) {
  EnsureRendering();
  VulkanFramebuffer *target = m_RenderingTarget;
  std::vector<VkClearAttachment> clears;
  auto &images = target->GetRenderImages();
  for (uint32_t i = 0; i < images.size(); ++i) {
    VkClearAttachment c{VK_IMAGE_ASPECT_COLOR_BIT, i, {}};
    if (VulkanUtils::IsIntegerFormat(images[i].Format))
      c.clearValue.color.int32[0] = 0;
    else
      c.clearValue.color = {{color.r, color.g, color.b, color.a}};
    clears.push_back(c);
  }
  if (VulkanImage *depth = target->GetDepthImage()) {
    VkClearAttachment c{VK_IMAGE_ASPECT_DEPTH_BIT, 0, {}};
    if (depth->Format != VK_FORMAT_D32_SFLOAT)
      c.aspectMask |= VK_IMAGE_ASPECT_STENCIL_BIT;
    c.clearValue.depthStencil = {1.0f, 0};
    clears.push_back(c);
  }
  VkClearRect clearRect{};
  clearRect.rect = rect ? *rect : VkRect2D{{0, 0}, target->GetExtent()};
  // Clamp to the target (a region past its edge is invalid in Vulkan, clipped in OpenGL).
  const VkExtent2D e = target->GetExtent();
  const int32_t x0 = std::clamp(clearRect.rect.offset.x, 0, (int32_t)e.width);
  const int32_t y0 = std::clamp(clearRect.rect.offset.y, 0, (int32_t)e.height);
  const int32_t x1 = std::clamp(clearRect.rect.offset.x + (int32_t)clearRect.rect.extent.width, 0, (int32_t)e.width);
  const int32_t y1 = std::clamp(clearRect.rect.offset.y + (int32_t)clearRect.rect.extent.height, 0, (int32_t)e.height);
  if (x1 <= x0 || y1 <= y0)
    return;
  clearRect.rect = {{x0, y0}, {(uint32_t)(x1 - x0), (uint32_t)(y1 - y0)}};
  clearRect.layerCount = 1;
  vkCmdClearAttachments(m_Cmd, (uint32_t)clears.size(), clears.data(), 1, &clearRect);
}

void VulkanContext::ClearDepth() {
  EnsureRendering();
  VulkanFramebuffer *target = m_RenderingTarget;
  VulkanImage *depth = target ? target->GetDepthImage() : nullptr;
  if (!depth)
    return;
  VkClearAttachment c{VK_IMAGE_ASPECT_DEPTH_BIT, 0, {}};
  if (depth->Format != VK_FORMAT_D32_SFLOAT)
    c.aspectMask |= VK_IMAGE_ASPECT_STENCIL_BIT;
  c.clearValue.depthStencil = {1.0f, 0};
  VkClearRect rect{{{0, 0}, target->GetExtent()}, 0, 1};
  vkCmdClearAttachments(m_Cmd, 1, &c, 1, &rect);
}

void VulkanContext::ClearColorAttachment(VulkanFramebuffer *framebuffer, uint32_t index, int value) {
  auto &images = framebuffer->GetColorImages();
  if (index >= images.size())
    return;
  if (m_Rendering && m_RenderingTarget == framebuffer) {
    VkClearAttachment c{VK_IMAGE_ASPECT_COLOR_BIT, index, {}};
    c.clearValue.color.int32[0] = value;
    c.clearValue.color.int32[1] = c.clearValue.color.int32[2] = c.clearValue.color.int32[3] = value;
    if (!VulkanUtils::IsIntegerFormat(images[index].Format))
      c.clearValue.color = {{(float)value, (float)value, (float)value, (float)value}};
    VkClearRect rect{{{0, 0}, framebuffer->GetExtent()}, 0, 1};
    vkCmdClearAttachments(m_Cmd, 1, &c, 1, &rect);
    return;
  }
  RecordOutsideRendering([&](VkCommandBuffer cmd) {
    // (multisampled: what's drawn into, and what it's resolved into)
    for (VulkanImage *img : {&framebuffer->GetRenderImages()[index], &images[index]}) {
      VulkanUtils::Transition(cmd, *img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
      VkClearColorValue clear{};
      if (VulkanUtils::IsIntegerFormat(img->Format))
        clear.int32[0] = clear.int32[1] = clear.int32[2] = clear.int32[3] = value;
      else
        clear = {{(float)value, (float)value, (float)value, (float)value}};
      VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
      vkCmdClearColorImage(cmd, img->Image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &clear, 1, &range);
    }
  });
}

// ---- Drawing ---------------------------------------------------------------------------------

void VulkanContext::BindTexture(uint32_t slot, VkImageView view, VkSampler sampler) {
  if (slot < kTextureSlots)
    m_TextureSlots[slot] = {view, sampler};
}

void VulkanContext::SetUniform(uint32_t binding, const void *data, uint32_t size) {
  if (!IsUniformBinding(binding) || size == 0)
    return;
  const VkDeviceSize alignment = m_Properties.limits.minUniformBufferOffsetAlignment;
  Transient t = AllocateTransient(size, alignment);
  std::memcpy(t.Mapped, data, size);
  m_Uniforms[binding] = {t.Buffer, t.Offset, size};
  if (data != m_UniformData[binding].data())
    m_UniformData[binding].assign((const uint8_t *)data, (const uint8_t *)data + size);
  m_UniformSerial[binding] = m_FrameSerial;
}

void VulkanContext::UnbindTexture(VkImageView view) {
  for (auto &slot : m_TextureSlots)
    if (slot.first == view)
      slot = {};
}

size_t VulkanContext::PipelineKeyHash::operator()(const PipelineKey &k) const {
  size_t h = std::hash<const void *>()(k.Shader) ^ (k.VertexLayout * 1099511628211ull);
  for (uint32_t i = 0; i < k.ColorCount; ++i)
    h = h * 31 + (size_t)k.ColorFormats[i];
  return h * 31 + (size_t)k.DepthFormat * 7 + (size_t)k.Samples * 13 + (k.Lines ? 3 : 0) + (k.DepthTest ? 5 : 0) +
         (k.DepthWrite ? 11 : 0) + (k.CullBack ? 17 : 0);
}

VkPipeline VulkanContext::GetPipeline(bool lines) {
  VulkanFramebuffer *target = m_RenderingTarget;
  PipelineKey key{};
  key.Shader = m_Shader;
  key.VertexLayout = m_VertexArray->GetLayoutHash();
  auto &colors = target->GetColorImages();
  key.ColorCount = (uint32_t)std::min<size_t>(colors.size(), 4);
  for (uint32_t i = 0; i < key.ColorCount; ++i)
    key.ColorFormats[i] = colors[i].Format;
  key.Samples = target->GetSamples();
  key.DepthFormat = target->GetDepthImage() ? target->GetDepthImage()->Format : VK_FORMAT_UNDEFINED;
  key.Lines = lines;
  key.DepthTest = m_DepthTest && key.DepthFormat != VK_FORMAT_UNDEFINED;
  key.DepthWrite = key.DepthTest && m_DepthWrite;
  key.CullBack = m_CullBack;
  if (auto it = m_Pipelines.find(key); it != m_Pipelines.end())
    return it->second;

  VkPipelineShaderStageCreateInfo stages[2]{};
  stages[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT,
               m_Shader->GetVertexModule(), "main", nullptr};
  stages[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT,
               m_Shader->GetFragmentModule(), "main", nullptr};

  VkPipelineVertexInputStateCreateInfo vertexInput{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
  vertexInput.vertexBindingDescriptionCount = (uint32_t)m_VertexArray->GetBindings().size();
  vertexInput.pVertexBindingDescriptions = m_VertexArray->GetBindings().data();
  vertexInput.vertexAttributeDescriptionCount = (uint32_t)m_VertexArray->GetAttributes().size();
  vertexInput.pVertexAttributeDescriptions = m_VertexArray->GetAttributes().data();

  VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
  assembly.topology = lines ? VK_PRIMITIVE_TOPOLOGY_LINE_LIST : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

  // OpenGL's clip space depth (-1..1), where the GPU allows it.
  VkPipelineViewportDepthClipControlCreateInfoEXT clip{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_DEPTH_CLIP_CONTROL_CREATE_INFO_EXT};
  clip.negativeOneToOne = VK_TRUE;
  VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
  viewport.pNext = m_DepthClipControl ? &clip : nullptr;
  viewport.viewportCount = 1;
  viewport.scissorCount = 1;

  // OpenGL's state: back faces culled (unless SetFaceCulling(false)), counter-clockwise in front. (With the same memory layout
  // as OpenGL, Vulkan sees that winding as clockwise.)
  VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
  raster.polygonMode = VK_POLYGON_MODE_FILL;
  raster.cullMode = key.CullBack ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE;
  raster.frontFace = VK_FRONT_FACE_CLOCKWISE;
  raster.lineWidth = 1.0f;
  raster.depthClampEnable = m_DepthClipControl ? VK_FALSE : VK_FALSE;

  VkPipelineMultisampleStateCreateInfo multisample{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
  multisample.rasterizationSamples = key.Samples;

  VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
  depth.depthTestEnable = key.DepthTest;
  depth.depthWriteEnable = key.DepthWrite;
  depth.depthCompareOp = VK_COMPARE_OP_LESS;

  // Alpha blending on colour targets (OpenGL: SRC_ALPHA, ONE_MINUS_SRC_ALPHA), none on integer
  // ones; outputs the shader doesn't write are left alone.
  std::vector<VkPipelineColorBlendAttachmentState> blends(key.ColorCount);
  const uint32_t outputs = m_Shader->GetFragmentOutputMask();
  for (uint32_t i = 0; i < key.ColorCount; ++i) {
    VkPipelineColorBlendAttachmentState &b = blends[i];
    b.colorWriteMask = (outputs & (1u << i)) ? (VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                                 VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT)
                                              : 0;
    if (!VulkanUtils::IsIntegerFormat(key.ColorFormats[i])) {
      b.blendEnable = VK_TRUE;
      b.srcColorBlendFactor = b.srcAlphaBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
      b.dstColorBlendFactor = b.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
      b.colorBlendOp = b.alphaBlendOp = VK_BLEND_OP_ADD;
    }
  }
  VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
  if (!m_IndependentBlend) // every attachment the same: blending skips integer targets anyway
    for (auto &b : blends) {
      b = blends[0];
      b.blendEnable = VK_TRUE;
      b.srcColorBlendFactor = b.srcAlphaBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
      b.dstColorBlendFactor = b.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
      b.colorBlendOp = b.alphaBlendOp = VK_BLEND_OP_ADD;
      b.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    }
  blend.attachmentCount = key.ColorCount;
  blend.pAttachments = blends.data();

  const VkDynamicState dynamicStates[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_LINE_WIDTH};
  VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
  dynamic.dynamicStateCount = 3;
  dynamic.pDynamicStates = dynamicStates;

  VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
  rendering.colorAttachmentCount = key.ColorCount;
  rendering.pColorAttachmentFormats = key.ColorFormats.data();
  rendering.depthAttachmentFormat = key.DepthFormat;
  rendering.stencilAttachmentFormat =
      key.DepthFormat != VK_FORMAT_UNDEFINED && key.DepthFormat != VK_FORMAT_D32_SFLOAT ? key.DepthFormat : VK_FORMAT_UNDEFINED;

  VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
  info.pNext = &rendering;
  info.stageCount = 2;
  info.pStages = stages;
  info.pVertexInputState = &vertexInput;
  info.pInputAssemblyState = &assembly;
  info.pViewportState = &viewport;
  info.pRasterizationState = &raster;
  info.pMultisampleState = &multisample;
  info.pDepthStencilState = &depth;
  info.pColorBlendState = &blend;
  info.pDynamicState = &dynamic;
  info.layout = m_PipelineLayout;
  VkPipeline pipeline = VK_NULL_HANDLE;
  const VkResult result = vkCreateGraphicsPipelines(m_Device, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline);
  if (result != VK_SUCCESS) {
    CE_API_ERROR("Vulkan: couldn't make a pipeline for shader '{}': {}", m_Shader->GetName(), VulkanResultString(result));
    return VK_NULL_HANDLE;
  }
  m_Pipelines[key] = pipeline;
  return pipeline;
}

void VulkanContext::ForgetShader(VulkanShader *shader) {
  for (auto it = m_Pipelines.begin(); it != m_Pipelines.end();) {
    if (it->first.Shader == shader) {
      VkPipeline pipeline = it->second;
      Defer([device = m_Device, pipeline] { vkDestroyPipeline(device, pipeline, nullptr); });
      if (m_BoundPipeline == pipeline)
        m_BoundPipeline = VK_NULL_HANDLE;
      it = m_Pipelines.erase(it);
    } else {
      ++it;
    }
  }
  if (m_Shader == shader)
    m_Shader = nullptr;
}

void VulkanContext::DrawIndexed(uint32_t indexCount) { Draw(false, indexCount); }
void VulkanContext::DrawLines(uint32_t vertexCount) { Draw(true, vertexCount); }

void VulkanContext::Draw(bool lines, uint32_t count) {
  if (count == 0 || !m_Shader || !m_Shader->IsValid() || !m_VertexArray)
    return;
  for (const auto &vb : m_VertexArray->GetVertexBuffers())
    if (!static_cast<VulkanVertexBuffer *>(vb.get())->GetBuffer())
      return; // no vertices yet
  if (!lines && !m_VertexArray->GetIndexBuffer())
    return;
  EnsureRendering();
  VkPipeline pipeline = GetPipeline(lines);
  if (!pipeline)
    return;
  if (pipeline != m_BoundPipeline) {
    vkCmdBindPipeline(m_Cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    m_BoundPipeline = pipeline;
  }

  for (uint32_t b = 0; b < kBindingCount; ++b)
    if (IsUniformBinding(b) && m_UniformSerial[b] != m_FrameSerial) {
      if (m_UniformData[b].empty())
        m_Uniforms[b] = {m_ZeroBuffer, 0, kZeroBufferSize};
      else
        SetUniform(b, m_UniformData[b].data(), (uint32_t)m_UniformData[b].size());
    }

  VkDescriptorSet set = AllocateDescriptorSet();
  VkDescriptorImageInfo images[kTextureSlots];
  for (uint32_t i = 0; i < kTextureSlots; ++i) {
    const auto &[view, sampler] = m_TextureSlots[i];
    images[i] = {view ? sampler : m_DefaultSampler, view ? view : m_WhiteImage.View, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
  }
  VkWriteDescriptorSet writes[kBindingCount]{};
  for (uint32_t b = 0; b < kBindingCount; ++b) {
    writes[b] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    writes[b].dstSet = set;
    writes[b].dstBinding = b;
    if (IsUniformBinding(b)) {
      writes[b].descriptorCount = 1;
      writes[b].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
      writes[b].pBufferInfo = &m_Uniforms[b];
    } else {
      writes[b].descriptorCount = kTextureSlots;
      writes[b].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
      writes[b].pImageInfo = images;
    }
  }
  vkUpdateDescriptorSets(m_Device, kBindingCount, writes, 0, nullptr);
  vkCmdBindDescriptorSets(m_Cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_PipelineLayout, 0, 1, &set, 0, nullptr);

  uint32_t binding = 0;
  for (const auto &vb : m_VertexArray->GetVertexBuffers()) {
    auto *buffer = static_cast<VulkanVertexBuffer *>(vb.get());
    const VkBuffer handle = buffer->GetBuffer();
    const VkDeviceSize offset = buffer->GetOffset();
    vkCmdBindVertexBuffers(m_Cmd, binding++, 1, &handle, &offset);
  }
  const float maxWidth = m_WideLines ? m_Properties.limits.lineWidthRange[1] : 1.0f;
  vkCmdSetLineWidth(m_Cmd, std::clamp(m_LineWidth, 1.0f, maxWidth));
  if (lines) {
    vkCmdDraw(m_Cmd, count, 1, 0, 0);
  } else {
    auto *indices = static_cast<VulkanIndexBuffer *>(m_VertexArray->GetIndexBuffer().get());
    vkCmdBindIndexBuffer(m_Cmd, indices->GetBuffer(), 0, VK_INDEX_TYPE_UINT32);
    vkCmdDrawIndexed(m_Cmd, std::min(count, indices->GetCount()), 1, 0, 0, 0);
  }
}

// ---- The window ------------------------------------------------------------------------------

VkExtent2D VulkanContext::WindowSize() const {
  int w = 0, h = 0;
  glfwGetFramebufferSize(m_Window, &w, &h);
  return {(uint32_t)std::max(w, 0), (uint32_t)std::max(h, 0)};
}

void VulkanContext::CheckSwapchainSize(VkExtent2D windowSize) {
  // Wayland never reports the swapchain out of date (the compositor just scales the old size
  // to fit), so compare with the window's size every time.
  VkSurfaceCapabilitiesKHR caps;
  vkGetPhysicalDeviceSurfaceCapabilitiesKHR(m_PhysicalDevice, m_Surface, &caps);
  VkExtent2D size = caps.currentExtent;
  if (size.width == UINT32_MAX) // the window decides (Wayland): its framebuffer's size
    size = windowSize;
  if (size.width != m_SwapchainExtent.width || size.height != m_SwapchainExtent.height)
    m_SwapchainDirty = true;
}

void VulkanContext::RenderToWindow(const std::function<void(VkCommandBuffer)> &record) {
  CE_PROFILE_FUNCTION();
  EndRendering();
  // Everything ImGui may show must be readable: framebuffers left bound included.
  for (VulkanFramebuffer *fb : m_Framebuffers)
    fb->PrepareForSampling(m_Cmd);
  const VkExtent2D size = WindowSize();
  if (size.width == 0 || size.height == 0)
    return; // minimized
  // This frame's window image, the window's size (the present thread scales it to the
  // swapchain's, which follows the window a moment later).
  VulkanImage &image = m_Frames[m_FrameIndex].WindowImage;
  if (image.Extent.width != size.width || image.Extent.height != size.height) {
    VulkanUtils::DestroyImageDeferred(image);
    image = VulkanUtils::CreateImage(size.width, size.height, m_WindowFormat,
                                     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                                         VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                                     VK_IMAGE_ASPECT_COLOR_BIT);
  }
  bool keep = false;
  if (m_DefaultTarget && m_DefaultTargetUsed) {
    // OpenGL's default framebuffer, drawn into this frame: under ImGui, flipped to the window's
    // top-down rows.
    VulkanImage &source = m_DefaultTarget->GetColorImages()[0];
    VulkanUtils::Transition(m_Cmd, source, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    VulkanUtils::Transition(m_Cmd, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    const VkExtent2D s = m_DefaultTarget->GetExtent();
    VkImageBlit blit{};
    blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    blit.srcOffsets[0] = {0, (int32_t)s.height, 0};
    blit.srcOffsets[1] = {(int32_t)s.width, 0, 1};
    blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    blit.dstOffsets[1] = {(int32_t)image.Extent.width, (int32_t)image.Extent.height, 1};
    vkCmdBlitImage(m_Cmd, source.Image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, image.Image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   1, &blit, VK_FILTER_NEAREST);
    VulkanUtils::Transition(m_Cmd, source, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    keep = true;
  }
  VulkanUtils::Transition(m_Cmd, image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
  VkRenderingAttachmentInfo color{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
  color.imageView = image.View;
  color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  color.loadOp = keep ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR;
  color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  color.clearValue.color = {{0.0f, 0.0f, 0.0f, 1.0f}};
  VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
  info.renderArea = {{0, 0}, image.Extent};
  info.layerCount = 1;
  info.colorAttachmentCount = 1;
  info.pColorAttachments = &color;
  vkCmdBeginRendering(m_Cmd, &info);
  {
    auto queue = LockQueue(); // (ImGui uploads its font atlas changes on the queue as it records)
    record(m_Cmd);
  }
  vkCmdEndRendering(m_Cmd);
  CaptureWindowImage(image);
  VulkanUtils::Transition(m_Cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL); // (the present thread copies from it)
  m_BoundPipeline = VK_NULL_HANDLE;
  m_WindowDrawn = true;
}

void VulkanContext::CaptureWindowImage(VulkanImage &image) {
  // CE_CAPTURE_AT: the frame saved (120), or a list of them ("125,165,205"); CE_CAPTURE_COUNT:
  // how many in a row from each (1). Several are numbered: <path>.<n>.ppm.
  static const char *s_Path = std::getenv("CE_CAPTURE_FRAME");
  static const std::vector<uint64_t> s_At = [] {
    std::vector<uint64_t> frames;
    std::stringstream list(std::getenv("CE_CAPTURE_AT") ? std::getenv("CE_CAPTURE_AT") : "120");
    for (std::string item; std::getline(list, item, ',');)
      if (!item.empty())
        frames.push_back(std::stoull(item));
    return frames.empty() ? std::vector<uint64_t>{120} : frames;
  }();
  static const int s_Count = std::getenv("CE_CAPTURE_COUNT") ? std::max(1, std::atoi(std::getenv("CE_CAPTURE_COUNT"))) : 1;
  if (!s_Path || m_Capture.Buffer || (m_Capture.Done && !m_CaptureRequested))
    return;
  bool due = std::exchange(m_CaptureRequested, false); // (in one of the runs asked for, or requested)
  for (uint64_t at : s_At)
    due |= m_PresentedFrames >= at && m_PresentedFrames < at + (uint64_t)s_Count;
  if (!due)
    return;
  VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
  info.size = (VkDeviceSize)image.Extent.width * image.Extent.height * 4;
  info.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
  VmaAllocationCreateInfo alloc{};
  alloc.usage = VMA_MEMORY_USAGE_AUTO;
  alloc.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
  if (vmaCreateBuffer(m_Allocator, &info, &alloc, &m_Capture.Buffer, &m_Capture.Allocation, nullptr) != VK_SUCCESS)
    return;
  m_Capture.Extent = image.Extent;
  VulkanUtils::Transition(m_Cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
  VkBufferImageCopy copy{};
  copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  copy.imageExtent = {image.Extent.width, image.Extent.height, 1};
  vkCmdCopyImageToBuffer(m_Cmd, image.Image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, m_Capture.Buffer, 1, &copy);
}

void VulkanContext::WriteCapture() {
  if (!m_Capture.Buffer)
    return;
  {
    auto queue = LockQueue();
    vkQueueWaitIdle(m_Queue); // (the frame's commands, which copied the window image)
  }
  vmaInvalidateAllocation(m_Allocator, m_Capture.Allocation, 0, VK_WHOLE_SIZE);
  VmaAllocationInfo info;
  vmaGetAllocationInfo(m_Allocator, m_Capture.Allocation, &info);
  const uint8_t *px = (const uint8_t *)info.pMappedData;
  const bool bgra = m_WindowFormat == VK_FORMAT_B8G8R8A8_UNORM || m_WindowFormat == VK_FORMAT_B8G8R8A8_SRGB;
  static const int s_Count = std::getenv("CE_CAPTURE_COUNT") ? std::max(1, std::atoi(std::getenv("CE_CAPTURE_COUNT"))) : 1;
  static const size_t s_Runs = [] {
    size_t runs = 1;
    for (const char *at = std::getenv("CE_CAPTURE_AT"); at && *at; ++at)
      runs += *at == ',';
    return runs;
  }();
  std::string path = std::getenv("CE_CAPTURE_FRAME");
  if (s_Count > 1 || s_Runs > 1)
    path += "." + std::to_string(m_Capture.Taken) + ".ppm";
  std::ofstream out(path, std::ios::binary);
  out << "P6\n" << m_Capture.Extent.width << " " << m_Capture.Extent.height << "\n255\n";
  for (size_t i = 0, n = (size_t)m_Capture.Extent.width * m_Capture.Extent.height; i < n; ++i, px += 4) {
    const char rgb[3] = {(char)(bgra ? px[2] : px[0]), (char)px[1], (char)(bgra ? px[0] : px[2])};
    out.write(rgb, 3);
  }
  CE_API_INFO("Captured the window to {}", path);
  vmaDestroyBuffer(m_Allocator, m_Capture.Buffer, m_Capture.Allocation);
  const int taken = m_Capture.Taken + 1;
  m_Capture = {};
  m_Capture.Taken = taken;
  m_Capture.Done = taken >= s_Count * (int)s_Runs;
}

void VulkanContext::PresentNow(const glm::vec4 &clearColor, const std::function<void(VkCommandBuffer)> &record) {
  // What's recorded so far goes first, then a frame of its own, waited for.
  VulkanFramebuffer *bound = m_Bound;
  Flush(false);
  WaitForPresents(); // (the swapchain is the present thread's otherwise)
  auto queue = LockQueue();
  const VkExtent2D windowSize = WindowSize();
  CheckSwapchainSize(windowSize); // (the window is often resized while loading: Wayland tiling)
  if (m_SwapchainDirty || !m_Swapchain) {
    vkQueueWaitIdle(m_Queue);
    CreateSwapchain(windowSize);
  }
  if (!m_Swapchain)
    return;
  VkSemaphore acquired;
  VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
  vkCreateSemaphore(m_Device, &semaphore, nullptr, &acquired);
  uint32_t index = 0;
  VkResult result = vkAcquireNextImageKHR(m_Device, m_Swapchain, UINT64_MAX, acquired, VK_NULL_HANDLE, &index);
  if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR) {
    m_SwapchainDirty = true;
    vkDestroySemaphore(m_Device, acquired, nullptr);
    return;
  }
  VulkanImage &image = m_SwapchainImages[index];
  image.Layout = VK_IMAGE_LAYOUT_UNDEFINED;
  VulkanUtils::Transition(m_Cmd, image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
  VkRenderingAttachmentInfo color{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
  color.imageView = image.View;
  color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
  color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  color.clearValue.color = {{clearColor.r, clearColor.g, clearColor.b, clearColor.a}};
  VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
  info.renderArea = {{0, 0}, image.Extent};
  info.layerCount = 1;
  info.colorAttachmentCount = 1;
  info.pColorAttachments = &color;
  vkCmdBeginRendering(m_Cmd, &info);
  record(m_Cmd);
  vkCmdEndRendering(m_Cmd);
  VulkanUtils::Transition(m_Cmd, image, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);

  CE_VK_CHECK(vkEndCommandBuffer(m_Cmd));
  const VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
  VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
  submit.waitSemaphoreCount = 1;
  submit.pWaitSemaphores = &acquired;
  submit.pWaitDstStageMask = &waitStage;
  submit.commandBufferCount = 1;
  submit.pCommandBuffers = &m_Cmd;
  submit.signalSemaphoreCount = 1;
  submit.pSignalSemaphores = &m_RenderFinished[index];
  CE_VK_CHECK(vkQueueSubmit(m_Queue, 1, &submit, VK_NULL_HANDLE));
  VkPresentInfoKHR present{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
  present.waitSemaphoreCount = 1;
  present.pWaitSemaphores = &m_RenderFinished[index];
  present.swapchainCount = 1;
  present.pSwapchains = &m_Swapchain;
  present.pImageIndices = &index;
  result = vkQueuePresentKHR(m_Queue, &present);
  if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR)
    m_SwapchainDirty = true;
  vkQueueWaitIdle(m_Queue); // (loading screens are slow anyway; this keeps the semaphore reusable)
  vkDestroySemaphore(m_Device, acquired, nullptr);

  BeginCommandBuffer();
  m_Bound = bound;
  m_BoundPipeline = VK_NULL_HANDLE;
}

// ---- Images ----------------------------------------------------------------------------------

namespace VulkanUtils {

VulkanImage CreateImage(uint32_t width, uint32_t height, VkFormat format, VkImageUsageFlags usage, VkImageAspectFlags aspect,
                        VkSampleCountFlagBits samples) {
  VulkanContext &ctx = VulkanContext::Get();
  VulkanImage img;
  img.Format = format;
  img.Extent = {width, height};
  img.Aspect = aspect;
  img.Samples = samples;
  VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
  info.imageType = VK_IMAGE_TYPE_2D;
  info.format = format;
  info.extent = {width, height, 1};
  info.mipLevels = 1;
  info.arrayLayers = 1;
  info.samples = samples;
  info.tiling = VK_IMAGE_TILING_OPTIMAL;
  info.usage = usage;
  info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  VmaAllocationCreateInfo alloc{};
  alloc.usage = VMA_MEMORY_USAGE_AUTO;
  CE_VK_CHECK(vmaCreateImage(ctx.GetAllocator(), &info, &alloc, &img.Image, &img.Allocation, nullptr));
  VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
  view.image = img.Image;
  view.viewType = VK_IMAGE_VIEW_TYPE_2D;
  view.format = format;
  // (Depth+stencil images are viewed through depth: that's what's attached and sampled.)
  view.subresourceRange = {aspect & VK_IMAGE_ASPECT_DEPTH_BIT ? (VkImageAspectFlags)VK_IMAGE_ASPECT_DEPTH_BIT : aspect, 0, 1, 0, 1};
  CE_VK_CHECK(vkCreateImageView(ctx.GetDevice(), &view, nullptr, &img.View));
  ctx.Track((uint64_t)img.Image, [device = ctx.GetDevice(), allocator = ctx.GetAllocator(), image = img.Image,
                                  allocation = img.Allocation, v = img.View] {
    vkDestroyImageView(device, v, nullptr);
    vmaDestroyImage(allocator, image, allocation);
  });
  return img;
}

void DestroyImageDeferred(VulkanImage &image) {
  if (!image.Image || !VulkanContext::IsAlive()) {
    image = {};
    return;
  }
  VulkanContext &ctx = VulkanContext::Get();
  ctx.Untrack((uint64_t)image.Image);
  ctx.Defer([device = ctx.GetDevice(), allocator = ctx.GetAllocator(), img = image.Image, alloc = image.Allocation,
             view = image.View] {
    vkDestroyImageView(device, view, nullptr);
    vmaDestroyImage(allocator, img, alloc);
  });
  image = {};
}

void Transition(VkCommandBuffer cmd, VulkanImage &image, VkImageLayout layout) {
  if (image.Layout == layout)
    return;
  // Coarse but always correct: everything before, everything after.
  VkImageMemoryBarrier2 barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
  barrier.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
  barrier.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
  barrier.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
  barrier.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
  barrier.oldLayout = image.Layout;
  barrier.newLayout = layout;
  barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  barrier.image = image.Image;
  barrier.subresourceRange = {image.Aspect, 0, 1, 0, 1};
  VkDependencyInfo dependency{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
  dependency.imageMemoryBarrierCount = 1;
  dependency.pImageMemoryBarriers = &barrier;
  vkCmdPipelineBarrier2(cmd, &dependency);
  image.Layout = layout;
}

bool IsDepthFormat(VkFormat format) {
  return format == VK_FORMAT_D24_UNORM_S8_UINT || format == VK_FORMAT_D32_SFLOAT_S8_UINT || format == VK_FORMAT_D32_SFLOAT;
}

bool IsIntegerFormat(VkFormat format) {
  return format == VK_FORMAT_R32_SINT || format == VK_FORMAT_R32_UINT || format == VK_FORMAT_R32G32_SINT ||
         format == VK_FORMAT_R32G32B32A32_SINT;
}

} // namespace VulkanUtils

} // namespace CatEngine
