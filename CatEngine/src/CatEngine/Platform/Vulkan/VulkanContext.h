#pragma once

#include "CatEngine/Renderer/GraphicsContext.h"
#include "VulkanCommon.h"

#include <glm/glm.hpp>

#include <array>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

struct GLFWwindow;

namespace CatEngine {

class VulkanFramebuffer;
class VulkanShader;
class VulkanVertexArray;

// ---------------------------------------------------------------------------------------------
// The Vulkan device, the window's swapchain, and the frame being recorded.
//
// The renderer's API is OpenGL-shaped (bind a framebuffer, clear, draw, read a pixel back), so
// this keeps the same kind of "current state" and turns it into Vulkan commands:
//   - one command stream per frame, always open; Flush() submits what's recorded so far (and
//     can wait for it) and recording carries on (read-backs, the loading screen)
//   - render targets: dynamic rendering, begun lazily on the bound framebuffer (or a window-
//     sized default target, standing in for OpenGL's default framebuffer)
//   - draws take the bound shader, vertex array, texture slots and uniform blocks; pipelines are
//     made (and cached) for the combinations used
//   - data rewritten mid-frame (vertex batches, camera uniforms) goes into per-frame ring memory
//   - anything destroyed is kept until the frames using it are done (Defer)
//   - the window: each frame is drawn (the default target under ImGui) into a window image of
//     its own, and the present thread shows it: it waits for the swapchain's next image, copies
//     the frame there and presents it. Waiting for the display (vsync) is its job, so the main
//     thread goes on with the next frame meanwhile (up to kFramesInFlight frames ahead).
//
// The queue is shared by the main thread, the present thread and an XR runtime (which submits
// inside xrEndFrame and the like): anything using it holds LockQueue().
//
// Images are rendered in OpenGL's memory layout (row 0 at the bottom): what the editor reads
// back or shows with OpenGL-style UVs is the same under either API.
// ---------------------------------------------------------------------------------------------
class VulkanContext : public GraphicsContext {
public:
  static constexpr uint32_t kFramesInFlight = 2;
  static constexpr uint32_t kTextureSlots = 32;
  // The engine's descriptor bindings: 0 Camera, 1 Globals, 2 the texture array, 3 Object (one
  // mesh's matrices and material), 4 Lighting. Every binding but 2 is a uniform block.
  static constexpr uint32_t kBindingCount = 5;
  static constexpr uint32_t kTextureBinding = 2;
  static constexpr uint32_t kZeroBufferSize = 1024; // bound to uniform blocks nothing has set (the largest: Lighting)
  static constexpr bool IsUniformBinding(uint32_t b) { return b < kBindingCount && b != kTextureBinding; }

  VulkanContext();
  ~VulkanContext() override;

  static VulkanContext &Get() { return *s_Instance; }
  static bool IsAlive() { return s_Instance != nullptr; }
  // Whether this machine can run the Vulkan renderer (a Vulkan 1.3 GPU), checked without a window.
  static bool IsSupported(std::string *why = nullptr);

  // The window's surface was replaced (Android takes it away while the app is in the
  // background, and gives a new one back): a new surface and swapchain before the next frame.
  void OnWindowSurfaceReplaced() { m_SurfaceReplaced = true; }

  // ---- GraphicsContext ----
  void MakeContextCurrent(GLFWwindow *window) override;
  void Init() override;
  void SwapBuffers() override; // submits the frame, presents, starts the next
  void SetVSync(bool enabled) override;
  void OnResize(uint32_t width, uint32_t height) override;

  // ---- The device ----
  VkInstance GetInstance() const { return m_Instance; }
  VkPhysicalDevice GetPhysicalDevice() const { return m_PhysicalDevice; }
  VkDevice GetDevice() const { return m_Device; }
  VkQueue GetQueue() const { return m_Queue; }
  uint32_t GetQueueFamily() const { return m_QueueFamily; }
  VmaAllocator GetAllocator() const { return m_Allocator; }
  const VkPhysicalDeviceProperties &GetProperties() const { return m_Properties; }
  bool HasDepthClipControl() const { return m_DepthClipControl; }
  bool HasWideLines() const { return m_WideLines; }
  VkFormat GetDepthFormat() const { return m_DepthFormat; }

