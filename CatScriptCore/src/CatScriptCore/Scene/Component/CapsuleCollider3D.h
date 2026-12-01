#pragma once

#include "CatScriptCore/InternalCalls/InternalCalls.h"
#include "CatScriptCore/Scene/Component/Property.h"

#include <cstdint>

namespace CatEngine {

// A capsule-shaped 3D collider, along the object's up (y).
// Changing a property while the game runs rebuilds its body.
struct CapsuleCollider3D {
  // Whether it belongs to an object (one from a missing component or field is empty).
  explicit operator bool() const { return m_EntityID != 0; }
public:
  CapsuleCollider3D() = default;
  CapsuleCollider3D(uint64_t entityID) : m_EntityID(entityID) {}
  static constexpr const char *TypeName = "CapsuleCollider3D";
  uint64_t GetEntityID() const { return m_EntityID; }
  template <typename F> void ForEachField(F &&f) const {
    f("radius", radius());
    f("halfHeight", halfHeight());
    f("offset", offset());
    f("isTrigger", isTrigger());
    f("density", density());
    f("friction", friction());
    f("restitution", restitution());
  }

  Property<float> radius() const { return {m_EntityID, CapsuleCollider3D_GetRadius, CapsuleCollider3D_SetRadius}; }
  Property<float> halfHeight() const { return {m_EntityID, CapsuleCollider3D_GetHalfHeight, CapsuleCollider3D_SetHalfHeight}; }
  Property<Vector3> offset() const { return {m_EntityID, CapsuleCollider3D_GetOffset, CapsuleCollider3D_SetOffset}; }
  Property<bool> isTrigger() const { return {m_EntityID, CapsuleCollider3D_GetIsTrigger, CapsuleCollider3D_SetIsTrigger}; }
  Property<float> density() const { return {m_EntityID, CapsuleCollider3D_GetDensity, CapsuleCollider3D_SetDensity}; }
  Property<float> friction() const { return {m_EntityID, CapsuleCollider3D_GetFriction, CapsuleCollider3D_SetFriction}; }
  Property<float> restitution() const { return {m_EntityID, CapsuleCollider3D_GetRestitution, CapsuleCollider3D_SetRestitution}; }

private:
  uint64_t m_EntityID = 0;
};

} // namespace CatEngine
