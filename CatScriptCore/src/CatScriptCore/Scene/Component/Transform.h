#pragma once

#include "CatScriptCore/InternalCalls/InternalCalls.h"
#include "CatScriptCore/Scene/Component/Property.h"

#include <cstdint>

namespace CatEngine {

// An object's position, rotation and scale: world-space, and local (relative to its parent).
struct Transform {
  // Whether it belongs to an object (one from a missing component or field is empty).
  explicit operator bool() const { return m_EntityID != 0; }
public:
  Transform() = default;
  Transform(uint64_t entityID) : m_EntityID(entityID) {}

  Property<Vector3> position() const { return {m_EntityID, Transform_GetPosition, Transform_SetPosition}; }
  Property<Vector3> rotation() const { return {m_EntityID, Transform_GetRotation, Transform_SetRotation}; }
  Property<Vector3> scale() const { return {m_EntityID, Transform_GetScale, Transform_SetScale}; }

  Property<Vector3> local_position() const { return {m_EntityID, Transform_GetLocalPosition, Transform_SetLocalPosition}; }
  Property<Vector3> local_rotation() const { return {m_EntityID, Transform_GetLocalRotation, Transform_SetLocalRotation}; }
  Property<Vector3> local_scale() const { return {m_EntityID, Transform_GetLocalScale, Transform_SetLocalScale}; }
  static constexpr const char *TypeName = "Transform";
  uint64_t GetEntityID() const { return m_EntityID; }
  // Every field as (name, value), for printing (see Core/Formatter.h).
  template <typename F> void ForEachField(F &&field) const {
    field("position", position());
    field("rotation", rotation());
    field("scale", scale());
    field("local_position", local_position());
    field("local_rotation", local_rotation());
    field("local_scale", local_scale());
  }

private:
  uint64_t m_EntityID = 0;
};

} // namespace CatEngine
