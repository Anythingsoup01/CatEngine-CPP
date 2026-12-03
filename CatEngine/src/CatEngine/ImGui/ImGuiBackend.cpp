#include "cepch.h" // IWYU pragma: keep

#include "ImGuiBackend.h"

#include "CatEngine/Platform/Vulkan/VulkanContext.h"
#include "CatEngine/Renderer/RenderAPI.h"

#include <GLFW/glfw3.h>
#include <backends/imgui_impl_glfw.h>
#include <backends/imgui_impl_opengl3.h>
#include <backends/imgui_impl_vulkan.h>
#include <glad/glad.h>

namespace CatEngine::ImGuiBackend {

namespace {

bool IsVulkan() { return RenderAPI::Get() == RenderAPI::API::Vulkan; }

void CheckVkResult(VkResult result) {
  if (result != VK_SUCCESS)
    CE_API_ERROR("ImGui Vulkan backend: {}", VulkanResultString(result));
}

} // namespace

void InitPlatform(GLFWwindow *window, bool installCallbacks) {
  CE_PROFILE_FUNCTION();
  if (IsVulkan())
    ImGui_ImplGlfw_InitForVulkan(window, installCallbacks);
  else
    ImGui_ImplGlfw_InitForOpenGL(window, installCallbacks);
}

void ShutdownPlatform() {
  CE_PROFILE_FUNCTION();
  ImGui_ImplGlfw_Shutdown();
}

void InitRenderer() {
  CE_PROFILE_FUNCTION();
  if (!IsVulkan()) {
    ImGui_ImplOpenGL3_Init("#version 430");
    return;
  }
  VulkanContext &ctx = VulkanContext::Get();
  // (Read when pipelines are made: for the main window at init, for dragged-out windows later.)
  static VkFormat s_Format;
  s_Format = ctx.GetSwapchainFormat();
  ImGui_ImplVulkan_InitInfo info{};
  info.ApiVersion = VK_API_VERSION_1_3;
  info.Instance = ctx.GetInstance();
  info.PhysicalDevice = ctx.GetPhysicalDevice();
  info.Device = ctx.GetDevice();
  info.QueueFamily = ctx.GetQueueFamily();
  info.Queue = ctx.GetQueue();
  info.DescriptorPoolSize = 64; // (its font atlases; everything else comes from VulkanContext)
  info.MinImageCount = std::max(2u, ctx.GetSwapchainMinImageCount());
  info.ImageCount = std::max(info.MinImageCount, ctx.GetSwapchainImageCount());
  info.UseDynamicRendering = true;
  for (ImGui_ImplVulkan_PipelineInfo *pipeline : {&info.PipelineInfoMain, &info.PipelineInfoForViewports}) {
    pipeline->MSAASamples = VK_SAMPLE_COUNT_1_BIT;
    pipeline->PipelineRenderingCreateInfo = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    pipeline->PipelineRenderingCreateInfo.colorAttachmentCount = 1;
    pipeline->PipelineRenderingCreateInfo.pColorAttachmentFormats = &s_Format;
  }
  info.CheckVkResultFn = CheckVkResult;
  ImGui_ImplVulkan_Init(&info);
}

void ShutdownRenderer() {
  CE_PROFILE_FUNCTION();
  if (!IsVulkan()) {
    ImGui_ImplOpenGL3_Shutdown();
    return;
  }
  if (!VulkanContext::IsAlive())
    return;
  VulkanContext::Get().WaitIdle();
  ImGui_ImplVulkan_Shutdown();
}

void NewFrame() {
  CE_PROFILE_FUNCTION();
  if (IsVulkan())
    ImGui_ImplVulkan_NewFrame();
  else
    ImGui_ImplOpenGL3_NewFrame();
}

void RenderDrawData(ImDrawData *drawData) {
  CE_PROFILE_FUNCTION();
  if (!IsVulkan()) {
    ImGui_ImplOpenGL3_RenderDrawData(drawData);
    return;
  }
  VulkanContext::Get().RenderToWindow([drawData](VkCommandBuffer cmd) { ImGui_ImplVulkan_RenderDrawData(drawData, cmd); });
}

void PresentNow(ImDrawData *drawData, const ImVec4 &clearColor, int framebufferWidth, int framebufferHeight) {
  CE_PROFILE_FUNCTION();
  if (IsVulkan()) {
    VulkanContext::Get().PresentNow({clearColor.x, clearColor.y, clearColor.z, clearColor.w},
                                    [drawData](VkCommandBuffer cmd) { ImGui_ImplVulkan_RenderDrawData(drawData, cmd); });
    return;
  }
  // Straight to the window, leaving whatever the editor had bound as it was.
  GLint framebuffer = 0, viewport[4] = {};
  glGetIntegerv(GL_FRAMEBUFFER_BINDING, &framebuffer);
  glGetIntegerv(GL_VIEWPORT, viewport);
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  glViewport(0, 0, framebufferWidth, framebufferHeight);
  glClearColor(clearColor.x, clearColor.y, clearColor.z, clearColor.w);
  glClear(GL_COLOR_BUFFER_BIT);
  ImGui_ImplOpenGL3_RenderDrawData(drawData);
  glfwSwapBuffers(glfwGetCurrentContext());
  glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
  glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
}

void RenderPlatformWindows() {
  CE_PROFILE_FUNCTION();
  if (IsVulkan()) {
    // What this frame drew so far goes first: those windows may show its framebuffers.
    VulkanContext::Get().Flush(false);
    // (ImGui's backend submits and presents those windows itself, on the engine's queue)
    auto queue = VulkanContext::Get().LockQueue();
    ImGui::UpdatePlatformWindows();
    ImGui::RenderPlatformWindowsDefault();
    return;
  }
  GLFWwindow *backup = glfwGetCurrentContext();
  ImGui::UpdatePlatformWindows();
  ImGui::RenderPlatformWindowsDefault();
  glfwMakeContextCurrent(backup);
}

} // namespace CatEngine::ImGuiBackend