  // ---- Recording ----
  VkCommandBuffer Cmd() { return m_Cmd; } // the open command buffer (outside or inside rendering)
  // Submits what's recorded; `wait`: until the GPU has run it. Recording continues afterwards
  // (rendering resumes on the bound target with its contents kept).
  void Flush(bool wait);
  // Waits until the GPU has finished everything submitted to this device, by anyone (an XR
  // runtime records and submits work of its own on the engine's queue).
  void WaitIdle();
  // Held while anything uses the queue (Vulkan requires one user at a time): submits, presents,
  // waiting for it to idle, and OpenXR calls that may submit (xrBeginFrame, xrEndFrame, the
  // swapchain images' acquire, wait and release). The same thread may take it again.
  [[nodiscard]] std::unique_lock<std::recursive_mutex> LockQueue() { return std::unique_lock<std::recursive_mutex>(m_QueueMutex); }
  // Records `fn` outside any rendering (copies, image transitions).
  void RecordOutsideRendering(const std::function<void(VkCommandBuffer)> &fn);

  // ---- Per-frame memory ----
  struct Transient {
    VkBuffer Buffer = VK_NULL_HANDLE;
    VkDeviceSize Offset = 0;
    void *Mapped = nullptr;
  };
  // Host-visible memory valid until this frame's commands are done.
  Transient AllocateTransient(VkDeviceSize size, VkDeviceSize alignment = 16);
  void Defer(std::function<void()> destroy); // runs once the GPU is past this frame
  // Objects owned outside the context (textures, buffers, shaders): anything still alive when the
  // device goes is destroyed with it (owners that outlive it, e.g. caches in statics, then skip it).
  void Track(uint64_t handle, std::function<void()> destroy) { m_Live[handle] = std::move(destroy); }
  void Untrack(uint64_t handle) { m_Live.erase(handle); }
  // Counts frames: ring memory written in an earlier one is gone.
  uint64_t GetFrameSerial() const { return m_FrameSerial; }

  // ---- Render state (OpenGL-style) ----
  void BindFramebuffer(VulkanFramebuffer *framebuffer); // nullptr: the default target
  void SetViewport(int x, int y, uint32_t width, uint32_t height);
  void Clear(const glm::vec4 &color, const VkRect2D *rect = nullptr);
  void ClearColorAttachment(VulkanFramebuffer *framebuffer, uint32_t index, int value);
  void ClearDepth(); // the bound target's depth, to 1 (nothing if it has none)
  void BindShader(VulkanShader *shader) { m_Shader = shader; }
  void BindVertexArray(VulkanVertexArray *vertexArray) { m_VertexArray = vertexArray; }
  void BindTexture(uint32_t slot, VkImageView view, VkSampler sampler);
  void UnbindTexture(VkImageView view); // (it's being destroyed)
  void SetUniform(uint32_t binding, const void *data, uint32_t size);
  void SetLineWidth(float width) { m_LineWidth = width; }
  void SetDepthTest(bool enabled) { m_DepthTest = enabled; }
  void SetDepthWrite(bool enabled) { m_DepthWrite = enabled; } // (while the depth test is on)
  void SetFaceCulling(bool enabled) { m_CullBack = enabled; }
  void DrawIndexed(uint32_t indexCount);
  void DrawLines(uint32_t vertexCount);

  // Pipelines made for a shader go when it does.
  void ForgetShader(VulkanShader *shader);
  void RegisterFramebuffer(VulkanFramebuffer *framebuffer) { m_Framebuffers.insert(framebuffer); }
  void UnregisterFramebuffer(VulkanFramebuffer *framebuffer);
  // Its images are about to be replaced: rendering to it ends, and it's no longer bound.
  void OnFramebufferInvalidated(VulkanFramebuffer *framebuffer);

  // ---- The window ----
  // What the window's frames are drawn in (ImGui's pipelines are made for it).
  VkFormat GetSwapchainFormat() const { return m_WindowFormat; }
  uint32_t GetSwapchainImageCount() const { return m_SwapchainImageCount; }
  uint32_t GetSwapchainMinImageCount() const { return m_SwapchainMinImageCount; }
  // Draws `record` (ImGui) over the window's image for this frame (the default target under it);
  // SwapBuffers hands it to the present thread.
  void RenderToWindow(const std::function<void(VkCommandBuffer)> &record);
  // A whole frame straight to the window now, in the middle of whatever is being recorded
  // (the loading screen). What was recorded before carries on afterwards.
  void PresentNow(const glm::vec4 &clearColor, const std::function<void(VkCommandBuffer)> &record);

