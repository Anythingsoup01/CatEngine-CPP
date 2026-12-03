#pragma once

#include "CatEngine/AssetManager/Asset.h"
#include "CatEngine/Core/Core.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cstdint>

namespace CatEngine {

class Framebuffer;
class Scene;

// ---------------------------------------------------------------------------------------------
// Rendering scripts ask for (the script core's RenderTexture): the scene drawn from any pose and
// field of view into a texture of their own, and that texture copied into an image made outside
// the engine (an OpenXR swapchain image, a capture SDK's buffer...). Requests made during the
// frame's update run after every layer has updated, in the order made, in the same frame.
// ---------------------------------------------------------------------------------------------
namespace ExternalRendering {

uint32_t CreateTarget(uint32_t width, uint32_t height); // 0 on failure
void ReleaseTarget(uint32_t id);
Ref<Framebuffer> GetTarget(uint32_t id);
// The target's image as a texture (a runtime asset, the same one each time; 0 if there's no such
// target): what's rendered into it shows wherever it's used, a frame later.
AssetHandle GetTargetTexture(uint32_t id);
// The render layers drawn into it (a bit each) instead of the primary camera's; 0: the camera's.
void SetTargetRenderLayers(uint32_t id, uint32_t layers);
void ReleaseAll(); // (scripts unloading, the project closing)

// The scene from `position` facing `rotation` (-Z forward, +Y up), with a field of view given as
// four angles in radians (left and down negative), as OpenXR describes each eye's.
void QueueRender(uint32_t target, const Ref<Scene> &scene, const glm::vec3 &position, const glm::quat &rotation,
                 const glm::vec4 &fovLeftRightUpDown, float nearClip, float farClip);

// Into a VkImage made by someone else (same device): scaled to fit, rows top first, left in
// `finalLayout` (a VkImageLayout). Vulkan only; false otherwise.
bool QueueCopyToVulkanImage(uint32_t target, uint64_t vkImage, uint32_t width, uint32_t height, int32_t finalLayout);

void ExecuteQueued(); // (Application, once a frame after the layers' update)

// Runs the GPU work recorded so far and waits for it: copies into external images included. Call
// it before those images are given back or destroyed (an XR session ending), or the frame would
// be submitted writing into images that are gone, and the GPU hangs. Cheap when nothing is pending.
void FinishGPUWork();
// FinishGPUWork, then waits for the whole GPU: the work others submitted on the engine's device
// too (an XR runtime's own, from xrEndFrame), before what it uses is destroyed.
void WaitForGPU();

} // namespace ExternalRendering

} // namespace CatEngine
