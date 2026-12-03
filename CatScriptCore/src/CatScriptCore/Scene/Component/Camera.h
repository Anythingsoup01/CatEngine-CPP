#pragma once

#include "CatScriptCore/InternalCalls/InternalCalls.h"
#include "CatScriptCore/Scene/Component/Property.h"

#include <cstdint>

namespace CatEngine {

// A camera: orthographic size or perspective field of view, clip planes and aspect ratio.
struct Camera {
  // Whether it belongs to an object (one from a missing component or field is empty).
  explicit operator bool() const { return m_EntityID != 0; }
public:
  Camera() = default;
  Camera(uint64_t entityID) : m_EntityID(entityID) {}

  Property<float> size() const { return {m_EntityID, Camera_GetSize, Camera_SetSize}; }
  Property<float> fov() const { return {m_EntityID, Camera_GetFOV, Camera_SetFOV}; }
  Property<float> near() const { return {m_EntityID, Camera_GetNear, Camera_SetNear}; }
  Property<float> far() const { return {m_EntityID, Camera_GetFar, Camera_SetFar}; }
  Property<float> aspect_ratio() const { return {m_EntityID, Camera_GetAspect, Camera_SetAspect}; }
  // What it clears to (r g b a, 0..1). An alpha of 0 leaves the background see-through where the
  // output is composited (a headset's passthrough).
  Property<Vector4> background_color() const { return {m_EntityID, Camera_GetBackgroundColor, Camera_SetBackgroundColor}; }
  // The render layers it draws (a bit each; an object shows when it's on one of them). (API 17)
  Property<uint32_t> culling_mask() const { return {m_EntityID, Camera_GetCullingMask, Camera_SetCullingMask}; }

  void SetOrthographic() {
    if (m_EntityID != 0)
      Camera_SetOrthographic(m_EntityID);
  }
  void SetPerspective() {
    if (m_EntityID != 0)
      Camera_SetPerspective(m_EntityID);
  }
  static constexpr const char *TypeName = "Camera";
  uint64_t GetEntityID() const { return m_EntityID; }
  // Every field as (name, value), for printing (see Core/Formatter.h).
  template <typename F> void ForEachField(F &&field) const {
    field("size", size());
    field("fov", fov());
    field("near", near());
    field("far", far());
    field("aspect_ratio", aspect_ratio());
    field("background_color", background_color());
  }

private:
  uint64_t m_EntityID = 0;
};

} // namespace CatEngine