  // A texture ImGui can show (ImTextureID): a descriptor set in ImGui's layout, from a pool of
  // our own, so it works under any ImGui context (the editor's, the loading screen's).
  VkDescriptorSet CreateImGuiTexture(VkImageView view, VkSampler sampler);
  void FreeImGuiTexture(VkDescriptorSet set); // once this frame is done with it

  VkSampler GetDefaultSampler() const { return m_DefaultSampler; }
  VkDescriptorSetLayout GetSetLayout() const { return m_SetLayout; }
  VkPipelineLayout GetPipelineLayout() const { return m_PipelineLayout; }

private:
  struct Frame {
    VkCommandPool Pool = VK_NULL_HANDLE;
    std::vector<VkCommandBuffer> Buffers;
    size_t Used = 0;
    VkFence Fence = VK_NULL_HANDLE;
    VkSemaphore ImageAvailable = VK_NULL_HANDLE;
    // The present thread's: the copy into the swapchain's image.
    VkCommandPool PresentPool = VK_NULL_HANDLE;
    VkCommandBuffer PresentCmd = VK_NULL_HANDLE;
    VulkanImage WindowImage; // this frame as the window shows it
    std::vector<VkDescriptorPool> DescriptorPools;
    size_t DescriptorPoolUsed = 0;
    struct Chunk {
      VkBuffer Buffer = VK_NULL_HANDLE;
      VmaAllocation Allocation = VK_NULL_HANDLE;
      void *Mapped = nullptr;
      VkDeviceSize Size = 0, Used = 0;
    };
    std::vector<Chunk> Chunks;
    std::vector<std::function<void()>> Deletions;
  };

  void CreateInstance();
  void PickDevice();
  void CreateDevice();
  void CreateSwapchain(VkExtent2D windowSize);
  void DestroySwapchain();
  void CreateFrameResources();
  void CreateSharedObjects();
  void BeginFrame();
  void BeginCommandBuffer();
  void Submit(VkFence fence);
  VkDescriptorSet AllocateDescriptorSet();
  void EnsureRendering();
  void EndRendering();
  VulkanFramebuffer *Target();
  VkPipeline GetPipeline(bool lines);
  void Draw(bool lines, uint32_t count);
  VkExtent2D WindowSize() const; // the window's framebuffer (main thread: GLFW)
  void CheckSwapchainSize(VkExtent2D windowSize); // marks it dirty when the window's size no longer matches

  // The present thread.
  struct PresentJob {
    uint32_t Frame;        // whose window image, command buffer and fence
    VkExtent2D WindowSize; // (the window's, as the main thread saw it)
  };
  void PresentThread();
  void Present(const PresentJob &job);
  void WaitForPresents(); // until the present thread has nothing left to do

private:
  static VulkanContext *s_Instance;

  GLFWwindow *m_Window = nullptr;
  bool m_SurfaceReplaced = false;
  VkInstance m_Instance = VK_NULL_HANDLE;
  VkDebugUtilsMessengerEXT m_Messenger = VK_NULL_HANDLE;
  VkSurfaceKHR m_Surface = VK_NULL_HANDLE;
  VkPhysicalDevice m_PhysicalDevice = VK_NULL_HANDLE;
  VkPhysicalDeviceProperties m_Properties{};
  VkDevice m_Device = VK_NULL_HANDLE;
  VkQueue m_Queue = VK_NULL_HANDLE;
  uint32_t m_QueueFamily = 0;
  VmaAllocator m_Allocator = VK_NULL_HANDLE;
  bool m_DepthClipControl = false, m_WideLines = false, m_IndependentBlend = false;
  VkFormat m_DepthFormat = VK_FORMAT_D24_UNORM_S8_UINT;

  // Swapchain
  VkSwapchainKHR m_Swapchain = VK_NULL_HANDLE;
  VkFormat m_SwapchainFormat = VK_FORMAT_B8G8R8A8_UNORM;
  VkExtent2D m_SwapchainExtent{0, 0};
  uint32_t m_SwapchainMinImageCount = 2;
  std::vector<VulkanImage> m_SwapchainImages;
  std::vector<VkSemaphore> m_RenderFinished; // per swapchain image
  VkFormat m_WindowFormat = VK_FORMAT_B8G8R8A8_UNORM; // (the first swapchain's: ImGui's pipelines are made for it)
  std::atomic<uint32_t> m_SwapchainImageCount = 0;
  std::atomic<bool> m_VSync = true, m_SwapchainDirty = false;
  bool m_WindowDrawn = false; // (this frame: RenderToWindow ran)

