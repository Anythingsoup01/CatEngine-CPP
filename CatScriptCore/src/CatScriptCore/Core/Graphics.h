#pragma once

#include "CatScriptCore/Asset/Texture.h"
#include "CatScriptCore/InternalCalls/InternalCalls.h"
#include "CatScriptCore/Types/Vector.h"

#include <cmath>
#include <cstdint>

namespace CatEngine {

enum class GraphicsAPI : int32_t { None = 0, OpenGL = 1, Vulkan = 2 };

// The engine's Vulkan objects, for packages that hand them to native SDKs (OpenXR, capture
// tools...). Vulkan handles as numbers: cast them (VkInstance)handles.Instance.
struct VulkanHandles {
  uint64_t Instance = 0, PhysicalDevice = 0, Device = 0, Queue = 0;
  uint32_t QueueFamilyIndex = 0, QueueIndex = 0;
};

struct Graphics {
  static GraphicsAPI GetAPI() { return (GraphicsAPI)Graphics_GetAPI(); }
  // False when the engine isn't running on Vulkan.
  static bool GetVulkanHandles(VulkanHandles &out) { return Graphics_GetVulkanHandles(&out); }
  // Runs the GPU work recorded so far and waits until the GPU is idle: that work, and whatever
  // else was submitted on the engine's device (an XR runtime's own frames). Call it before giving
  // back or destroying images the engine has been copying into (CopyToVulkanImage), or before
  // destroying an XR session, whose runtime frees what its last frames still use.
  static void Finish() { Graphics_Finish(); }
  // The engine's queue, while native code given its handles submits on it (Vulkan requires one
  // user at a time, and the engine's own present thread submits whenever a frame is ready).
  // Held until the QueueLock goes out of scope. (API 23)
  struct QueueLock {
    QueueLock() {
      if (Graphics_LockQueue)
        Graphics_LockQueue();
    }
    ~QueueLock() {
      if (Graphics_UnlockQueue)
        Graphics_UnlockQueue();
    }
    QueueLock(const QueueLock &) = delete;
    QueueLock &operator=(const QueueLock &) = delete;
  };
};

// A texture scripts render the scene into, from any pose: mirrors, security cameras, each eye of
// a headset. Released with Release() (or when play stops).
struct RenderTexture {
  RenderTexture() = default;
  static RenderTexture Create(uint32_t width, uint32_t height) {
    RenderTexture t;
    t.m_ID = RenderTexture_Create(width, height);
    t.m_Width = t.m_ID ? width : 0;
    t.m_Height = t.m_ID ? height : 0;
    return t;
  }
  void Release() {
    if (m_ID)
      RenderTexture_Release(m_ID);
    m_ID = m_Width = m_Height = 0;
  }
  explicit operator bool() const { return m_ID != 0; }
  // What it renders as a texture, for anything that takes one: a material, a sprite, a UI panel
  // (a mirror's surface, a security camera's screen). It shows what was last rendered (a frame
  // behind); while this RenderTexture is itself being rendered, it reads as white. (API 17)
  Texture GetTexture() const { return Texture(m_ID && RenderTexture_GetTexture ? RenderTexture_GetTexture(m_ID) : 0); }
  // The render layers it draws (a bit each), instead of the primary camera's: a mirror showing
  // what the player's own eyes leave out (their head). 0: the primary camera's again. (API 17)
  void SetRenderLayers(uint32_t layers) const {
    if (m_ID && RenderTexture_SetRenderLayers)
      RenderTexture_SetRenderLayers(m_ID, layers);
  }
  uint32_t GetWidth() const { return m_Width; }
  uint32_t GetHeight() const { return m_Height; }
  uint32_t GetID() const { return m_ID; }

  // The scene from `position` facing `rotation` (a quaternion x y z w; -Z forward, +Y up), the
  // field of view as four angles in radians: left, right, up, down (left and down negative).
  // Drawn after this frame's updates, as the primary camera would (its background, and its layers
  // unless SetRenderLayers says otherwise).
  void RenderScene(Vector3 position, Vector4 rotation, Vector4 fovLeftRightUpDown, float nearClip = 0.05f,
                   float farClip = 1000.0f) const {
    RenderTexture_RenderScene(m_ID, &position, &rotation, &fovLeftRightUpDown, nearClip, farClip);
  }
  // A symmetric view (vertical field of view in radians), for when there's no headset involved.
  void RenderScene(Vector3 position, Vector4 rotation, float verticalFov, float nearClip = 0.05f, float farClip = 1000.0f) const;

  // Copied into a VkImage of the engine's device (after RenderScene, this frame): scaled to its
  // size, rows top first, left in `finalLayout` (a VkImageLayout). False unless on Vulkan.
  bool CopyToVulkanImage(uint64_t vkImage, uint32_t width, uint32_t height, int32_t finalLayout) const {
    return RenderTexture_CopyToVulkanImage(m_ID, vkImage, width, height, finalLayout);
  }

private:
  uint32_t m_ID = 0, m_Width = 0, m_Height = 0;
};

inline void RenderTexture::RenderScene(Vector3 position, Vector4 rotation, float verticalFov, float nearClip, float farClip) const {
  const float halfV = verticalFov * 0.5f;
  const float aspect = m_Height ? (float)m_Width / (float)m_Height : 1.0f;
  const float halfH = std::atan(std::tan(halfV) * aspect);
  Vector4 fov(-halfH, halfH, halfV, -halfV);
  RenderTexture_RenderScene(m_ID, &position, &rotation, &fov, nearClip, farClip);
}

} // namespace CatEngine
