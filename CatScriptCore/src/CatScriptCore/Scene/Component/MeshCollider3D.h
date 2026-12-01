#pragma once

#include "CatScriptCore/InternalCalls/InternalCalls.h"
#include "CatScriptCore/Scene/Component/Property.h"

#include <cstdint>

namespace CatEngine {

// A mesh-shaped 3D collider: its convex hull, or (Convex off, static bodies) its triangles.
// Changing a property while the game runs rebuilds its body.
struct MeshCollider3D {
  // Whether it belongs to an object (one from a missing component or field is empty).
  explicit operator bool() const { return m_EntityID != 0; }
public:
  MeshCollider3D() = default;
  MeshCollider3D(uint64_t entityID) : m_EntityID(entityID) {}
  static constexpr const char *TypeName = "MeshCollider3D";
  uint64_t GetEntityID() const { return m_EntityID; }
  template <typename F> void ForEachField(F &&f) const {
    f("convex", convex());
    f("offset", offset());
    f("isTrigger", isTrigger());
    f("density", density());
    f("friction", friction());
    f("restitution", restitution());
  }

  Property<bool> convex() const { return {m_EntityID, MeshCollider3D_GetConvex, MeshCollider3D_SetConvex}; }
  Property<Vector3> offset() const { return {m_EntityID, MeshCollider3D_GetOffset, MeshCollider3D_SetOffset}; }
  Property<bool> isTrigger() const { return {m_EntityID, MeshCollider3D_GetIsTrigger, MeshCollider3D_SetIsTrigger}; }
  Property<float> density() const { return {m_EntityID, MeshCollider3D_GetDensity, MeshCollider3D_SetDensity}; }
  Property<float> friction() const { return {m_EntityID, MeshCollider3D_GetFriction, MeshCollider3D_SetFriction}; }
  Property<float> restitution() const { return {m_EntityID, MeshCollider3D_GetRestitution, MeshCollider3D_SetRestitution}; }

private:
  uint64_t m_EntityID = 0;
};

} // namespace CatEngine
