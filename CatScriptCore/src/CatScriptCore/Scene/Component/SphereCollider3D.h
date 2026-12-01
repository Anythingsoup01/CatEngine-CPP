#pragma once

#include "CatScriptCore/InternalCalls/InternalCalls.h"
#include "CatScriptCore/Scene/Component/Property.h"

#include <cstdint>

namespace CatEngine {

// A sphere-shaped 3D collider.
// Changing a property while the game runs rebuilds its body.
struct SphereCollider3D {
  // Whether it belongs to an object (one from a missing component or field is empty).
  explicit operator bool() const { return m_EntityID != 0; }
public:
  SphereCollider3D() = default;
  SphereCollider3D(uint64_t entityID) : m_EntityID(entityID) {}
  static constexpr const char *TypeName = "SphereCollider3D";
  uint64_t GetEntityID() const { return m_EntityID; }
  template <typename F> void ForEachField(F &&f) const {
    f("radius", radius());
    f("offset", offset());
    f("isTrigger", isTrigger());
    f("density", density());
    f("friction", friction());
    f("restitution", restitution());
  }

  Property<float> radius() const { return {m_EntityID, SphereCollider3D_GetRadius, SphereCollider3D_SetRadius}; }
  Property<Vector3> offset() const { return {m_EntityID, SphereCollider3D_GetOffset, SphereCollider3D_SetOffset}; }
  Property<bool> isTrigger() const { return {m_EntityID, SphereCollider3D_GetIsTrigger, SphereCollider3D_SetIsTrigger}; }
  Property<float> density() const { return {m_EntityID, SphereCollider3D_GetDensity, SphereCollider3D_SetDensity}; }
  Property<float> friction() const { return {m_EntityID, SphereCollider3D_GetFriction, SphereCollider3D_SetFriction}; }
  Property<float> restitution() const { return {m_EntityID, SphereCollider3D_GetRestitution, SphereCollider3D_SetRestitution}; }

private:
  uint64_t m_EntityID = 0;
};

} // namespace CatEngine