  // The present thread and the queue's lock.
  std::recursive_mutex m_QueueMutex;
  std::thread m_PresentThread;
  std::mutex m_PresentMutex;
  std::condition_variable m_PresentWake, m_PresentDone;
  std::deque<PresentJob> m_PresentJobs;
  bool m_PresentBusy = false, m_PresentStop = false;

  // Frames
  std::array<Frame, kFramesInFlight> m_Frames;
  uint32_t m_FrameIndex = 0;
  VkCommandBuffer m_Cmd = VK_NULL_HANDLE;
  std::vector<VkFence> m_FlushFences;

  // Shared objects
  VkDescriptorSetLayout m_SetLayout = VK_NULL_HANDLE;
  VkPipelineLayout m_PipelineLayout = VK_NULL_HANDLE;
  VkSampler m_DefaultSampler = VK_NULL_HANDLE;
  VulkanImage m_WhiteImage;
  VkDescriptorSetLayout m_ImGuiSetLayout = VK_NULL_HANDLE;
  std::vector<VkDescriptorPool> m_ImGuiPools;
  std::unordered_map<VkDescriptorSet, VkDescriptorPool> m_ImGuiSetPools;
  VkBuffer m_ZeroBuffer = VK_NULL_HANDLE;
  VmaAllocation m_ZeroAllocation = VK_NULL_HANDLE;

  // OpenGL-style state
  VulkanFramebuffer *m_Bound = nullptr;
  VulkanFramebuffer *m_RenderingTarget = nullptr;
  bool m_Rendering = false;
  VulkanFramebuffer *m_DefaultTarget = nullptr;
  bool m_DefaultTargetUsed = false;
  VkViewport m_Viewport{};
  bool m_ViewportSet = false;
  VulkanShader *m_Shader = nullptr;
  VulkanVertexArray *m_VertexArray = nullptr;
  std::array<std::pair<VkImageView, VkSampler>, kTextureSlots> m_TextureSlots{};
  std::array<VkDescriptorBufferInfo, kBindingCount> m_Uniforms{}; // (index = binding)
  // The last values each block was set to: carried into the next frame's ring memory (OpenGL
  // buffers keep their contents).
  std::array<std::vector<uint8_t>, kBindingCount> m_UniformData;
  std::array<uint64_t, kBindingCount> m_UniformSerial{};
  uint64_t m_FrameSerial = 1;

  // CE_CAPTURE_FRAME=<file.ppm>: the window's 120th frame saved there (testing without a screen grab).
  struct Capture {
    VkBuffer Buffer = VK_NULL_HANDLE;
    VmaAllocation Allocation = VK_NULL_HANDLE;
    VkExtent2D Extent{};
    bool Done = false;
    int Taken = 0; // (CE_CAPTURE_COUNT: frames saved so far)
  } m_Capture;
  uint64_t m_PresentedFrames = 0;
  bool m_CaptureRequested = false;

public:
  // With CE_CAPTURE_FRAME set: the next presented frame is saved too (tests capturing a moment
  // rather than a frame number).
  void RequestCapture() { m_CaptureRequested = true; }

private:
  void CaptureWindowImage(VulkanImage &image);
  void WriteCapture();
  float m_LineWidth = 1.0f;
  bool m_DepthTest = false;
  bool m_DepthWrite = true;
  bool m_CullBack = true;
  VkPipeline m_BoundPipeline = VK_NULL_HANDLE;

  struct PipelineKey {
    VulkanShader *Shader;
    uint64_t VertexLayout;
    std::array<VkFormat, 4> ColorFormats;
    uint32_t ColorCount;
    VkFormat DepthFormat;
    VkSampleCountFlagBits Samples;
    bool Lines, DepthTest, DepthWrite, CullBack;
    bool operator==(const PipelineKey &) const = default;
  };
  struct PipelineKeyHash {
    size_t operator()(const PipelineKey &k) const;
  };
  std::unordered_map<PipelineKey, VkPipeline, PipelineKeyHash> m_Pipelines;
  std::unordered_set<VulkanFramebuffer *> m_Framebuffers;
  std::unordered_map<uint64_t, std::function<void()>> m_Live;
};

} // namespace CatEngine
