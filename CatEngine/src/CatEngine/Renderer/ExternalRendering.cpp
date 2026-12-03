#include "cepch.h" // IWYU pragma: keep

#include "ExternalRendering.h"

#include "CatEngine/Platform/Vulkan/VulkanContext.h"
#include "CatEngine/Platform/Vulkan/VulkanFramebuffer.h"
#include "CatEngine/AssetManager/AssetManager.h"
#include "CatEngine/Renderer/Framebuffer.h"
#include "CatEngine/Renderer/FramebufferTexture.h"
#include "CatEngine/Renderer/RenderAPI.h"
#include "CatEngine/Scene/Scene.h"

#include <glm/gtc/matrix_transform.hpp>

#include <unordered_map>

namespace CatEngine::ExternalRendering {

namespace {
struct RenderRequest {
  uint32_t Target;
  Ref<Scene> Context;
  glm::mat4 Projection, Transform;
};
struct CopyRequest {
  uint32_t Target;
  uint64_t Image;
  uint32_t Width, Height;
  int32_t FinalLayout;
};
struct Request {
  bool IsCopy = false;
  RenderRequest Render;
  CopyRequest Copy;
};
std::unordered_map<uint32_t, Ref<Framebuffer>> s_Targets;
std::unordered_map<uint32_t, AssetHandle> s_TargetTextures; // (runtime assets)
std::unordered_map<uint32_t, uint32_t> s_TargetLayers;       // render layers instead of the camera's
uint32_t s_NextID = 1;
std::vector<Request> s_Queue;
bool s_ExternalWork = false; // copies into external images recorded since the last FinishGPUWork
} // namespace

uint32_t CreateTarget(uint32_t width, uint32_t height) {
  CE_PROFILE_FUNCTION();
  if (width == 0 || height == 0 || width > 16384 || height > 16384)
    return 0;
  FramebufferSpecification spec;
  spec.Attachments = {FramebufferTextureFormat::RGBA8, FramebufferTextureFormat::Depth};
  spec.Width = width;
  spec.Height = height;
  Ref<Framebuffer> fb = Framebuffer::Create(spec);
  if (!fb)
    return 0;
  const uint32_t id = s_NextID++;
  s_Targets[id] = fb;
  return id;
}

void ReleaseTarget(uint32_t id) {
  std::erase_if(s_Queue, [&](const Request &r) { return (r.IsCopy ? r.Copy.Target : r.Render.Target) == id; });
  s_Targets.erase(id);
  s_TargetLayers.erase(id);
  if (auto it = s_TargetTextures.find(id); it != s_TargetTextures.end()) {
    AssetManager::RemoveRuntimeAsset(it->second);
    s_TargetTextures.erase(it);
  }
}

void SetTargetRenderLayers(uint32_t id, uint32_t layers) {
  if (!GetTarget(id))
    return;
  if (layers == 0)
    s_TargetLayers.erase(id);
  else
    s_TargetLayers[id] = layers;
}

AssetHandle GetTargetTexture(uint32_t id) {
  if (auto it = s_TargetTextures.find(id); it != s_TargetTextures.end())
    return it->second;
  Ref<Framebuffer> fb = GetTarget(id);
  if (!fb)
    return 0;
  const AssetHandle handle = AssetManager::AddRuntimeAsset(CreateRef<FramebufferTexture2D>(fb));
  s_TargetTextures[id] = handle;
  return handle;
}

Ref<Framebuffer> GetTarget(uint32_t id) {
  auto it = s_Targets.find(id);
  return it != s_Targets.end() ? it->second : nullptr;
}

void ReleaseAll() {
  s_Queue.clear();
  s_Targets.clear();
  s_TargetLayers.clear();
  for (auto &[id, handle] : s_TargetTextures)
    AssetManager::RemoveRuntimeAsset(handle);
  s_TargetTextures.clear();
}

void QueueRender(uint32_t target, const Ref<Scene> &scene, const glm::vec3 &position, const glm::quat &rotation,
                 const glm::vec4 &fov, float nearClip, float farClip) {
  if (!GetTarget(target) || !scene)
    return;
  nearClip = std::max(nearClip, 0.001f);
  farClip = std::max(farClip, nearClip + 0.01f);
  // An off-centre frustum: each eye's view isn't symmetric.
  const float l = std::tan(fov.x) * nearClip, r = std::tan(fov.y) * nearClip;
  const float u = std::tan(fov.z) * nearClip, d = std::tan(fov.w) * nearClip;
  Request req;
  req.Render = {target, scene, glm::frustum(l, r, d, u, nearClip, farClip),
                glm::translate(glm::mat4(1.0f), position) * glm::mat4_cast(glm::normalize(rotation))};
  s_Queue.push_back(std::move(req));
}

bool QueueCopyToVulkanImage(uint32_t target, uint64_t image, uint32_t width, uint32_t height, int32_t finalLayout) {
  if (RenderAPI::Get() != RenderAPI::API::Vulkan || !GetTarget(target) || image == 0 || width == 0 || height == 0)
    return false;
  Request req;
  req.IsCopy = true;
  req.Copy = {target, image, width, height, finalLayout};
  s_Queue.push_back(req);
  return true;
}

void WaitForGPU() {
  CE_PROFILE_FUNCTION();
  FinishGPUWork();
  if (RenderAPI::Get() == RenderAPI::API::Vulkan)
    VulkanContext::Get().WaitIdle();
}

void FinishGPUWork() {
  CE_PROFILE_FUNCTION();
  if (!s_ExternalWork)
    return;
  s_ExternalWork = false;
  if (RenderAPI::Get() == RenderAPI::API::Vulkan)
    VulkanContext::Get().Flush(true); // (the queue runs in order: everything before it is done too)
}

static void Copy(const CopyRequest &c) {
  auto *fb = static_cast<VulkanFramebuffer *>(GetTarget(c.Target).get());
  if (!fb || fb->GetColorImages().empty())
    return;
  VulkanImage &source = fb->GetColorImages()[0];
  if (source.Layout == VK_IMAGE_LAYOUT_UNDEFINED)
    return; // (nothing rendered into it yet)
  s_ExternalWork = true;
  VulkanContext::Get().RecordOutsideRendering([&](VkCommandBuffer cmd) {
    VulkanUtils::Transition(cmd, source, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    // The destination isn't ours: its contents are replaced, so its old layout doesn't matter.
    VkImageMemoryBarrier toDst{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    toDst.srcAccessMask = 0;
    toDst.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    toDst.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    toDst.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    toDst.srcQueueFamilyIndex = toDst.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toDst.image = (VkImage)c.Image;
    toDst.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toDst);
    // Our rows run bottom up (as OpenGL's); the image's top down: flipped as it's scaled.
    const VkExtent2D s = fb->GetExtent();
    VkImageBlit blit{};
    blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    blit.srcOffsets[0] = {0, (int32_t)s.height, 0};
    blit.srcOffsets[1] = {(int32_t)s.width, 0, 1};
    blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    blit.dstOffsets[1] = {(int32_t)c.Width, (int32_t)c.Height, 1};
    vkCmdBlitImage(cmd, source.Image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, (VkImage)c.Image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1,
                   &blit, VK_FILTER_LINEAR);
    VkImageMemoryBarrier toFinal = toDst;
    toFinal.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    toFinal.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    toFinal.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    toFinal.newLayout = (VkImageLayout)c.FinalLayout;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &toFinal);
  });
}

void ExecuteQueued() {
  CE_PROFILE_FUNCTION();
  if (s_Queue.empty())
    return;
  Framebuffer *previous = Framebuffer::GetBound();
  std::vector<Request> queue = std::exchange(s_Queue, {});
  for (const Request &r : queue) {
    if (r.IsCopy) {
      Copy(r.Copy);
      continue;
    }
    if (Ref<Framebuffer> fb = GetTarget(r.Render.Target))
      if (auto layers = s_TargetLayers.find(r.Render.Target); layers != s_TargetLayers.end())
        r.Render.Context->RenderView(*fb, r.Render.Projection, r.Render.Transform, layers->second);
      else
        r.Render.Context->RenderView(*fb, r.Render.Projection, r.Render.Transform);
  }
  if (previous)
    previous->Bind();
  else if (Framebuffer::GetBound())
    Framebuffer::GetBound()->Unbind();
}

} // namespace CatEngine::ExternalRendering
